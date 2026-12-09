/* Parsing colors: hex, named, system and the color functions (css-color-4, css-color-5).
 *
 * A parsed color is a Value:
 *   Keyword  a named, system, or the currentcolor / transparent keyword
 *   Color    from hex: rgba, no items. From a function: id the function's space (Rgb, Hsl,
 *            Hwb, Lab, Lch, Oklab, Oklch, or color()'s Srgb, SrgbLinear, DisplayP3, ...), items
 *            the three channels and the alpha as plain numbers in the units compute/colors.cc
 *            expects (rgb 0..255; hsl and hwb saturation, lightness, whiteness and blackness
 *            as fractions; hues in degrees; alpha 0..1), `none` as a keyword. When a channel
 *            is math that can't be reduced yet, keep_pair is set and the items are as written.
 *   RelativeColor  rgb(from red r g b / a): id the space (or Alpha for alpha(from c / a)),
 *            items the origin color, the three channels and the alpha (as written: channel
 *            keywords, numbers, math), the alpha a Keyword Invalid when left out
 *   ColorMix items: the space (Keyword, Invalid when left out), the hue method (the same),
 *            then each color followed by its percentage (Keyword Invalid when left out)
 *   Function light-dark() and contrast-color(): items the colors */
#pragma once

#include "consume.h"

namespace veyra::css {

/* Blink's StyleColor::IsColorKeyword, on this engine's keyword order: the named colors,
   transparent, currentcolor, the deprecated system colors and the -webkit- / -internal- ones */
inline bool is_color_keyword(ValueId id)
{
    return (id >= ValueId::Aqua && id <= ValueId::InternalCurrentSearchTextColor) ||
           (id >= ValueId::Aliceblue && id <= ValueId::Yellowgreen) || id == ValueId::Menu;
}

Maybe consume_color(Stream &s, const Context &ctx);

} // namespace veyra::css
