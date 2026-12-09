/* CSS gradients, from the source text the engine keeps (ValueKind::Gradient) to geometry a host
 * can rasterize: linear, radial and conic, plain and repeating (css-images-3/4).
 *
 * Interpolation is left to the host: stops are sRGB, to be interpolated in premultiplied sRGB
 * (an `in <space>` hint is read and ignored). Color hints (a lone percentage between stops) are
 * dropped. */
#pragma once

#include "color.h"

#include <string>
#include <vector>

namespace veyra::css {

struct GradientStop {
    double t = 0; /* position along the gradient line (0..1 of its length; conic: of the turn) */
    Rgba color;
};

struct ResolvedGradient {
    enum class Kind : uint8_t { Linear, Radial, Conic } kind = Kind::Linear;
    bool repeating = false;
    /* all in the tile's coordinates, origin at its top-left */
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0; /* linear: the gradient line from t=0 to t=1 */
    double cx = 0, cy = 0, rx = 0, ry = 0; /* radial: center and radii (t=1 is at rx, ry); conic: center */
    double from_deg = 0;                    /* conic: the angle t=0 starts at, clockwise from up */
    std::vector<GradientStop> stops;        /* never empty when resolve succeeds; t non-decreasing */
};

struct GradientEnv {
    double font_px = 16, root_font_px = 16;
    Rgba current { 0, 0, 0, 255 };
};

/* false if the text isn't a gradient the engine understands */
bool resolve_gradient(const std::string &source, const GradientEnv &env, double tile_w, double tile_h, ResolvedGradient &out);

} // namespace veyra::css
