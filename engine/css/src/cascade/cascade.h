/* Cascading one element (css-cascade-5 6): of every declaration that applies, the winner
 * per property by importance, origin, layer, specificity, then source order. The result is
 * the cascaded values: CSS-wide keywords and var() text are still unresolved (compute does
 * that), shorthands are already spread onto longhands and logical properties mapped onto
 * physical ones. Only declared properties are stored. */
#pragma once

#include "logical.h"
#include "rule_set.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace veyra::css {

struct CascadedStyle {
    std::vector<std::pair<PropertyId, const Value *>> items; /* declared properties; values live in the RuleSet's blocks */
    std::vector<CascadeOrigin> origins;              /* the winning declaration's origin, parallel to items (may be shorter) */
    std::map<std::string, std::string> custom;       /* --name -> value text */

    const Value *find(PropertyId id) const
    {
        for (const auto &i : items)
            if (i.first == id) return i.second;
        return nullptr;
    }
    bool declared(PropertyId id) const { return find(id) != nullptr; }
    const Value &get(PropertyId id) const
    {
        static const Value none;
        const Value *v = find(id);
        return v ? *v : none;
    }
};

/* The result points into the rule set and the inline block: keep both alive while it is used.
   `inline_style` is the element's style="" block (beats every rule; !important in it beats
   author !important). `pseudo` selects rules that style that pseudo-element of the element.
   `writing` says how logical properties map. */
void cascade(const RuleSet &rules, ElementHandle element, const MatchContext &context, CascadedStyle &out,
             PseudoElement pseudo = PseudoElement::None, const DeclBlock *inline_style = nullptr,
             const WritingContext &writing = {}, bool starting = false);

} // namespace veyra::css
