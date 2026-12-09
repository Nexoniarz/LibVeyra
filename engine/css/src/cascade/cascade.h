/* Cascading one element (css-cascade-5 6): of every declaration that applies, the winner
 * per property by importance, origin, layer, specificity, then source order. The result is
 * the cascaded values: CSS-wide keywords and var() text are still unresolved (compute does
 * that), shorthands are already spread onto longhands. */
#pragma once

#include "rule_set.h"

#include <map>
#include <string>
#include <vector>

namespace veyra::css {

struct CascadedStyle {
    std::vector<Value> values;      /* by PropertyId */
    std::vector<uint8_t> has;       /* 1 where values[id] was declared */
    std::map<std::string, std::string> custom; /* --name -> value text */

    CascadedStyle() : values(kPropertyCount), has(kPropertyCount, 0) {}
    bool declared(PropertyId id) const { return has[static_cast<size_t>(id)] != 0; }
    const Value &get(PropertyId id) const { return values[static_cast<size_t>(id)]; }
};

/* `inline_style` is the element's style="" block (author origin, beats every rule's normal
   declarations; !important in it beats author !important). `pseudo` selects rules that style
   that pseudo-element of the element. */
void cascade(const RuleSet &rules, ElementHandle element, const MatchContext &context, CascadedStyle &out,
             PseudoElement pseudo = PseudoElement::None, const DeclBlock *inline_style = nullptr);

} // namespace veyra::css
