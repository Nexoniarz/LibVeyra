/* Parsing selectors from tokens (selectors-4 grammar, forgiving lists as Chrome has them). */
#pragma once

#include "../values/consume.h"
#include "selector.h"

#include <optional>

namespace veyra::css {

struct SelectorParseOptions {
    /* the enclosing style rule's selectors: what `&` stands for, and what a relative
       (nested) selector hangs off. Null at the top level, where & is :scope. */
    std::shared_ptr<const SelectorList> parent;
    bool nested = false;      /* the selectors are in a nested rule: relative ones get an implied & */
    bool allow_pseudo_element = true;
    /* in @scope with no enclosing style rule: & and the implied prefix are :where(:scope) (no
       specificity), and a selector naming :scope gets no implied prefix */
    bool scoped = false;
};

/* A rule's prelude: the whole stream must be a selector list. nullopt when it isn't valid
   (the rule is then dropped). */
std::optional<SelectorList> parse_selector_list(Stream s, const SelectorParseOptions &options);

/* the argument of :has(), :is() etc. use the same machinery */

} // namespace veyra::css
