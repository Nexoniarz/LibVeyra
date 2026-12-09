/* Longhands and shorthands that exist only in specs (no Blink grammar to port): see spec_only.cc */
#pragma once

#include "longhands.h"

namespace veyra::css {

/* nullopt with ported = false when id isn't one of them */
Maybe spec_only_longhand(PropertyId id, Stream &s, const Context &ctx, bool &ported);
bool spec_only_shorthand(PropertyId id, Stream &s, const Context &ctx, std::vector<Longhand> &out, bool &ported);

} // namespace veyra::css
