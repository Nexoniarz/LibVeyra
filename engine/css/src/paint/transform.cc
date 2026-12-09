/* See transform.h */
#include "transform.h"

#include <algorithm>
#include <cmath>

namespace veyra::css {

namespace {

using V = ValueId;
using P = PropertyId;

Matrix rotation(double x, double y, double z, double deg)
{
    double len = std::sqrt(x * x + y * y + z * z);
    Matrix r;
    if (len == 0) return r;
    x /= len; y /= len; z /= len;
    double a = deg * M_PI / 180, c = std::cos(a), s = std::sin(a), t = 1 - c;
    /* css-transforms-2 rotate3d, column-major */
    r.m[0] = t * x * x + c;      r.m[1] = t * x * y + z * s;  r.m[2] = t * x * z - y * s;  r.m[3] = 0;
    r.m[4] = t * x * y - z * s;  r.m[5] = t * y * y + c;      r.m[6] = t * y * z + x * s;  r.m[7] = 0;
    r.m[8] = t * x * z + y * s;  r.m[9] = t * y * z - x * s;  r.m[10] = t * z * z + c;     r.m[11] = 0;
    return r;
}

Matrix scaling(double x, double y, double z)
{
    Matrix r;
    r.m[0] = x; r.m[5] = y; r.m[10] = z;
    return r;
}

double angle_deg(const Value &v)
{
    if (v.kind != ValueKind::Numeric) return 0;
    switch (v.unit) {
    case Unit::Rad: return v.number * 180 / M_PI;
    case Unit::Grad: return v.number * 0.9;
    case Unit::Turn: return v.number * 360;
    default: return v.number;
    }
}

/* a length or percentage of `base` */
double len(const Value &v, double base)
{
    if (v.kind == ValueKind::Numeric) return v.unit == Unit::Percentage ? base * v.number / 100 : v.number;
    if (v.kind == ValueKind::Math || v.kind == ValueKind::MathOp) {
        double out;
        if (resolve_length(v, base, out)) return out;
    }
    return 0;
}

double num(const Value &v, double fallback)
{
    if (v.kind != ValueKind::Numeric) return fallback;
    return v.unit == Unit::Percentage ? v.number / 100 : v.number;
}

/* origin from a transform-origin / perspective-origin value, in px from the box's top-left */
void origin_of(const Value &v, const Rect &b, double &ox, double &oy, double &oz)
{
    ox = b.w / 2; oy = b.h / 2; oz = 0;
    if (v.kind != ValueKind::List) return;
    auto axis = [&](const Value &a, double size, bool horizontal, double &out) {
        if (a.kind == ValueKind::Keyword) {
            if (a.id == V::Left || a.id == V::Top) out = 0;
            else if (a.id == V::Right || a.id == V::Bottom) out = size;
            else if (a.id == V::Center) out = size / 2;
        } else {
            out = len(a, size);
        }
        (void)horizontal;
    };
    if (v.items.size() >= 2) {
        const Value *a = &v.items[0], *c = &v.items[1];
        /* "top left" order: a vertical keyword first swaps */
        bool a_vert = a->kind == ValueKind::Keyword && (a->id == V::Top || a->id == V::Bottom);
        bool c_horiz = c->kind == ValueKind::Keyword && (c->id == V::Left || c->id == V::Right);
        if (a_vert || c_horiz) std::swap(a, c);
        axis(*a, b.w, true, ox);
        axis(*c, b.h, false, oy);
    }
    if (v.items.size() >= 3) oz = len(v.items[2], 0);
}

Matrix function_matrix(const Value &f, const Rect &b)
{
    Matrix r;
    const auto &a = f.items;
    auto at = [&](size_t i) -> const Value & { static const Value zero; return i < a.size() ? a[i] : zero; };
    switch (f.id) {
    case V::Matrix:
        if (a.size() == 6) {
            r.m[0] = num(a[0], 1); r.m[1] = num(a[1], 0);
            r.m[4] = num(a[2], 0); r.m[5] = num(a[3], 1);
            r.m[12] = num(a[4], 0); r.m[13] = num(a[5], 0);
        }
        break;
    case V::Matrix3d:
        if (a.size() == 16) for (int i = 0; i < 16; i++) r.m[i] = num(a[i], r.m[i]);
        break;
    case V::Translate: r = Matrix::translation(len(at(0), b.w), a.size() > 1 ? len(a[1], b.h) : 0); break;
    case V::TranslateX: r = Matrix::translation(len(at(0), b.w), 0); break;
    case V::TranslateY: r = Matrix::translation(0, len(at(0), b.h)); break;
    case V::TranslateZ: r = Matrix::translation(0, 0, len(at(0), 0)); break;
    case V::Translate3d: r = Matrix::translation(len(at(0), b.w), len(at(1), b.h), len(at(2), 0)); break;
    case V::Scale: { double x = num(at(0), 1); r = scaling(x, a.size() > 1 ? num(a[1], 1) : x, 1); break; }
    case V::ScaleX: r = scaling(num(at(0), 1), 1, 1); break;
    case V::ScaleY: r = scaling(1, num(at(0), 1), 1); break;
    case V::ScaleZ: r = scaling(1, 1, num(at(0), 1)); break;
    case V::Scale3d: r = scaling(num(at(0), 1), num(at(1), 1), num(at(2), 1)); break;
    case V::Rotate: case V::RotateZ: r = rotation(0, 0, 1, angle_deg(at(0))); break;
    case V::RotateX: r = rotation(1, 0, 0, angle_deg(at(0))); break;
    case V::RotateY: r = rotation(0, 1, 0, angle_deg(at(0))); break;
    case V::Rotate3d: r = rotation(num(at(0), 0), num(at(1), 0), num(at(2), 0), angle_deg(at(3))); break;
    case V::Skew:
        r.m[4] = std::tan(angle_deg(at(0)) * M_PI / 180);
        if (a.size() > 1) r.m[1] = std::tan(angle_deg(a[1]) * M_PI / 180);
        break;
    case V::SkewX: r.m[4] = std::tan(angle_deg(at(0)) * M_PI / 180); break;
    case V::SkewY: r.m[1] = std::tan(angle_deg(at(0)) * M_PI / 180); break;
    case V::Perspective: {
        double d = len(at(0), 0);
        if (d > 0) r.m[11] = -1 / d;
        break;
    }
    default: break;
    }
    return r;
}

} // namespace

Matrix Matrix::translation(double x, double y, double z)
{
    Matrix r;
    r.m[12] = x; r.m[13] = y; r.m[14] = z;
    return r;
}

Matrix operator*(const Matrix &a, const Matrix &b)
{
    Matrix r;
    for (int c = 0; c < 4; c++)
        for (int row = 0; row < 4; row++) {
            double s = 0;
            for (int k = 0; k < 4; k++) s += a.m[k * 4 + row] * b.m[c * 4 + k];
            r.m[c * 4 + row] = s;
        }
    return r;
}

bool Matrix::is_identity() const
{
    static const double id[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    for (int i = 0; i < 16; i++) if (std::fabs(m[i] - id[i]) > 1e-12) return false;
    return true;
}

bool Matrix::is_2d() const
{
    return m[2] == 0 && m[3] == 0 && m[6] == 0 && m[7] == 0 && m[8] == 0 && m[9] == 0 && m[10] == 1 && m[11] == 0 &&
           m[14] == 0 && m[15] == 1;
}

bool Matrix::map(double x, double y, double &ox, double &oy) const
{
    double w = m[3] * x + m[7] * y + m[15];
    if (w <= 0) return false;
    ox = (m[0] * x + m[4] * y + m[12]) / w;
    oy = (m[1] * x + m[5] * y + m[13]) / w;
    return true;
}

bool transform_matrix(const ComputedStyle &s, const Rect &b, Matrix &out)
{
    const Value &tr = s.get(P::Transform), &tl = s.get(P::Translate), &ro = s.get(P::Rotate), &sc = s.get(P::Scale);
    auto none = [](const Value &v) { return v.kind == ValueKind::Keyword || v.kind == ValueKind::Wide || v.kind == ValueKind::Unparsed; };
    if (none(tr) && none(tl) && none(ro) && none(sc)) return false;

    Matrix m;
    /* translate, rotate, scale, then transform (css-transforms-2 "transformation matrix computation") */
    if (tl.kind == ValueKind::List && !tl.items.empty())
        m = m * Matrix::translation(len(tl.items[0], b.w), tl.items.size() > 1 ? len(tl.items[1], b.h) : 0,
                                    tl.items.size() > 2 ? len(tl.items[2], 0) : 0);
    if (ro.kind == ValueKind::List && !ro.items.empty()) {
        const auto &a = ro.items;
        double x = 0, y = 0, z = 1;
        if (a.size() == 2 && a[0].kind == ValueKind::Keyword) { x = a[0].id == V::X; y = a[0].id == V::Y; z = a[0].id == V::Z; }
        else if (a.size() == 4) { x = num(a[0], 0); y = num(a[1], 0); z = num(a[2], 0); }
        m = m * rotation(x, y, z, angle_deg(a.back()));
    }
    if (sc.kind == ValueKind::List && !sc.items.empty()) {
        double x = num(sc.items[0], 1);
        m = m * scaling(x, sc.items.size() > 1 ? num(sc.items[1], 1) : x, sc.items.size() > 2 ? num(sc.items[2], 1) : 1);
    }
    if (tr.kind == ValueKind::List)
        for (const Value &f : tr.items)
            if (f.kind == ValueKind::Function) m = m * function_matrix(f, b);
    if (m.is_identity()) return false;

    double ox, oy, oz;
    origin_of(s.get(P::TransformOrigin), b, ox, oy, oz);
    out = Matrix::translation(b.x + ox, b.y + oy, oz) * m * Matrix::translation(-(b.x + ox), -(b.y + oy), -oz);
    return true;
}

bool perspective_matrix(const ComputedStyle &s, const Rect &b, Matrix &out)
{
    const Value &p = s.get(P::Perspective);
    if (p.kind != ValueKind::Numeric || p.number <= 0) return false;
    Matrix persp;
    persp.m[11] = -1 / p.number;
    double ox, oy, oz;
    origin_of(s.get(P::PerspectiveOrigin), b, ox, oy, oz);
    out = Matrix::translation(b.x + ox, b.y + oy) * persp * Matrix::translation(-(b.x + ox), -(b.y + oy));
    return true;
}

void resolve_origin(const Value &v, const Rect &box, double &x, double &y, double &z) { origin_of(v, box, x, y, z); }

Rect transformed_bounds(const Matrix &m, const Rect &r)
{
    double xs[4] = { r.x, r.right(), r.x, r.right() }, ys[4] = { r.y, r.y, r.bottom(), r.bottom() };
    double minx = 1e300, miny = 1e300, maxx = -1e300, maxy = -1e300;
    bool any = false;
    for (int i = 0; i < 4; i++) {
        double x, y;
        if (!m.map(xs[i], ys[i], x, y)) continue;
        any = true;
        minx = std::min(minx, x); maxx = std::max(maxx, x); miny = std::min(miny, y); maxy = std::max(maxy, y);
    }
    if (!any) return r;
    return { minx, miny, maxx - minx, maxy - miny };
}

} // namespace veyra::css
