/* See style_engine.h */
#include "style_engine.h"

#include "ua_sheet.h"

namespace veyra::css {

PseudoElement pseudo_element_of(StyledPseudo p)
{
    switch (p) {
    case StyledPseudo::Before: return PseudoElement::Before;
    case StyledPseudo::After: return PseudoElement::After;
    case StyledPseudo::Marker: return PseudoElement::Marker;
    case StyledPseudo::FirstLine: return PseudoElement::FirstLine;
    case StyledPseudo::FirstLetter: return PseudoElement::FirstLetter;
    case StyledPseudo::Placeholder: return PseudoElement::Placeholder;
    case StyledPseudo::Selection: return PseudoElement::Selection;
    case StyledPseudo::Backdrop: return PseudoElement::Backdrop;
    case StyledPseudo::Count: break;
    }
    return PseudoElement::None;
}

StyleEngine::StyleEngine(const MatchDom &dom, StyleConfig config) : dom_(dom), config_(std::move(config)) {}
StyleEngine::~StyleEngine() = default;

void StyleEngine::set_sheets(std::vector<SheetInput> sheets)
{
    sheets_ = std::move(sheets);
    dirty_ = true;
}

void StyleEngine::set_config(StyleConfig config)
{
    config_ = std::move(config);
    dirty_ = true; /* media queries may differ */
}

void StyleEngine::rebuild()
{
    std::vector<SheetInput> all;
    if (config_.use_ua_sheet) {
        if (!ua_) {
            ParseOptions o;
            o.check = check_declaration;
            ua_ = parse_stylesheet(ua_sheet_source(), o);
        }
        all.push_back({ ua_.get(), CascadeOrigin::UserAgent });
    }
    all.insert(all.end(), sheets_.begin(), sheets_.end());
    rules_.build(all, rule_conditions(config_.media));
    dirty_ = false;
}

void StyleEngine::element(ElementHandle e, const std::shared_ptr<const ComputedStyle> &parent)
{
    MatchContext mc { dom_ };
    const DeclBlock *inline_block = nullptr;
    std::string_view attr;
    if (dom_.attribute(e, "style", attr) && !attr.empty()) {
        auto &slot = inline_[e];
        slot = parse_style_attribute(std::string(attr));
        inline_block = slot.get();
    }
    ElementStyle &es = styles_[e];
    CascadedStyle c;
    WritingContext wc;
    if (parent) {
        ValueId mode = parent->get(PropertyId::WritingMode).id;
        wc.vertical = mode == ValueId::VerticalRl || mode == ValueId::VerticalLr || mode == ValueId::SidewaysRl || mode == ValueId::SidewaysLr;
        wc.rl = mode == ValueId::VerticalRl || mode == ValueId::SidewaysRl;
        wc.rtl = parent->get(PropertyId::Direction).id == ValueId::Rtl;
    }
    cascade(rules_, e, mc, c, PseudoElement::None, inline_block, wc);
    std::shared_ptr<const ComputedStyle> self = compute_style(c, parent, config_.compute, wc);
    es.style = self;
    if (!root_)
        root_ = self;
    for (size_t i = 0; i < size_t(StyledPseudo::Count); i++) {
        PseudoElement pe = pseudo_element_of(StyledPseudo(i));
        if (!rules_.has_pseudo(pe))
            continue;
        CascadedStyle pc;
        cascade(rules_, e, mc, pc, pe, nullptr, wc);
        if (!pc.items.empty() || !pc.custom.empty())
            es.pseudo[i] = compute_style(pc, self, config_.compute, wc);
    }
    for (ElementHandle k = dom_.first_child(e); k; k = dom_.next_sibling(k))
        element(k, self);
}

void StyleEngine::update(ElementHandle root)
{
    if (dirty_)
        rebuild();
    styles_.clear();
    inline_.clear();
    root_.reset();
    element(root, nullptr);
}

const ElementStyle *StyleEngine::get(ElementHandle e) const
{
    auto it = styles_.find(e);
    return it == styles_.end() ? nullptr : &it->second;
}

const ComputedStyle *StyleEngine::style(ElementHandle e) const
{
    const ElementStyle *s = get(e);
    return s ? s->style.get() : nullptr;
}

} // namespace veyra::css
