/* From layout to drawing commands, in CSS painting order (CSS 2.1 Appendix E, simplified).
 *
 * The host renders a flat list: it needs fill, stroke, text, clip, opacity and (for images and
 * gradients) a hook that reads the style. Everything is resolved here: colors are sRGB bytes,
 * radii are px, borders are per side. Order handles stacking contexts (z-index, positioned
 * boxes, opacity, transform), overflow clipping, visibility and text decorations.
 *
 * Not yet: transforms and filters (their boxes still form stacking contexts), floats,
 * images and gradients beyond a BackgroundImage item that points at the style (the host
 * decodes and positions them), blend modes, text-overflow, scrollbars. */
#pragma once

#include "../layout/layout.h"
#include "color.h"

#include <string>
#include <vector>

namespace veyra::css {

enum class LineStyle : uint8_t { None, Hidden, Solid, Dashed, Dotted, Double, Groove, Ridge, Inset, Outset };

struct CornerRadii {
    /* horizontal and vertical radius of each corner, in px */
    double tl_x = 0, tl_y = 0, tr_x = 0, tr_y = 0, br_x = 0, br_y = 0, bl_x = 0, bl_y = 0;
    bool any() const { return tl_x > 0 || tl_y > 0 || tr_x > 0 || tr_y > 0 || br_x > 0 || br_y > 0 || bl_x > 0 || bl_y > 0; }
};

struct PaintItem {
    enum class Kind : uint8_t {
        FillRect,        /* rect, radii, color */
        Border,          /* the border box: widths, colors, styles per side (top, right, bottom, left), radii */
        BoxShadow,       /* rect (the border box), radii, color, shadow_*: outer ones are drawn outside it, inset ones inside */
        Text,            /* text, rect (the run's box), baseline, color, style; blur and offset for a text shadow */
        TextDecoration,  /* a line across the run: rect is the line, line_style, color */
        BackgroundImage, /* rect = the painting area, radii; the host reads style's background-* for layers */
        PushClip,        /* rect, radii: until PopClip */
        PopClip,
        PushOpacity,     /* opacity: until PopOpacity */
        PopOpacity,
        Outline,         /* like Border, around rect (already expanded by outline-offset) */
        Replaced,        /* rect = the content box of an image or other replaced element, node, style (object-fit...) */
    };
    Kind kind = Kind::FillRect;
    Rect rect;
    CornerRadii radii;
    Rgba color;
    double widths[4] = { 0, 0, 0, 0 };
    Rgba colors[4];
    LineStyle styles[4] = { LineStyle::None, LineStyle::None, LineStyle::None, LineStyle::None };
    /* shadows */
    double shadow_dx = 0, shadow_dy = 0, shadow_blur = 0, shadow_spread = 0;
    bool inset = false;
    /* text */
    std::string text;
    double baseline = 0;
    const ComputedStyle *style = nullptr;
    ElementHandle node = nullptr;
    LineStyle line_style = LineStyle::Solid;
    double opacity = 1;
};

struct DisplayList {
    std::vector<PaintItem> items;
};

DisplayList build_display_list(const LayoutBox &root);

/* a computed color property of a style, with currentcolor resolved against its color */
Rgba style_color(const ComputedStyle &style, PropertyId property);

} // namespace veyra::css
