/* A computed color as 8-bit sRGB, for painting. */
#pragma once

#include "../values/value.h"

#include <cstdint>

namespace veyra::css {

struct Rgba {
    uint8_t r = 0, g = 0, b = 0, a = 0;
    bool operator==(const Rgba &o) const { return r == o.r && g == o.g && b == o.b && a == o.a; }
};

/* `current` is what currentcolor means (the element's computed color). Colors in other spaces
   (lab, oklch, display-p3, color(xyz)...) are converted and clipped to sRGB. False if v is not
   a color value. */
bool to_rgba(const Value &v, const Rgba &current, Rgba &out);

} // namespace veyra::css
