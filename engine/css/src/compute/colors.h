/* Colors' computed values (css-color-4 15, css-color-5): a parsed color, resolved against
   what the element knows (the color scheme, its currentcolor), as a Color value in the form
   serialization writes. */
#pragma once

#include "../values/value.h"

#include <optional>

namespace veyra::css {

struct ColorEnv {
    bool dark = false;               /* the used color scheme is dark: light-dark() and the system colors */
    const Value *currentcolor = nullptr; /* the element's color, a computed color; null when there isn't one */
};

bool is_color(const Value &v);
bool uses_currentcolor(const Value &v);
/* nullopt when v isn't a color, or uses currentcolor with none given */
std::optional<Value> compute_color(const Value &v, const ColorEnv &env);

} // namespace veyra::css
