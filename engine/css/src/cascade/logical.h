/* Logical properties (css-logical-1): margin-inline-start and the like name a side by the
 * writing mode, so they map onto the physical property they mean for an element. The cascade
 * does the mapping, so a logical and a physical declaration compete as one property. */
#pragma once

#include "../properties/properties.gen.h"

namespace veyra::css {

struct WritingContext {
    bool vertical = false; /* vertical-rl, vertical-lr, sideways-* */
    bool rl = false;       /* the block direction runs right to left: vertical-rl, sideways-rl */
    bool rtl = false;      /* direction: rtl */
    int index() const { return (vertical ? 4 : 0) + (rl ? 2 : 0) + (rtl ? 1 : 0); }
};

/* the physical property a logical one means in this context; others map to themselves */
PropertyId logical_to_physical(PropertyId id, const WritingContext &context);

} // namespace veyra::css
