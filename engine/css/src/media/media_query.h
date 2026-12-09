/* @media (mediaqueries-4/5) and @supports (css-conditional-3/4): evaluating a prelude
 * against what the host says about the device, and against what this engine can parse. */
#pragma once

#include "../cascade/rule_set.h"
#include "../parser/token.h"

#include <cstddef>

namespace veyra::css {

struct MediaValues {
    double width = 1280, height = 800;           /* the viewport, in px */
    double device_width = 1280, device_height = 800;
    double resolution = 1;                       /* dppx */
    bool print = false;                          /* the media type: print, else screen */
    bool dark = false;                           /* prefers-color-scheme */
    bool reduced_motion = false;
    bool high_contrast = false;                  /* prefers-contrast: more */
    bool forced_colors = false;
    bool can_hover = true;                       /* hover and any-hover */
    enum class Pointer : uint8_t { None, Coarse, Fine } pointer = Pointer::Fine;
    int color_bits = 8;                          /* per component */
    bool scripting = true;
    double font_px = 16;                         /* em in a query: the initial font size */
};

/* a media query list's tokens; an empty list matches everything. Unknown features make
   their query false, as the spec has it (an unparseable list matches nothing). */
bool media_matches(const Token *tokens, size_t count, const MediaValues &values);

/* a @supports condition: declarations this engine accepts, selector(), not/and/or */
bool supports_matches(const Token *tokens, size_t count);

/* what the RuleSet asks about @media/@supports (and false for container, scope and
   starting-style rules until those exist) */
RuleConditions rule_conditions(const MediaValues &values);

} // namespace veyra::css
