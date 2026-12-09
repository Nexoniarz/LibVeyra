/* The document's style pass: see style_engine.h */
#include "style_engine.h"

#include "../cascade/cascade.h"
#include "../cascade/substitute.h"
#include "../cascade/ua_sheet.h"
#include "../parser/rule.h"
#include "hints.h"

#include <cstring>

namespace aperture::css {

PseudoElement pseudo_element(StyledPseudo p)
{
    switch (p) {
    case StyledPseudo::Before: return PseudoElement::Before;
    case StyledPseudo::After: return PseudoElement::After;
    case StyledPseudo::Marker: return PseudoElement::Marker;
    case StyledPseudo::FirstLetter: return PseudoElement::FirstLetter;
    case StyledPseudo::FirstLine: return PseudoElement::FirstLine;
    case StyledPseudo::Placeholder: return PseudoElement::Placeholder;
    case StyledPseudo::FileSelectorButton: return PseudoElement::FileSelectorButton;
    default: return PseudoElement::Backdrop;
    }
}

namespace {

const ap_node *first_element(const ap_node *n)
{
    for (; n; n = n->next)
        if (n->type == AP_NODE_ELEMENT)
            return n;
    return nullptr;
}

bool tag_is(const ap_node *el, const char *tag) { return el->name && std::strcmp(el->name, tag) == 0; }

bool has_keyword(const Value &v, ValueId id)
{
    if (v.is(id))
        return true;
    for (const Value &x : v.items)
        if (x.is(id))
            return true;
    return false;
}

bool ieq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a >= 'A' && *a <= 'Z' ? char(*a + 32) : *a, y = *b >= 'A' && *b <= 'Z' ? char(*b + 32) : *b;
        if (x != y)
            return false;
    }
    return *a == *b;
}

/* whether pseudo-element p of el gets a style: one some rule styles, and
   only on the elements it can exist on */
bool wants(StyledPseudo p, const ap_node *el, const ComputedStyle &style, const RuleSet &rules)
{
    switch (p) {
    case StyledPseudo::Marker: /* every list item has one (css-lists-3 3) */
        return has_keyword(style.get(PropertyId::Display), ValueId::ListItem);
    case StyledPseudo::Placeholder:
        return (tag_is(el, "input") || tag_is(el, "textarea")) && rules.styles_pseudo(PseudoElement::Placeholder);
    case StyledPseudo::FileSelectorButton: {
        const char *type = ap_node_attr(el, "type");
        return tag_is(el, "input") && type && ieq(type, "file");
    }
    case StyledPseudo::Backdrop: return false; /* with the top layer (not in Stage 2) */
    default: return rules.styles_pseudo(pseudo_element(p));
    }
}

} // namespace

StyleEngine::StyleEngine(StyleEngineConfig config) : config_(std::move(config)) {}

void StyleEngine::set_sheets(std::vector<SheetInput> sheets, RuleConditions conditions)
{
    sheets_ = std::move(sheets);
    conditions_ = std::move(conditions);
    rules_dirty_ = true;
}

void StyleEngine::set_config(StyleEngineConfig config)
{
    config_ = std::move(config);
    rules_dirty_ = true; /* @media may answer differently */
}

void StyleEngine::rebuild_rules(bool quirks)
{
    rules_.clear();
    RuleConditions conditions = conditions_;
    if (!conditions.media)
        conditions.media_values = config_.media;
    add_ua_sheets(rules_, quirks, conditions);
    for (const SheetInput &sheet : sheets_)
        rules_.add(sheet, conditions);
    rules_.finish();
    registry_ = PropertyRegistry();
    registry_.collect(rules_);
    functions_ = FunctionRegistry();
    functions_.collect(rules_);
    rules_dirty_ = false;
    rules_quirks_ = quirks;
}

void StyleEngine::update(const ap_doc *doc)
{
    styles_.clear();
    root_.reset();
    doc_ = doc;
    if (!doc || !doc->root)
        return;
    if (rules_dirty_ || rules_quirks_ != doc->quirks)
        rebuild_rules(doc->quirks);
    std::function<uint32_t(const ap_node *)> states = config_.states;
    dom_ = std::make_unique<DocDom>(doc, std::move(states));
    match_ = std::make_unique<MatchContext>(MatchContext { *dom_ });
    ancestors_ = AncestorFilter();
    containers_ = [this](ElementHandle e, ContainerInfo &out) {
        const ComputedStyle *s = style(DocDom::node(e));
        if (!s)
            return false;
        out = container_info(*s, root_.get());
        return true;
    };
    if (const ap_node *html = first_element(doc->root->first))
        element(html, nullptr, WritingDirection {}, false);
}

void StyleEngine::element(const ap_node *el, const std::shared_ptr<const ComputedStyle> &parent,
                          WritingDirection direction, bool parent_in_visited_link)
{
    ParseOptions options;
    options.mode = doc_->quirks ? ParserMode::Quirks : ParserMode::Standard;
    std::vector<Declaration> inline_decls, hint_decls;
    std::unique_ptr<StyleSheet> inline_sheet, hint_sheet;
    if (const char *st = ap_node_attr(el, "style"))
        inline_sheet = parse_declarations(st, inline_decls, options);
    if (config_.presentational_hints) {
        std::string hints = presentational_hints(el);
        if (!hints.empty())
            hint_sheet = parse_declarations(hints, hint_decls, ParseOptions {});
    }
    bool in_visited_link = parent_in_visited_link ||
                           (rules_.uses_visited() && dom_->element_state(DocDom::handle(el), PseudoClass::Visited));

    CascadeInput in;
    in.rules = &rules_;
    in.element = DocDom::handle(el);
    in.match = match_.get();
    if (inline_sheet) {
        in.inline_style = &inline_decls;
        in.inline_sheet = inline_sheet.get();
    }
    if (hint_sheet) {
        in.hints = &hint_decls;
        in.hints_sheet = hint_sheet.get();
    }
    in.ancestors = &ancestors_;
    in.in_visited_link = in_visited_link;
    in.parent_direction = direction;
    in.containers = &containers_;
    SubstitutionContext sctx;
    sctx.parent = parent ? &parent->custom() : nullptr;
    sctx.dom = dom_.get();
    sctx.element = in.element;
    sctx.mode = options.mode;
    sctx.media_values = config_.media;
    sctx.registry = &registry_;
    sctx.functions = &functions_;
    std::unique_ptr<ResolvedStyle> resolved = resolve_style(in, sctx);
    TreePosition position;
    element_position(el, position.index, position.count);
    std::shared_ptr<const ComputedStyle> style =
        compute_style(*resolved, parent, root_.get(), config_.compute, position);
    if (!root_)
        root_ = style;
    ElementStyle &entry = styles_[el];
    entry.style = style;

    /* its pseudo-elements: they inherit from it, style="" doesn't reach them */
    for (size_t i = 0; i < size_t(StyledPseudo::Count); i++) {
        StyledPseudo p = StyledPseudo(i);
        if (!wants(p, el, *style, rules_))
            continue;
        CascadeInput pin = in;
        pin.pseudo = pseudo_element(p);
        pin.inline_style = nullptr;
        pin.inline_sheet = nullptr;
        pin.hints = nullptr;
        pin.hints_sheet = nullptr;
        pin.parent_direction = style->direction();
        SubstitutionContext pctx = sctx;
        pctx.parent = &style->custom();
        std::unique_ptr<ResolvedStyle> ps = resolve_style(pin, pctx);
        entry.pseudo[i] = compute_style(*ps, style, root_.get(), config_.compute, position);
    }

    ancestors_.push(in.element, *dom_);
    for (const ap_node *k = first_element(el->first); k; k = first_element(k->next))
        element(k, style, style->direction(), in_visited_link);
    ancestors_.pop();
}

const ElementStyle *StyleEngine::get(const ap_node *el) const
{
    auto it = styles_.find(el);
    return it == styles_.end() ? nullptr : &it->second;
}

const ComputedStyle *StyleEngine::style(const ap_node *el) const
{
    const ElementStyle *s = get(el);
    return s ? s->style.get() : nullptr;
}

} // namespace aperture::css
