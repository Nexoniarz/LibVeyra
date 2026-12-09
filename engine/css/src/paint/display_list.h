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
#include "gradient.h"
#include "transform.h"

#include <functional>
#include <memory>

#include <string>
#include <vector>

namespace veyra::css {

enum class LineStyle : uint8_t { None, Hidden, Solid, Dashed, Dotted, Double, Groove, Ridge, Inset, Outset };

struct CornerRadii {
    /* horizontal and vertical radius of each corner, in px */
    double tl_x = 0, tl_y = 0, tr_x = 0, tr_y = 0, br_x = 0, br_y = 0, bl_x = 0, bl_y = 0;
    bool any() const { return tl_x > 0 || tl_y > 0 || tr_x > 0 || tr_y > 0 || br_x > 0 || br_y > 0 || bl_x > 0 || bl_y > 0; }
};

struct FilterOp {
    enum class Kind : uint8_t { Blur, Brightness, Contrast, Grayscale, HueRotate, Invert, Opacity, Saturate, Sepia, DropShadow, Url } kind = Kind::Blur;
    double amount = 0;           /* blur: px (the std deviation); hue-rotate: degrees; the rest: 1 = unchanged / 100% */
    double dx = 0, dy = 0, blur = 0; /* drop-shadow */
    Rgba color;                  /* drop-shadow */
    std::string url;
};

struct ClipShape {
    enum class Kind : uint8_t { Inset, Ellipse, Polygon } kind = Kind::Inset;
    Rect rect;                   /* inset: the rectangle (with radii); ellipse: its bounding box */
    CornerRadii radii;
    double cx = 0, cy = 0, rx = 0, ry = 0;
    std::vector<std::pair<double, double>> points;
    bool evenodd = false;
};

struct PaintItem {
    enum class Kind : uint8_t {
        FillRect,        /* rect, radii, color */
        Border,          /* the border box: widths, colors, styles per side (top, right, bottom, left), radii */
        BoxShadow,       /* rect (the border box), radii, color, shadow_*: outer ones are drawn outside it, inset ones inside */
        Text,            /* text, rect (the run's box), baseline, color, style; blur and offset for a text shadow */
        TextDecoration,  /* a line across the run: rect is the line, line_style, color */
        Image,           /* a background image layer: url, tile (one tile, absolute), repeat, spacing; clipped to rect and radii */
        Gradient,        /* a background gradient layer: same geometry, `gradient` in tile coordinates */
        PushClip,        /* rect, radii: until PopClip */
        PopClip,
        PushTransform,   /* matrix (4x4, column-major, in the coordinates of the items already drawn): until PopTransform; nests by multiplication */
        PopTransform,
        PushFilter,      /* filters (applied in order to everything until PopFilter) */
        PopFilter,
        BackdropFilter,  /* filters applied to what is behind rect (a border box with radii) */
        PushBlend,       /* mix-blend-mode in `blend` (a CSS name like "multiply"): until PopBlend */
        PopBlend,
        PushShapeClip,   /* clip-path as `shape` (absolute coordinates): until PopClip */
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
    Matrix matrix;
    std::shared_ptr<const std::vector<FilterOp>> filters;
    std::shared_ptr<const ClipShape> shape;
    std::string blend;
    /* background layers */
    enum class Repeat : uint8_t { Once, Tile };
    std::string url;
    Rect tile;
    Repeat repeat_x = Repeat::Tile, repeat_y = Repeat::Tile;
    double gap_x = 0, gap_y = 0; /* extra space between tiles (background-repeat: space) */
    std::shared_ptr<const ResolvedGradient> gradient;
};

struct DisplayList {
    std::vector<PaintItem> items;
};

/* the natural size of a background image, so `auto`, cover and contain can be computed; return
   false if unknown (the tile then takes the size of the positioning area) */
using ImageSizer = std::function<bool(const std::string &url, double &width, double &height)>;

DisplayList build_display_list(const LayoutBox &root, const ImageSizer &sizer = nullptr);

/* a computed color property of a style, with currentcolor resolved against its color */
Rgba style_color(const ComputedStyle &style, PropertyId property);

} // namespace veyra::css
