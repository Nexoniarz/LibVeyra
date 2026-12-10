/* See cascade.h */
#include "cascade.h"
#include "../selectors/bloom.h"

#include <algorithm>

namespace veyra::css {

namespace {

/* Precedence, low to high: UA, user, author normal; author, user, UA important. Layers: in
   order for normal declarations, reversed for important; unlayered ones beat layered for
   normal and lose to them for important. */
/* after layers: specificity, then scope proximity (css-cascade-6: the nearer @scope root wins; unscoped
   declarations are infinitely far), then order */
struct Key {
    uint64_t hi = 0; /* rank << 56 | style-attribute << 48 | layer << 32 | specificity */
    uint16_t prox = 0;
    uint32_t order = 0;
    bool operator<(const Key &o) const
    {
        if (hi != o.hi) return hi < o.hi;
        if (prox != o.prox) return prox < o.prox;
        return order < o.order;
    }
};

Key make_key(CascadeOrigin origin, bool important, bool attached, uint16_t layer, uint32_t specificity, uint32_t order,
             uint16_t proximity)
{
    uint64_t rank;
    if (!important) rank = origin == CascadeOrigin::UserAgent ? 0 : origin == CascadeOrigin::User ? 1 : 2;
    else rank = origin == CascadeOrigin::Author ? 3 : origin == CascadeOrigin::User ? 4 : 5;
    uint64_t l = important ? 0xFFFFu - layer : layer;
    return { (rank << 56) | (uint64_t(attached) << 48) | (l << 32) | specificity, proximity, order };
}

/* is `e` in a scope rooted at `root`: no scoping limit between them (both included) */
bool below_limit(const ScopeInfo &s, ElementHandle e, ElementHandle root, const MatchContext &cx)
{
    if (!s.end) return true;
    MatchContext at { cx.dom, root, cx.quirks };
    for (ElementHandle x = e;; x = cx.dom.parent(x)) {
        if (matches(*s.end, x, at)) return false;
        if (x == root || !x) return true;
    }
}

bool in_scope(const ScopeInfo &s, ElementHandle e, const MatchContext &cx);

/* the scope's roots for `e`, nearest first, with the generations between */
void scope_roots(const ScopeInfo &s, ElementHandle e, const MatchContext &cx, std::vector<std::pair<ElementHandle, int>> &out)
{
    int hops = 0;
    for (ElementHandle a = e; a; a = cx.dom.parent(a), hops++) {
        bool root;
        if (s.start) root = matches(*s.start, a, cx);
        else root = cx.dom.parent(a) == nullptr;
        if (!root || (s.outer && !in_scope(*s.outer, a, cx)) || !below_limit(s, e, a, cx)) continue;
        out.emplace_back(a, hops);
    }
}

bool in_scope(const ScopeInfo &s, ElementHandle e, const MatchContext &cx)
{
    std::vector<std::pair<ElementHandle, int>> r;
    scope_roots(s, e, cx, r);
    return !r.empty();
}

struct Applier {
    CascadedStyle &out;
    const WritingContext &writing;
    int16_t slot[kPropertyCount];
    std::vector<Key> keys; /* parallel to out.items */
    std::map<std::string, Key> custom_keys;

    Applier(CascadedStyle &o, const WritingContext &w) : out(o), writing(w)
    {
        for (int16_t &s : slot) s = -1;
    }

    void apply(const DeclBlock &b, CascadeOrigin origin, bool attached, uint16_t layer, uint32_t specificity, uint32_t order,
               uint16_t proximity = 0)
    {
        for (int imp = 0; imp < 2; imp++) {
            Key k = make_key(origin, imp == 1, attached, layer, specificity, order, proximity);
            for (const Longhand &l : imp ? b.important : b.normal) {
                PropertyId id = logical_to_physical(l.id, writing);
                size_t i = static_cast<size_t>(id);
                int16_t at = slot[i];
                if (at < 0) {
                    slot[i] = static_cast<int16_t>(out.items.size());
                    out.items.emplace_back(id, &l.value);
                    out.origins.push_back(origin);
                    keys.push_back(k);
                } else if (!(k < keys[at])) { /* later declarations at the same key win */
                    out.items[at].second = &l.value;
                    out.origins[size_t(at)] = origin;
                    keys[at] = k;
                }
            }
            for (const CustomDecl &c : imp ? b.custom_important : b.custom_normal) {
                auto it = custom_keys.find(c.name);
                if (it == custom_keys.end() || !(k < it->second)) {
                    out.custom[c.name] = c.text;
                    custom_keys[c.name] = k;
                }
            }
        }
    }
};

} // namespace

void cascade(const RuleSet &rules, ElementHandle element, const MatchContext &context, CascadedStyle &out,
             PseudoElement pseudo, const DeclBlock *inline_style, const WritingContext &writing, bool starting)
{
    out.items.clear();
    out.origins.clear();
    out.custom.clear();
    struct Hit { const RuleEntry *e; uint16_t prox; };
    thread_local std::vector<const RuleEntry *> cand;
    thread_local std::vector<Hit> hit;
    thread_local std::vector<std::pair<ElementHandle, int>> roots;
    cand.clear();
    hit.clear();
    rules.candidates(element, context.dom, cand, pseudo);
    /* a rule with several selectors can be a candidate through more than one: the one that
       matches with the highest specificity counts, and each entry is its own selector, so a
       rule is applied once per matching selector; the strongest wins on key anyway */
    const AncestorFilter *filter = context.quirks ? nullptr : context.filter;
    for (const RuleEntry *e : cand) {
        if (e->starting && !starting) continue; /* @starting-style: only for the starting style */
        if (filter && e->ancestor_hashes[0]) {
            bool may = true;
            for (uint32_t h : e->ancestor_hashes)
                if (h && !filter->may_contain(h)) { may = false; break; }
            if (!may) continue; /* no ancestor has what the selector needs */
        }
        if (e->chain && !(rules.container_check && rules.container_check(*e->chain, element, pseudo != PseudoElement::None)))
            continue;
        if (!e->scope) {
            if (matches(*e->selector, element, context, pseudo)) hit.push_back({ e, 0 });
            continue;
        }
        roots.clear();
        scope_roots(*e->scope, element, context, roots);
        for (const auto &[root, hops] : roots) { /* nearest root first */
            MatchContext at { context.dom, root, context.quirks, context.filter, context.sibling_index };
            if (matches(*e->selector, element, at, pseudo)) {
                hit.push_back({ e, static_cast<uint16_t>(0xFFFF - std::min(hops, 0xFFFE)) });
                break;
            }
        }
    }
    if (hit.empty() && !(inline_style && pseudo == PseudoElement::None))
        return;
    std::stable_sort(hit.begin(), hit.end(), [](const Hit &a, const Hit &b) { return a.e->order < b.e->order; });
    Applier ap(out, writing);
    for (const Hit &h : hit)
        ap.apply(*h.e->block, h.e->origin, false, h.e->layer, h.e->selector->specificity, h.e->order, h.prox);
    if (inline_style && pseudo == PseudoElement::None)
        ap.apply(*inline_style, CascadeOrigin::Author, true, 0xFFFF, 0, 0xFFFFFFFFu);
}

} // namespace veyra::css
