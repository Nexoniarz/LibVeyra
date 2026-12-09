/* See rule_set.h */
#include "rule_set.h"

#include "../values/strings.h"

namespace veyra::css {

namespace {

bool is_custom_name(std::string_view n) { return n.size() > 2 && n[0] == '-' && n[1] == '-'; }

} // namespace

std::unique_ptr<DeclBlock> make_block(const StyleSheet &sheet, const std::vector<Declaration> &decls)
{
    auto b = std::make_unique<DeclBlock>();
    Context ctx;
    for (const Declaration &d : decls) {
        if (d.id == PropertyId::Invalid) {
            if (is_custom_name(d.name)) {
                CustomDecl c { std::string(d.name), sheet.serialize(d.value) };
                (d.important ? b->custom_important : b->custom_normal).push_back(std::move(c));
            }
            continue;
        }
        std::vector<Longhand> out;
        if (!parse_declaration(d.id, sheet.tokens(d.value), d.value.end - d.value.begin, ctx, out))
            continue;
        auto &dst = d.important ? b->important : b->normal;
        for (Longhand &l : out)
            dst.push_back(std::move(l));
    }
    return b;
}

std::unique_ptr<DeclBlock> parse_style_attribute(const std::string &text)
{
    std::vector<Declaration> decls;
    ParseOptions o;
    o.check = check_declaration;
    auto sheet = parse_declarations(text, decls, o);
    return make_block(*sheet, decls);
}

uint16_t RuleSet::layer_index(const std::string &path, bool anonymous)
{
    if (!anonymous) {
        auto it = layer_ids_.find(path);
        if (it != layer_ids_.end())
            return it->second;
    }
    uint16_t id = static_cast<uint16_t>(layer_names_.size());
    layer_names_.push_back(path);
    if (!anonymous)
        layer_ids_[path] = id;
    return id;
}

void RuleSet::index(const RuleEntry &e)
{
    uint32_t at = static_cast<uint32_t>(entries_.size() - 1);
    if (e.selector->pseudo_element != PseudoElement::None) {
        pseudos_.set(static_cast<size_t>(e.selector->pseudo_element));
        by_pseudo_[static_cast<size_t>(e.selector->pseudo_element) & 63].push_back(at);
        return; /* an element's own cascade never looks at these */
    }
    const Compound &c = e.selector->rightmost();
    const Component *id = nullptr, *cls = nullptr, *tag = nullptr;
    for (const Component &p : c.parts) {
        if (p.type == Component::Type::Id && !id) id = &p;
        else if (p.type == Component::Type::Class && !cls) cls = &p;
        else if (p.type == Component::Type::TagName && !tag) tag = &p;
    }
    if (id) by_id_[id->name].push_back(at);
    else if (cls) by_class_[cls->name].push_back(at);
    else if (tag) by_tag_[tag->name].push_back(at);
    else universal_.push_back(at);
}

void RuleSet::add_rules(const StyleSheet &sheet, const std::vector<std::unique_ptr<Rule>> &rules, CascadeOrigin origin,
                        const std::shared_ptr<const SelectorList> &parent, const std::vector<uint16_t> &layers_in,
                        const RuleConditions &c, std::string layer_prefix, const ContainerChain *chain)
{
    uint16_t layer = layers_in.empty() ? 0xFFFF : layers_in.back();
    for (const std::unique_ptr<Rule> &rp : rules) {
        const Rule &r = *rp;
        switch (r.type) {
        case RuleType::Style: case RuleType::NestedDeclarations: {
            std::shared_ptr<const SelectorList> list;
            if (r.type == RuleType::Style) {
                SelectorParseOptions so;
                so.parent = parent;
                so.nested = parent != nullptr;
                auto l = parse_selector_list(Stream(sheet.tokens(r.prelude), r.prelude.end - r.prelude.begin), so);
                if (!l)
                    break; /* an invalid selector drops the rule and what is nested in it */
                list = std::make_shared<const SelectorList>(std::move(*l));
            } else {
                list = parent;
                if (!list)
                    break;
            }
            Owned o;
            o.selectors = list;
            o.block = make_block(sheet, r.declarations);
            const DeclBlock *block = o.block.get();
            bool has_decls = !block->normal.empty() || !block->important.empty() || !block->custom_normal.empty() ||
                             !block->custom_important.empty();
            owned_.push_back(std::move(o));
            if (has_decls)
                for (const ComplexSelector &s : list->items) {
                    RuleEntry e;
                    e.selector = &s;
                    e.block = block;
                    e.origin = origin;
                    e.layer = layer;
                    e.order = next_order_;
                    e.chain = chain;
                    entries_.push_back(e);
                    index(e);
                }
            next_order_++;
            if (r.type == RuleType::Style)
                add_rules(sheet, r.children, origin, list, layers_in, c, layer_prefix, chain);
            break;
        }
        case RuleType::Media: case RuleType::Supports:
            if (!c.applies || c.applies(sheet, r))
                add_rules(sheet, r.children, origin, parent, layers_in, c, layer_prefix, chain);
            break;
        case RuleType::Container: {
            std::optional<ContainerQuerySet> set = parse_container_query_set(sheet.text(r.prelude));
            if (!set)
                break;
            chains_.push_back(chain ? *chain : ContainerChain());
            chains_.back().push_back(std::make_shared<const ContainerQuerySet>(std::move(*set)));
            add_rules(sheet, r.children, origin, parent, layers_in, c, layer_prefix, &chains_.back());
            break;
        }
        case RuleType::Scope: case RuleType::StartingStyle:
            if (c.applies && c.applies(sheet, r))
                add_rules(sheet, r.children, origin, parent, layers_in, c, layer_prefix, chain);
            break;
        case RuleType::LayerStatement:
            for (const auto &path : r.layers) {
                std::string full = layer_prefix;
                for (std::string_view part : path) {
                    if (!full.empty()) full += '.';
                    full += part;
                }
                layer_index(full, false);
            }
            break;
        case RuleType::LayerBlock: {
            std::string name;
            if (!r.layers.empty())
                for (std::string_view part : r.layers[0]) {
                    if (!name.empty()) name += '.';
                    name += part;
                }
            bool anon = name.empty();
            std::string full = anon ? layer_prefix + "<anon" + std::to_string(anon_++) + ">"
                                    : (layer_prefix.empty() ? name : layer_prefix + "." + name);
            std::vector<uint16_t> next = layers_in;
            next.push_back(layer_index(full, anon));
            add_rules(sheet, r.children, origin, parent, next, c, anon || !layer_prefix.empty() ? full : name, chain);
            break;
        }
        default: break; /* @font-face, @keyframes, @property... are collected elsewhere */
        }
    }
}

void RuleSet::add_sheet(const SheetInput &in, const RuleConditions &c)
{
    if (in.sheet)
        add_rules(*in.sheet, in.sheet->rules, in.origin, nullptr, {}, c, "");
}

void RuleSet::build(const std::vector<SheetInput> &sheets, const RuleConditions &conditions)
{
    owned_.clear(); chains_.clear(); entries_.clear(); layer_names_.clear(); layer_ids_.clear();
    by_id_.clear(); by_class_.clear(); by_tag_.clear(); universal_.clear(); pseudos_.reset();
    for (auto &v : by_pseudo_) v.clear();
    next_order_ = 0; anon_ = 0;
    owned_.reserve(1024);
    for (const SheetInput &s : sheets)
        add_sheet(s, conditions);
}

void RuleSet::candidates(ElementHandle e, const MatchDom &dom, std::vector<const RuleEntry *> &out, PseudoElement pseudo) const
{
    if (pseudo != PseudoElement::None) {
        for (uint32_t i : by_pseudo_[static_cast<size_t>(pseudo) & 63]) out.push_back(&entries_[i]);
        return;
    }
    auto take = [&](const std::vector<uint32_t> &v) {
        for (uint32_t i : v)
            out.push_back(&entries_[i]);
    };
    if (auto id = dom.id(e); !id.empty()) {
        auto it = by_id_.find(id);
        if (it != by_id_.end()) take(it->second);
    }
    dom.for_each_class(e, [&](std::string_view cls) {
        auto it = by_class_.find(cls);
        if (it != by_class_.end()) take(it->second);
    });
    {
        std::string_view tag = dom.local_name(e);
        bool upper = false;
        for (char ch : tag) upper |= ch >= 'A' && ch <= 'Z';
        if (!upper) {
            auto it = by_tag_.find(tag);
            if (it != by_tag_.end()) take(it->second);
        } else {
            std::string low(tag);
            for (char &ch : low) ch = ascii_lower(ch);
            auto it = by_tag_.find(low);
            if (it != by_tag_.end()) take(it->second);
        }
    }
    take(universal_);
}

} // namespace veyra::css
