/* See cascade.h */
#include "cascade.h"

#include <algorithm>

namespace veyra::css {

namespace {

/* Precedence, low to high: UA, user, author normal; author, user, UA important. Layers: in
   order for normal declarations, reversed for important; unlayered ones beat layered for
   normal and lose to them for important. */
struct Key {
    uint64_t hi = 0; /* rank << 56 | style-attribute << 48 | layer << 32 | specificity */
    uint32_t order = 0;
    bool operator<(const Key &o) const { return hi != o.hi ? hi < o.hi : order < o.order; }
};

Key make_key(CascadeOrigin origin, bool important, bool attached, uint16_t layer, uint32_t specificity, uint32_t order)
{
    uint64_t rank;
    if (!important) rank = origin == CascadeOrigin::UserAgent ? 0 : origin == CascadeOrigin::User ? 1 : 2;
    else rank = origin == CascadeOrigin::Author ? 3 : origin == CascadeOrigin::User ? 4 : 5;
    uint64_t l = important ? 0xFFFFu - layer : layer;
    return { (rank << 56) | (uint64_t(attached) << 48) | (l << 32) | specificity, order };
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

    void apply(const DeclBlock &b, CascadeOrigin origin, bool attached, uint16_t layer, uint32_t specificity, uint32_t order)
    {
        for (int imp = 0; imp < 2; imp++) {
            Key k = make_key(origin, imp == 1, attached, layer, specificity, order);
            for (const Longhand &l : imp ? b.important : b.normal) {
                PropertyId id = logical_to_physical(l.id, writing);
                size_t i = static_cast<size_t>(id);
                int16_t at = slot[i];
                if (at < 0) {
                    slot[i] = static_cast<int16_t>(out.items.size());
                    out.items.emplace_back(id, &l.value);
                    keys.push_back(k);
                } else if (!(k < keys[at])) { /* later declarations at the same key win */
                    out.items[at].second = &l.value;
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
             PseudoElement pseudo, const DeclBlock *inline_style, const WritingContext &writing)
{
    out.items.clear();
    out.custom.clear();
    thread_local std::vector<const RuleEntry *> cand, hit;
    cand.clear();
    hit.clear();
    rules.candidates(element, context.dom, cand, pseudo);
    /* a rule with several selectors can be a candidate through more than one: the one that
       matches with the highest specificity counts, and each entry is its own selector, so a
       rule is applied once per matching selector; the strongest wins on key anyway */
    for (const RuleEntry *e : cand)
        if (matches(*e->selector, element, context, pseudo) &&
            (!e->chain || (rules.container_check && rules.container_check(*e->chain, element, pseudo != PseudoElement::None))))
            hit.push_back(e);
    if (hit.empty() && !(inline_style && pseudo == PseudoElement::None))
        return;
    std::stable_sort(hit.begin(), hit.end(), [](const RuleEntry *a, const RuleEntry *b) { return a->order < b->order; });
    Applier ap(out, writing);
    for (const RuleEntry *e : hit)
        ap.apply(*e->block, e->origin, false, e->layer, e->selector->specificity, e->order);
    if (inline_style && pseudo == PseudoElement::None)
        ap.apply(*inline_style, CascadeOrigin::Author, true, 0xFFFF, 0, 0xFFFFFFFFu);
}

} // namespace veyra::css
