/* Computed values (css-cascade-5 7): the cascaded style of an element resolved against its
 * parent. var() is substituted and the value parsed again, CSS-wide keywords are resolved,
 * inherited properties are taken from the parent, and relative units become px (em, rem,
 * vw, absolute units, calc() where its parts allow) and colors become concrete.
 *
 * Left for layout: percentages, auto, and calc() that mixes percentages and lengths.
 * revert and revert-layer behave as unset (the UA sheet isn't tracked separately yet);
 * ex, ch, cap, ic and lh are approximated from the font size until a font is known. */
#pragma once

#include "../cascade/cascade.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace veyra::css {

struct ComputeContext {
    double viewport_width = 1280, viewport_height = 800;
    bool dark = false; /* the used color scheme */
    double medium_font_px = 16;
};

struct ComputedStyle {
    std::vector<Value> values; /* by PropertyId; kind Keyword/Invalid where a property has no initial value yet */
    std::map<std::string, std::string> custom; /* resolved custom properties */
    double font_px = 16;

    ComputedStyle() : values(kPropertyCount) {}
    const Value &get(PropertyId id) const { return values[static_cast<size_t>(id)]; }
};

/* `parent` is the parent element's style (null for the root); `root` the root element's
   (null when this is it) */
std::shared_ptr<ComputedStyle> compute_style(const CascadedStyle &cascaded, const ComputedStyle *parent,
                                             const ComputedStyle *root, const ComputeContext &context);

/* the initial value of a property (Keyword/Invalid for ones with none yet) */
const Value &initial_value(PropertyId id);

} // namespace veyra::css
