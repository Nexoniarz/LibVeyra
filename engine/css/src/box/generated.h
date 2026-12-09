/* Generated content (docs/box-tree.md, Step 5): counters, content lists,
 * quotes, list markers' text.
 *
 * Ours, from css-lists-3 4 (counters: inheritance 4.4, instantiation,
 * counter-reset/-set/-increment, the list-item counter) and css-content-3
 * (content, quotes). Blink's counter code (layout_counter.cc) is LGPL. */
#pragma once

#include "../compute/computed.h"
#include "counter_styles.h"

#include <string>
#include <vector>

namespace aperture::css {

struct Counter {
    std::string name;
    const void *origin = nullptr; /* the element (or pseudo-element) that instantiated it */
    long long value = 0;
    bool reversed = false; /* reversed(): list-item's implicit increment is -1 */
};
using CounterSet = std::vector<Counter>; /* innermost of a name last */

/* css-lists-3 4.4: an element's counters, from its parent's, its preceding
   sibling's (the parent's when it has none) and the values of the element
   just before it in tree order */
CounterSet inherit_counters(const CounterSet &parent, const CounterSet &sibling, const CounterSet &preceding);

/* counter-reset, counter-set, counter-increment (in that order), and a list
   item's implicit list-item increment */
void apply_counters(CounterSet &set, const ComputedStyle &style, const void *origin, bool list_item);

/* the innermost counter of name's value (instantiated at 0 when there's none) */
long long counter_value(CounterSet &set, const std::string &name, const void *origin);

/* one part of a content list, once resolved */
struct ContentPart {
    bool image = false;
    std::string text; /* text, or an image's url */
    Value value;      /* the image as computed */
};

/* the depth quotes are at, in tree order (css-content-3 4.2) */
struct QuoteState {
    int depth = 0;
};

/* a content value's parts: strings, counter()/counters(), quotes, images.
   nullopt-like: empty when content is normal or none */
std::vector<ContentPart> content_parts(const Value &content, CounterSet &set, const void *origin,
                                       const ComputedStyle &style, QuoteState &quotes, const CounterStyles &styles);

/* a list marker's text from list-style-type (a counter style, symbols(),
   or a string) for counter value value; empty for none */
std::string marker_text(const ComputedStyle &style, long long value, const CounterStyles &styles);

} // namespace aperture::css
