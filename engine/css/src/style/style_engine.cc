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

StyleEngine::StyleEngine(const MatchDom &dom, StyleConfig config) : dom_(dom), config_(std::move(config))
{
    animator_.set_trigger_resolver([this](ElementHandle e, const std::string &name, bool was, bool &active) {
        TimelineContext cx = timeline_context();
        return trigger_active(cx, e, name, was, active);
    });
}

TimelineContext StyleEngine::timeline_context() const
{
    TimelineContext cx;
    cx.dom = &dom_;
    cx.source = scroll_source_;
    cx.style = [this](ElementHandle x) -> const ComputedStyle * {
        if (x == timeline_self_) return timeline_self_style_;
        if (const ComputedStyle *st = style(x)) return st;
        /* named timelines and triggers may be declared later in the tree (timeline-scope, trigger-scope):
           until restyled, those elements answer with their style before this update */
        return animator_.previous_style(x);
    };
    return cx;
}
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
    RuleConditions conditions = rule_conditions(config_.media);
    rules_.build(all, conditions);
    registry_.clear();
    for (const SheetInput &s : all)
        if (s.sheet) collect_registered(*s.sheet, registry_);
    functions_.clear();
    for (const auto &s : sheets_)
        if (s.sheet) collect_functions(*s.sheet, functions_, conditions);
    animator_.set_sheets(all, conditions);
    rules_.container_check = [this](const ContainerChain &chain, ElementHandle element, bool pseudo) {
        ContainerLookup lookup = [this](ElementHandle el, ContainerInfo &out) {
            const ComputedStyle *st = style(el);
            if (!st)
                return false;
            out = ContainerInfo();
            auto has = [](const Value &v, ValueId id) {
                if (v.is(id)) return true;
                for (const Value &i : v.items)
                    if (i.is(id)) return true;
                return false;
            };
            const Value &type = st->get(PropertyId::ContainerType);
            out.size = has(type, ValueId::Size);
            out.inline_size = has(type, ValueId::InlineSize);
            out.scroll_state = has(type, ValueId::ScrollState);
            out.custom = &st->custom();
            const Value &names = st->get(PropertyId::ContainerName);
            auto name_of = [](const Value &v) { return v.kind == ValueKind::Keyword ? std::string(value_name(v.id)) : v.text; };
            if (names.kind == ValueKind::List) { for (const Value &n : names.items) out.names.push_back(name_of(n)); }
            else if (names.kind != ValueKind::Keyword || names.id != ValueId::None) out.names.push_back(name_of(names));
            out.font_size = st->font_px();
            out.root_font_size = root_ ? root_->font_px() : st->font_px();
            out.viewport_w = config_.compute.viewport_width;
            out.viewport_h = config_.compute.viewport_height;
            auto it = container_sizes_.find(el);
            if (it != container_sizes_.end()) {
                out.width = it->second.first;
                out.height = it->second.second;
            } else {
                const Value &w = st->get(PropertyId::Width), &hh = st->get(PropertyId::Height);
                if (w.kind == ValueKind::Numeric && w.unit == Unit::Px) out.width = w.number;
                if (hh.kind == ValueKind::Numeric && hh.unit == Unit::Px) out.height = hh.number;
            }
            return true;
        };
        /* a pseudo-element is queried from its originating element; an element from its parent */
        ElementHandle start = pseudo ? element : dom_.parent(element);
        for (const auto &set : chain)
            if (!container_query_set_matches(*set, start, dom_, lookup))
                return false;
        return true;
    };
    dirty_ = false;
}

namespace {

/* a style a sibling can take as it is: nothing in it depends on the element (animations, transitions,
   and table cells, whose collapsed borders layout keys by style) */
bool shareable(const ComputedStyle &s)
{
    const Value &names = s.get(PropertyId::AnimationName);
    bool anim = !(names.is(ValueId::None) || (names.kind == ValueKind::CommaList && names.items.size() == 1 && names.items[0].is(ValueId::None)));
    if (anim) return false;
    const Value &dur = s.get(PropertyId::TransitionDuration), &delay = s.get(PropertyId::TransitionDelay);
    auto zero = [](const Value &v) {
        if (v.kind == ValueKind::Numeric) return v.number == 0;
        if (v.kind == ValueKind::CommaList) {
            for (const Value &i : v.items)
                if (!(i.kind == ValueKind::Numeric && i.number == 0)) return false;
            return true;
        }
        return false;
    };
    if (!zero(dur) || !zero(delay)) return false;
    if (s.get(PropertyId::Display).is(ValueId::TableCell)) return false;
    return true;
}

bool same_cascade(const CascadedStyle &a, const CascadedStyle &b)
{
    return a.items == b.items && a.custom == b.custom;
}

} // namespace

const StyleEngine::ShareSlot::Entry *StyleEngine::ShareSlot::find(const CascadedStyle &c) const
{
    for (const Entry &e : entries)
        if (same_cascade(e.cascaded, c)) return &e;
    return nullptr;
}

void StyleEngine::ShareSlot::add(const CascadedStyle &c, const std::shared_ptr<const ComputedStyle> &style)
{
    if (entries.size() < kSize) {
        entries.push_back({ c, style });
        return;
    }
    entries[next] = { c, style };
    next = (next + 1) % kSize;
}

void StyleEngine::element(ElementHandle e, const std::shared_ptr<const ComputedStyle> &parent, ShareSlot *sibling)
{
    MatchContext mc { dom_ };
    mc.filter = &filter_;
    mc.sibling_index = &sibling_index_;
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
    ComputeContext cx = config_.compute;
    cx.container_w = cq_w_; cx.container_h = cq_h_;
    cx.saw_container_units = &uses_cq_;
    if (!registry_.empty() && registry_matters(registry_)) cx.registry = &registry_;
    if (!functions_.empty()) cx.functions = &functions_;
    const ShareSlot::Entry *hit = sibling && !inline_block && !sibling->entries.empty() ? sibling->find(c) : nullptr;
    bool share = hit && !animator_.has_state(e);
    bool overridden = false;
    std::shared_ptr<const ComputedStyle> self;
    if (share) {
        self = hit->style;
        shared_count_++;
    } else {
        self = compute_style(c, parent, cx, wc);
        /* @starting-style: an element appearing now transitions from its starting style */
        if (rules_.has_starting_rules() && animator_.appearing(e) && self->get(PropertyId::Display).id != ValueId::None) {
            CascadedStyle sc;
            cascade(rules_, e, mc, sc, PseudoElement::None, inline_block, wc, true);
            animator_.set_starting(e, compute_style(sc, parent, cx, wc));
        }
        {
            timeline_self_ = e;
        timeline_self_style_ = self.get();
        const std::vector<Longhand> &ov = animator_.overrides(e, *self, parent, cx, wc);
        timeline_self_ = nullptr;
            const auto &cov = animator_.custom_overrides();
            overridden = !ov.empty() || !cov.empty();
            if (overridden) {
                for (const Longhand &l : ov) {
                    PropertyId id = logical_to_physical(l.id, wc);
                    bool found = false;
                    for (auto &it : c.items)
                        if (it.first == id) { it.second = &l.value; found = true; break; }
                    if (!found) c.items.emplace_back(id, &l.value);
                }
                for (const auto &[name, text] : cov) c.custom[name] = text; /* registered custom properties */
                self = compute_style(c, parent, cx, wc);
            }
        }
    }
    if (sibling && !share && !hit && !inline_block && !overridden && shareable(*self))
        sibling->add(c, self);
    es.declared.reset();
    for (size_t k = 0; k < c.items.size(); k++) /* the user-agent sheet's values count as initial ones */
        if (size_t(c.items[k].first) < kPropertyCount && !(k < c.origins.size() && c.origins[k] == CascadeOrigin::UserAgent))
            es.declared.set(size_t(c.items[k].first));
    es.style = self;
    if (!root_)
        root_ = self;
    /* this element is the query container of its pseudo-elements and descendants */
    double saved_w = cq_w_, saved_h = cq_h_;
    container_extent(e, *self, cq_w_, cq_h_);
    cx.container_w = cq_w_; cx.container_h = cq_h_;
    es.engine = this;
    es.element = e;
    es.cq_w = cq_w_; es.cq_h = cq_h_;
    es.vertical = wc.vertical; es.rl = wc.rl; es.rtl = wc.rtl;
    es.lazy = 0;
    for (size_t i = 0; i < size_t(StyledPseudo::Count); i++) {
        PseudoElement pe = pseudo_element_of(StyledPseudo(i));
        if (!rules_.has_pseudo(pe))
            continue;
        StyledPseudo sp = StyledPseudo(i);
        if (sp != StyledPseudo::Before && sp != StyledPseudo::After && sp != StyledPseudo::Marker) {
            es.lazy |= uint8_t(1u << i); /* ::selection, ::placeholder...: when someone asks */
            continue;
        }
        CascadedStyle pc;
        cascade(rules_, e, mc, pc, pe, nullptr, wc);
        if (!pc.items.empty() || !pc.custom.empty())
            es.pseudo[i] = compute_style(pc, self, cx, wc);
    }
    ShareSlot kids;
    ElementHandle first = dom_.first_child(e);
    if (first) filter_.push(dom_, e);
    for (ElementHandle k = first; k; k = dom_.next_sibling(k))
        element(k, self, &kids);
    if (first) filter_.pop(dom_, e);
    cq_w_ = saved_w; cq_h_ = saved_h;
}

void StyleEngine::set_scroll_source(const ScrollSource *source)
{
    scroll_source_ = source;
    if (!source) { animator_.set_timeline_resolver(nullptr); return; }
    animator_.set_timeline_resolver([this](ElementHandle e, const Value &tl, const Value &rs, const Value &re, double &p) {
        return timeline_progress(timeline_context(), e, tl, rs, re, p);
    });
}

void StyleEngine::container_extent(ElementHandle e, const ComputedStyle &st, double &w, double &h) const
{
    const Value &type = st.get(PropertyId::ContainerType);
    auto has = [&](ValueId id) {
        if (type.is(id)) return true;
        for (const Value &i : type.items)
            if (i.is(id)) return true;
        return false;
    };
    bool size = has(ValueId::Size), inl = size || has(ValueId::InlineSize);
    if (!inl)
        return;
    double cw = -1, ch = -1;
    auto it = container_sizes_.find(e);
    if (it != container_sizes_.end()) {
        cw = it->second.first;
        ch = it->second.second;
    } else { /* before the first layout: a definite px size, when the style has one */
        const Value &wv = st.get(PropertyId::Width), &hv = st.get(PropertyId::Height);
        if (wv.kind == ValueKind::Numeric && wv.unit == Unit::Px) cw = wv.number;
        if (hv.kind == ValueKind::Numeric && hv.unit == Unit::Px) ch = hv.number;
    }
    if (cw >= 0) w = cw;
    if (size && ch >= 0) h = ch;
}

void StyleEngine::seed_filter(ElementHandle e)
{
    filter_ = AncestorFilter();
    for (ElementHandle a = dom_.parent(e); a; a = dom_.parent(a)) filter_.push(dom_, a);
}

void StyleEngine::update(ElementHandle root)
{
    if (dirty_)
        rebuild();
    std::unordered_map<ElementHandle, std::shared_ptr<const ComputedStyle>> before;
    before.reserve(styles_.size());
    for (const auto &[el, es] : styles_) before.emplace(el, es.style);
    animator_.begin_update(std::move(before));
    styles_.clear();
    inline_.clear();
    root_.reset();
    cq_w_ = cq_h_ = -1;
    uses_cq_ = false;
    shared_count_ = 0;
    seed_filter(root);
    sibling_index_.clear();
    element(root, nullptr);
    animator_.end_update();
    sibling_index_.clear();
}

void StyleEngine::update_subtree(ElementHandle e)
{
    ElementHandle parent = dom_.parent(e);
    const ElementStyle *ps = parent ? get(parent) : nullptr;
    /* the root restyled on its own keeps everything else (and their transitions); an element whose parent
       has no style yet needs a whole update */
    if (parent ? !ps || !ps->style : !get(e)) {
        update(e);
        return;
    }
    if (dirty_)
        rebuild();
    std::shared_ptr<const ComputedStyle> parent_style = ps ? ps->style : nullptr;
    if (!parent) root_.reset(); /* the root's style is about to be replaced */
    /* the subtree's old styles are the "before" for transitions; then they go */
    std::unordered_map<ElementHandle, std::shared_ptr<const ComputedStyle>> before;
    std::vector<ElementHandle> stack { e };
    while (!stack.empty()) {
        ElementHandle n = stack.back();
        stack.pop_back();
        auto it = styles_.find(n);
        if (it != styles_.end()) before.emplace(n, it->second.style);
        for (ElementHandle k = dom_.first_child(n); k; k = dom_.next_sibling(k)) stack.push_back(k);
    }
    animator_.begin_update(std::move(before));
    stack.assign(1, e);
    while (!stack.empty()) {
        ElementHandle n = stack.back();
        stack.pop_back();
        styles_.erase(n);
        inline_.erase(n);
        for (ElementHandle k = dom_.first_child(n); k; k = dom_.next_sibling(k)) stack.push_back(k);
    }
    /* the container units of the subtree come from its ancestors, nearest first */
    cq_w_ = cq_h_ = -1;
    {
        std::vector<ElementHandle> chain;
        for (ElementHandle a = parent; a; a = dom_.parent(a)) chain.push_back(a);
        for (auto r = chain.rbegin(); r != chain.rend(); ++r)
            if (const ElementStyle *as = get(*r); as && as->style) container_extent(*r, *as->style, cq_w_, cq_h_);
    }
    seed_filter(e);
    sibling_index_.clear();
    element(e, parent_style);
    sibling_index_.clear();
    animator_.end_update(true);
}

const ComputedStyle *ElementStyle::pseudo_style(StyledPseudo p) const
{
    size_t i = size_t(p);
    if (lazy & (1u << i)) {
        lazy = uint8_t(lazy & ~(1u << i));
        if (engine) pseudo[i] = engine->compute_pseudo(*this, p);
    }
    return pseudo[i].get();
}

std::shared_ptr<const ComputedStyle> StyleEngine::compute_pseudo(const ElementStyle &es, StyledPseudo p) const
{
    PseudoElement pe = pseudo_element_of(p);
    if (!es.style || !rules_.has_pseudo(pe)) return nullptr;
    MatchContext mc { dom_ };
    WritingContext wc;
    wc.vertical = es.vertical; wc.rl = es.rl; wc.rtl = es.rtl;
    CascadedStyle pc;
    cascade(rules_, es.element, mc, pc, pe, nullptr, wc);
    if (pc.items.empty() && pc.custom.empty()) return nullptr;
    ComputeContext cx = config_.compute;
    cx.container_w = es.cq_w; cx.container_h = es.cq_h;
    if (!registry_.empty() && registry_matters(registry_)) cx.registry = &registry_;
    if (!functions_.empty()) cx.functions = &functions_;
    return compute_style(pc, es.style, cx, wc);
}

bool StyleEngine::declared(ElementHandle e, PropertyId id) const
{
    bool inherits = property_inherited(id);
    for (ElementHandle x = e; x; x = dom_.parent(x)) {
        const ElementStyle *es = get(x);
        if (!es) return false;
        if (es->declared.test(size_t(id))) return true;
        if (!inherits) return false;
    }
    return false;
}

void StyleEngine::forget(ElementHandle e)
{
    styles_.erase(e);
    inline_.erase(e);
    animator_.forget(e);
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
