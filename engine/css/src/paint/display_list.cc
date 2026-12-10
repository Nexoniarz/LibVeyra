/* See display_list.h */
#include "display_list.h"

#include <algorithm>
#include <cmath>

namespace veyra::css {

namespace {

using V = ValueId;
using P = PropertyId;
using Kind = PaintItem::Kind;

bool is_kw(const Value &v, V id) { return v.kind == ValueKind::Keyword && v.id == id; }

double px_of(const Value &v, double base = 0)
{
    if (v.kind != ValueKind::Numeric) return 0;
    if (v.unit == Unit::Percentage) return base * v.number / 100;
    return v.number;
}

LineStyle line_style_of(const Value &v)
{
    if (v.kind != ValueKind::Keyword) return LineStyle::None;
    switch (v.id) {
    case V::Hidden: return LineStyle::Hidden;
    case V::Solid: return LineStyle::Solid;
    case V::Dashed: return LineStyle::Dashed;
    case V::Dotted: return LineStyle::Dotted;
    case V::Double: return LineStyle::Double;
    case V::Groove: return LineStyle::Groove;
    case V::Ridge: return LineStyle::Ridge;
    case V::Inset: return LineStyle::Inset;
    case V::Outset: return LineStyle::Outset;
    default: return LineStyle::None;
    }
}

bool hidden(const ComputedStyle &s)
{
    const Value &v = s.get(P::Visibility);
    return is_kw(v, V::Hidden) || is_kw(v, V::Collapse);
}

bool clips(const ComputedStyle &s)
{
    for (P p : { P::OverflowX, P::OverflowY }) {
        const Value &o = s.get(p);
        if (o.kind == ValueKind::Keyword && o.id != V::Visible) return true;
    }
    return false;
}

bool is_positioned(const ComputedStyle &s)
{
    const Value &p = s.get(P::Position);
    return p.kind == ValueKind::Keyword && p.id != V::Static;
}

double opacity_of(const ComputedStyle &s)
{
    const Value &o = s.get(P::Opacity);
    if (o.kind != ValueKind::Numeric) return 1;
    double v = o.unit == Unit::Percentage ? o.number / 100 : o.number;
    return std::max(0.0, std::min(1.0, v));
}

bool has_transform(const ComputedStyle &s)
{
    for (P p : { P::Transform, P::Translate, P::Rotate, P::Scale, P::Perspective }) {
        const Value &t = s.get(p);
        if (!(t.kind == ValueKind::Keyword && (t.id == V::None || t.id == V::Invalid))) return true;
    }
    return false;
}

/* z-index of a box that forms a stacking context, or nullopt-like false */
bool forms_context(const ComputedStyle &s, long &z)
{
    z = 0;
    const Value &zi = s.get(P::ZIndex);
    bool has_z = zi.kind == ValueKind::Numeric;
    if (has_z) z = static_cast<long>(zi.number);
    if (is_positioned(s)) return true;
    if (opacity_of(s) < 1 || has_transform(s)) return true;
    const Value &f = s.get(P::Filter);
    if (!(f.kind == ValueKind::Keyword && (f.id == V::None || f.id == V::Invalid))) return true;
    const Value &bm = s.get(P::MixBlendMode);
    if (bm.kind == ValueKind::Keyword && bm.id != V::Normal) return true;
    if (is_kw(s.get(P::Isolation), V::Isolate)) return true;
    if (is_kw(s.get(P::TransformStyle), V::Preserve3d)) return true; /* a 3D rendering context */
    const Value &cp = s.get(P::ClipPath);
    if (!(cp.kind == ValueKind::Keyword && (cp.id == V::None || cp.id == V::Invalid))) return true;
    const Value &bf = s.get(P::BackdropFilter);
    if (!(bf.kind == ValueKind::Keyword && (bf.id == V::None || bf.id == V::Invalid))) return true;
    const Value &mi = s.get(P::MaskImage);
    if (!(mi.kind == ValueKind::Keyword && (mi.id == V::None || mi.id == V::Invalid))) return true;
    return false;
}


bool kw_none(const Value &v) { return v.kind == ValueKind::Keyword && (v.id == V::None || v.id == V::Invalid); }

std::shared_ptr<const std::vector<FilterOp>> filters_of(const Value &v, const Rgba &current)
{
    if (v.kind != ValueKind::List) return nullptr;
    auto out = std::make_shared<std::vector<FilterOp>>();
    for (const Value &f : v.items) {
        FilterOp op;
        if (f.kind == ValueKind::Url) { op.kind = FilterOp::Kind::Url; op.url = f.text; out->push_back(op); continue; }
        if (f.kind != ValueKind::Function || f.items.empty()) continue;
        const std::string &n = f.text;
        const Value &a = f.items[0];
        double amt = a.kind == ValueKind::Numeric ? (a.unit == Unit::Percentage ? a.number / 100 : a.number) : 1;
        if (n == "blur") { op.kind = FilterOp::Kind::Blur; op.amount = a.kind == ValueKind::Numeric ? a.number : 0; }
        else if (n == "brightness") { op.kind = FilterOp::Kind::Brightness; op.amount = amt; }
        else if (n == "contrast") { op.kind = FilterOp::Kind::Contrast; op.amount = amt; }
        else if (n == "grayscale") { op.kind = FilterOp::Kind::Grayscale; op.amount = std::min(1.0, amt); }
        else if (n == "invert") { op.kind = FilterOp::Kind::Invert; op.amount = std::min(1.0, amt); }
        else if (n == "opacity") { op.kind = FilterOp::Kind::Opacity; op.amount = std::min(1.0, amt); }
        else if (n == "saturate") { op.kind = FilterOp::Kind::Saturate; op.amount = amt; }
        else if (n == "sepia") { op.kind = FilterOp::Kind::Sepia; op.amount = std::min(1.0, amt); }
        else if (n == "hue-rotate") {
            op.kind = FilterOp::Kind::HueRotate;
            double d = a.kind == ValueKind::Numeric ? a.number : 0;
            op.amount = a.unit == Unit::Rad ? d * 180 / M_PI : a.unit == Unit::Grad ? d * 0.9 : a.unit == Unit::Turn ? d * 360 : d;
        } else if (n == "drop-shadow") {
            op.kind = FilterOp::Kind::DropShadow;
            op.color = current;
            double nums[3] = { 0, 0, 0 };
            int k = 0;
            for (const Value &part : a.items) {
                if (part.kind == ValueKind::Numeric) { if (k < 3) nums[k++] = part.number; }
                else { Rgba c; if (to_rgba(part, current, c)) op.color = c; }
            }
            op.dx = nums[0]; op.dy = nums[1]; op.blur = std::max(0.0, nums[2]);
        } else continue;
        out->push_back(op);
    }
    return out->empty() ? nullptr : out;
}

std::shared_ptr<const ClipShape> clip_shape_of(const LayoutBox &b) { return shape_of(b, b.style->get(P::ClipPath), false); }

} // namespace

/* clip-path / shape-outside: the shape in absolute coordinates, or null (none, url, path(), unknown).
   A box keyword alone is that box as an inset(0) with the border radii. */
std::shared_ptr<const ClipShape> shape_of(const LayoutBox &b, const Value &cp, bool margin_box_default)
{
    const Value *shape = &cp;
    V box = margin_box_default ? V::MarginBox : V::BorderBox;
    if (cp.kind == ValueKind::List && cp.items.size() == 2) { shape = &cp.items[0]; if (cp.items[1].kind == ValueKind::Keyword) box = cp.items[1].id; }
    if (shape->kind == ValueKind::Keyword && (shape->id == V::MarginBox || shape->id == V::BorderBox || shape->id == V::PaddingBox ||
                                              shape->id == V::ContentBox)) {
        Rect ref = b.border;
        if (shape->id == V::MarginBox) ref = b.margin_box();
        else if (shape->id == V::PaddingBox) ref = { b.border.x + b.border_width.left, b.border.y + b.border_width.top, b.border.w - b.border_width.horizontal(), b.border.h - b.border_width.vertical() };
        else if (shape->id == V::ContentBox) ref = b.content();
        auto out = std::make_shared<ClipShape>();
        out->kind = ClipShape::Kind::Inset;
        out->rect = ref;
        return out;
    }
    if (shape->kind != ValueKind::Function) return nullptr;
    Rect ref = b.border;
    if (box == V::MarginBox) ref = b.margin_box();
    else if (box == V::PaddingBox) ref = { b.border.x + b.border_width.left, b.border.y + b.border_width.top, b.border.w - b.border_width.horizontal(), b.border.h - b.border_width.vertical() };
    else if (box == V::ContentBox) ref = b.content();
    auto out = std::make_shared<ClipShape>();
    const std::string &n = shape->text;
    const auto &it = shape->items;
    auto lenv = [&](const Value &v, double base) { return px_of(v, base); };
    if (n == "inset" && !it.empty()) {
        const auto &sd = it[0].items;
        double t = 0, r = 0, bt = 0, l = 0;
        auto at = [&](size_t i, double base) { return i < sd.size() ? lenv(sd[i], base) : 0.0; };
        if (sd.size() == 1) { t = r = bt = l = at(0, ref.h); r = at(0, ref.w); l = r; }
        else if (sd.size() == 2) { t = bt = at(0, ref.h); r = l = at(1, ref.w); }
        else if (sd.size() == 3) { t = at(0, ref.h); r = l = at(1, ref.w); bt = at(2, ref.h); }
        else if (sd.size() == 4) { t = at(0, ref.h); r = at(1, ref.w); bt = at(2, ref.h); l = at(3, ref.w); }
        out->kind = ClipShape::Kind::Inset;
        out->rect = { ref.x + l, ref.y + t, std::max(0.0, ref.w - l - r), std::max(0.0, ref.h - t - bt) };
        if (it.size() > 1) {
            const auto &rd = it[1].items;
            auto rr = [&](size_t i) { return i < rd.size() ? std::max(0.0, lenv(rd[i], ref.w)) : 0.0; };
            double a = rr(0), bq = rd.size() > 1 ? rr(1) : a, c = rd.size() > 2 ? rr(2) : a, d = rd.size() > 3 ? rr(3) : bq;
            out->radii = { a, a, bq, bq, c, c, d, d };
        }
        return out;
    }
    if ((n == "circle" && it.size() >= 2) || (n == "ellipse" && it.size() >= 3)) {
        double ox, oy, oz;
        resolve_origin(it.back(), ref, ox, oy, oz);
        if (it.back().kind != ValueKind::List) { ox = ref.w / 2; oy = ref.h / 2; }
        double cx = ox, cy = oy;
        double left = cx, right = ref.w - cx, top = cy, bottom = ref.h - cy;
        auto radius = [&](const Value &v, double base, double closest, double farthest) {
            if (v.kind == ValueKind::Keyword) return v.id == V::ClosestSide ? closest : farthest;
            return std::max(0.0, lenv(v, base));
        };
        out->kind = ClipShape::Kind::Ellipse;
        if (n == "circle") {
            double r = radius(it[0], std::sqrt((ref.w * ref.w + ref.h * ref.h) / 2), std::min(std::min(left, right), std::min(top, bottom)),
                              std::max(std::max(left, right), std::max(top, bottom)));
            out->rx = out->ry = r;
        } else {
            out->rx = radius(it[0], ref.w, std::min(left, right), std::max(left, right));
            out->ry = radius(it[1], ref.h, std::min(top, bottom), std::max(top, bottom));
        }
        out->cx = ref.x + cx; out->cy = ref.y + cy;
        out->rect = { out->cx - out->rx, out->cy - out->ry, 2 * out->rx, 2 * out->ry };
        return out;
    }
    if (n == "polygon" && it.size() >= 2) {
        out->kind = ClipShape::Kind::Polygon;
        out->evenodd = it[0].kind == ValueKind::Keyword && it[0].id == V::Evenodd;
        for (size_t i = 1; i < it.size(); i++)
            if (it[i].kind == ValueKind::Pair && it[i].items.size() == 2)
                out->points.push_back({ ref.x + lenv(it[i].items[0], ref.w), ref.y + lenv(it[i].items[1], ref.h) });
        out->rect = ref;
        return out;
    }
    return nullptr;
}

namespace {

CornerRadii radii_of(const LayoutBox &b)
{
    CornerRadii r;
    if (!b.style) return r;
    const Rect &bb = b.border;
    auto corner = [&](P p, double &rx, double &ry) {
        const Value &v = b.style->get(p);
        if (v.kind == ValueKind::Pair && v.items.size() == 2) {
            rx = std::max(0.0, px_of(v.items[0], bb.w));
            ry = std::max(0.0, px_of(v.items[1], bb.h));
        }
    };
    corner(P::BorderTopLeftRadius, r.tl_x, r.tl_y);
    corner(P::BorderTopRightRadius, r.tr_x, r.tr_y);
    corner(P::BorderBottomRightRadius, r.br_x, r.br_y);
    corner(P::BorderBottomLeftRadius, r.bl_x, r.bl_y);
    /* radii that overlap are scaled down together (css-backgrounds-3 5.5) */
    double f = 1;
    auto fit = [&](double a, double c, double len) { if (a + c > len && a + c > 0) f = std::min(f, len / (a + c)); };
    fit(r.tl_x, r.tr_x, bb.w); fit(r.bl_x, r.br_x, bb.w);
    fit(r.tl_y, r.bl_y, bb.h); fit(r.tr_y, r.br_y, bb.h);
    if (f < 1) {
        r.tl_x *= f; r.tl_y *= f; r.tr_x *= f; r.tr_y *= f; r.br_x *= f; r.br_y *= f; r.bl_x *= f; r.bl_y *= f;
    }
    return r;
}

CornerRadii shrink(CornerRadii r, double top, double right, double bottom, double left)
{
    auto d = [](double v, double by) { return std::max(0.0, v - by); };
    r.tl_x = d(r.tl_x, left); r.tl_y = d(r.tl_y, top);
    r.tr_x = d(r.tr_x, right); r.tr_y = d(r.tr_y, top);
    r.br_x = d(r.br_x, right); r.br_y = d(r.br_y, bottom);
    r.bl_x = d(r.bl_x, left); r.bl_y = d(r.bl_y, bottom);
    return r;
}

struct Shadow {
    double dx = 0, dy = 0, blur = 0, spread = 0;
    Rgba color;
    bool inset = false;
};

std::vector<Shadow> shadows_of(const Value &v, const Rgba &current, bool allow_spread)
{
    std::vector<Shadow> out;
    if (v.kind != ValueKind::CommaList) return out;
    for (const Value &item : v.items) {
        if (item.kind != ValueKind::List) continue;
        Shadow s;
        s.color = current;
        double n[4] = { 0, 0, 0, 0 };
        int k = 0;
        for (const Value &part : item.items) {
            if (part.kind == ValueKind::Numeric) { if (k < 4) n[k++] = part.number; }
            else if (is_kw(part, V::Inset)) s.inset = true;
            else { Rgba c; if (to_rgba(part, current, c)) s.color = c; }
        }
        s.dx = n[0]; s.dy = n[1]; s.blur = std::max(0.0, n[2]); s.spread = allow_spread ? n[3] : 0;
        out.push_back(s);
    }
    return out;
}

} // namespace

Rgba style_color(const ComputedStyle &style, PropertyId property)
{
    Rgba current { 0, 0, 0, 255 };
    to_rgba(style.get(P::Color), current, current);
    if (property == P::Color) return current;
    Rgba out = current;
    if (to_rgba(style.get(property), current, out))
        return out;
    return current;
}

namespace {

struct Painter {
    DisplayList &out;
    const ImageSizer *sizer = nullptr;

    /* every item is pushed once, as its last use: take it (PaintItem is large) */
    void push(PaintItem &it) { out.items.push_back(std::move(it)); }
    void push(PaintItem &&it) { out.items.push_back(std::move(it)); }


    static std::vector<const Value *> layer_list(const Value &v)
    {
        std::vector<const Value *> r;
        if (v.kind == ValueKind::CommaList) for (const Value &i : v.items) r.push_back(&i);
        else r.push_back(&v);
        return r;
    }

    static double axis_pos(const Value &v, double box, double tile, bool horizontal)
    {
        auto kw = [&](V id, double &p) {
            if (id == V::Left || id == V::Top) p = 0;
            else if (id == V::Right || id == V::Bottom) p = 1;
            else if (id == V::Center) p = 0.5;
            else return false;
            return true;
        };
        (void)horizontal;
        double p;
        if (v.kind == ValueKind::Keyword && kw(v.id, p)) return (box - tile) * p;
        if (v.kind == ValueKind::Numeric) return v.unit == Unit::Percentage ? (box - tile) * v.number / 100 : v.number;
        if (v.kind == ValueKind::List && v.items.size() == 2 && v.items[0].kind == ValueKind::Keyword && v.items[1].kind == ValueKind::Numeric) {
            V k = v.items[0].id;
            double off = v.items[1].unit == Unit::Percentage ? (box - tile) * v.items[1].number / 100 : v.items[1].number;
            if (k == V::Right || k == V::Bottom) return box - tile - off;
            if (k == V::Center) return (box - tile) / 2 + off;
            return off;
        }
        return 0;
    }

    /* background-image layers, bottom layer first */
    void layers(const LayoutBox &b, const ComputedStyle &s, const Rgba &current, const CornerRadii &border_radii, bool mask = false)
    {
        const Value &img = s.get(mask ? P::MaskImage : P::BackgroundImage);
        std::vector<const Value *> images = layer_list(img);
        if (images.size() == 1 && images[0]->kind == ValueKind::Keyword) return; /* none */
        auto sizes = layer_list(s.get(mask ? P::MaskSize : P::BackgroundSize)),
             xs = layer_list(s.get(mask ? P::WebkitMaskPositionX : P::BackgroundPositionX)),
             ys = layer_list(s.get(mask ? P::WebkitMaskPositionY : P::BackgroundPositionY)),
             reps = layer_list(s.get(mask ? P::MaskRepeat : P::BackgroundRepeat)),
             origins = layer_list(s.get(mask ? P::MaskOrigin : P::BackgroundOrigin)),
             clips = layer_list(s.get(mask ? P::MaskClip : P::BackgroundClip));
        auto cyc = [](const std::vector<const Value *> &v, size_t i) -> const Value & { return *v[i % v.size()]; };
        const Edges &bw = b.border_width, &pd = b.padding;
        for (size_t n = images.size(); n-- > 0;) {
            const Value &iv = *images[n];
            bool is_url = iv.kind == ValueKind::Url;
            bool is_grad = iv.kind == ValueKind::Gradient;
            if (!is_url && !is_grad) continue;
            if (mask) {
                PaintItem ml;
                ml.kind = Kind::MaskLayer;
                auto comps = layer_list(s.get(P::MaskComposite)), modes = layer_list(s.get(P::MaskMode));
                const Value &cv = cyc(comps, n), &mv = cyc(modes, n);
                ml.blend = cv.kind == ValueKind::Keyword ? std::string(value_name(cv.id)) : "add";
                ml.text = mv.kind == ValueKind::Keyword ? std::string(value_name(mv.id)) : "match-source";
                ml.rect = b.border;
                ml.style = &s;
                ml.node = b.node;
                push(std::move(ml));
            }
            /* boxes: positioning area from origin, painting area from clip */
            auto box_for = [&](V kw, CornerRadii &rad) {
                Rect r = b.border;
                rad = border_radii;
                if (kw == V::PaddingBox || kw == V::ContentBox) {
                    r = { r.x + bw.left, r.y + bw.top, r.w - bw.horizontal(), r.h - bw.vertical() };
                    rad = shrink(border_radii, bw.top, bw.right, bw.bottom, bw.left);
                    if (kw == V::ContentBox) {
                        r = { r.x + pd.left, r.y + pd.top, r.w - pd.horizontal(), r.h - pd.vertical() };
                        rad = shrink(rad, pd.top, pd.right, pd.bottom, pd.left);
                    }
                }
                return r;
            };
            const Value &ov = cyc(origins, n), &cv = cyc(clips, n);
            CornerRadii orad, crad;
            Rect origin = box_for(ov.kind == ValueKind::Keyword ? ov.id : V::PaddingBox, orad);
            Rect clip = box_for(cv.kind == ValueKind::Keyword && cv.id != V::Text ? cv.id : V::BorderBox, crad);
            if (origin.w <= 0 || origin.h <= 0 || clip.w <= 0 || clip.h <= 0) continue;

            /* the image's natural size */
            double iw = 0, ih = 0;
            bool have = false;
            if (is_url && sizer && *sizer) have = (*sizer)(iv.text, iw, ih) && iw > 0 && ih > 0;
            /* tile size */
            double tw = origin.w, th = origin.h;
            const Value &sz = cyc(sizes, n);
            auto dim = [&](const Value &d, double box, double &out) {
                if (d.kind != ValueKind::Numeric) return false;
                out = d.unit == Unit::Percentage ? box * d.number / 100 : d.number;
                return true;
            };
            if (sz.kind == ValueKind::Keyword && (sz.id == V::Cover || sz.id == V::Contain)) {
                if (have) {
                    double k = sz.id == V::Cover ? std::max(origin.w / iw, origin.h / ih) : std::min(origin.w / iw, origin.h / ih);
                    tw = iw * k; th = ih * k;
                }
            } else {
                const Value *wv = &sz, *hv = nullptr;
                if (sz.kind == ValueKind::Pair && sz.items.size() == 2) { wv = &sz.items[0]; hv = &sz.items[1]; }
                double w2 = 0, h2 = 0;
                bool hw = dim(*wv, origin.w, w2), hh = hv && dim(*hv, origin.h, h2);
                if (hw && hh) { tw = w2; th = h2; }
                else if (hw) { tw = w2; th = have ? ih * w2 / iw : origin.h; }
                else if (hh) { th = h2; tw = have ? iw * h2 / ih : origin.w; }
                else if (have) { tw = iw; th = ih; }
            }
            if (tw <= 0 || th <= 0) continue;
            /* repeat */
            const Value &rv = cyc(reps, n);
            V rx = V::Repeat, ry = V::Repeat;
            if (rv.kind == ValueKind::Keyword) {
                if (rv.id == V::RepeatX) { rx = V::Repeat; ry = V::NoRepeat; }
                else if (rv.id == V::RepeatY) { rx = V::NoRepeat; ry = V::Repeat; }
                else rx = ry = rv.id;
            } else if (rv.kind == ValueKind::Pair && rv.items.size() == 2) {
                rx = rv.items[0].id; ry = rv.items[1].id;
            }
            PaintItem p;
            p.rect = clip; p.radii = crad; p.style = &s; p.node = b.node;
            double gx = 0, gy = 0;
            auto fit_axis = [&](V mode, double box, double &tile, double &gap, PaintItem::Repeat &rep, bool &forced_zero) {
                rep = mode == V::NoRepeat ? PaintItem::Repeat::Once : PaintItem::Repeat::Tile;
                if (mode == V::Round && tile > 0) { double k = std::max(1.0, std::round(box / tile)); tile = box / k; }
                else if (mode == V::Space && tile > 0) {
                    double k = std::floor(box / tile);
                    if (k >= 2) { gap = (box - k * tile) / (k - 1); forced_zero = true; }
                    else rep = PaintItem::Repeat::Once;
                }
            };
            bool zx = false, zy = false;
            fit_axis(rx, origin.w, tw, gx, p.repeat_x, zx);
            fit_axis(ry, origin.h, th, gy, p.repeat_y, zy);
            double px0 = zx ? 0 : axis_pos(cyc(xs, n), origin.w, tw, true);
            double py0 = zy ? 0 : axis_pos(cyc(ys, n), origin.h, th, false);
            p.tile = { origin.x + px0, origin.y + py0, tw, th };
            p.gap_x = gx; p.gap_y = gy;
            if (is_url) {
                p.kind = Kind::Image;
                p.url = iv.text;
                push(p);
            } else {
                auto g = std::make_shared<ResolvedGradient>();
                GradientEnv env;
                env.font_px = s.font_px(); env.root_font_px = s.root_font_px(); env.current = current;
                if (!resolve_gradient(iv.text, env, tw, th, *g)) continue;
                p.kind = Kind::Gradient;
                p.gradient = std::move(g);
                push(p);
            }
        }
    }

    /* shadows, background and border of one box (the box's own decoration, not its content) */
    void decoration(const LayoutBox &b, std::vector<PaintItem> *outlines)
    {
        if (!b.style || b.anonymous) return;
        const ComputedStyle &s = *b.style;
        if (hidden(s)) return;
        Rgba current = style_color(s, P::Color);
        CornerRadii radii = radii_of(b);

        auto shadows = shadows_of(s.get(P::BoxShadow), current, true);
        for (auto it = shadows.rbegin(); it != shadows.rend(); ++it) {
            if (it->inset) continue;
            PaintItem p;
            p.kind = Kind::BoxShadow; p.rect = b.border; p.radii = radii; p.color = it->color;
            p.shadow_dx = it->dx; p.shadow_dy = it->dy; p.shadow_blur = it->blur; p.shadow_spread = it->spread;
            p.inset = false;
            if (it->color.a) push(p);
        }

        /* background: painting area from background-clip (the last layer's, for the color) */
        Rect area = b.border;
        CornerRadii area_radii = radii;
        const Value &clip = s.get(P::BackgroundClip);
        V clip_kw = V::BorderBox;
        if (clip.kind == ValueKind::CommaList && !clip.items.empty() && clip.items.back().kind == ValueKind::Keyword) clip_kw = clip.items.back().id;
        else if (clip.kind == ValueKind::Keyword) clip_kw = clip.id;
        const Edges &bw = b.border_width, &pd = b.padding;
        if (clip_kw == V::PaddingBox || clip_kw == V::ContentBox) {
            area = { area.x + bw.left, area.y + bw.top, area.w - bw.horizontal(), area.h - bw.vertical() };
            area_radii = shrink(radii, bw.top, bw.right, bw.bottom, bw.left);
            if (clip_kw == V::ContentBox) {
                area = { area.x + pd.left, area.y + pd.top, area.w - pd.horizontal(), area.h - pd.vertical() };
                area_radii = shrink(area_radii, pd.top, pd.right, pd.bottom, pd.left);
            }
        }
        Rgba bg;
        if (to_rgba(s.get(P::BackgroundColor), current, bg) && bg.a && area.w > 0 && area.h > 0) {
            PaintItem p;
            p.kind = Kind::FillRect; p.rect = area; p.radii = area_radii; p.color = bg;
            push(p);
        }
        layers(b, s, current, area_radii);
        for (const Shadow &sh : shadows) {
            if (!sh.inset || !sh.color.a) continue;
            PaintItem p;
            p.kind = Kind::BoxShadow; p.rect = b.border; p.radii = radii; p.color = sh.color;
            p.shadow_dx = sh.dx; p.shadow_dy = sh.dy; p.shadow_blur = sh.blur; p.shadow_spread = sh.spread;
            p.inset = true;
            push(p);
        }

        /* border-image replaces the border when its source is an image */
        bool border_image_drawn = false;
        {
            const Value &src = s.get(P::BorderImageSource);
            if (src.kind == ValueKind::Url || src.kind == ValueKind::Gradient) {
                auto d = std::make_shared<BorderImageData>();
                const Value &sl = s.get(P::BorderImageSlice);
                std::vector<Value> sv;
                if (sl.kind == ValueKind::List) { for (const Value &i : sl.items) { if (i.kind == ValueKind::Keyword) d->fill = true; else sv.push_back(i); } }
                else if (sl.kind == ValueKind::Numeric) sv.push_back(sl);
                if (sv.empty()) sv.push_back(Value::numeric(100, Unit::Percentage));
                auto side = [](const std::vector<Value> &v, int i) -> const Value & {
                    size_t n = v.size();
                    if (n == 1) return v[0];
                    if (n == 2) return v[i % 2 == 0 ? 0 : 1];
                    if (n == 3) return v[i == 3 ? 1 : i];
                    return v[i];
                };
                for (int i = 0; i < 4; i++) {
                    const Value &x = side(sv, i);
                    d->slice_percent[i] = x.unit == Unit::Percentage;
                    d->slice[i] = x.unit == Unit::Percentage ? x.number / 100 : x.number;
                }
                const Value &wv = s.get(P::BorderImageWidth), &ov = s.get(P::BorderImageOutset);
                std::vector<Value> wl, ol;
                if (wv.kind == ValueKind::List) wl = wv.items; else wl.push_back(wv);
                if (ov.kind == ValueKind::List) ol = ov.items; else ol.push_back(ov);
                double bwv[4] = { bw.top, bw.right, bw.bottom, bw.left };
                for (int i = 0; i < 4; i++) {
                    const Value &w = side(wl, i);
                    double basis = (i % 2 == 0) ? b.border.h : b.border.w;
                    if (w.kind == ValueKind::Keyword) d->width[i] = -1;
                    else if (w.unit == Unit::Number || w.unit == Unit::Integer) d->width[i] = w.number * bwv[i];
                    else if (w.unit == Unit::Percentage) d->width[i] = w.number * basis / 100;
                    else d->width[i] = px_of(w);
                    const Value &o = side(ol, i);
                    d->outset[i] = (o.unit == Unit::Number || o.unit == Unit::Integer) ? o.number * bwv[i] : px_of(o);
                }
                const Value &rv = s.get(P::BorderImageRepeat);
                if (rv.kind == ValueKind::Keyword) d->repeat_x = d->repeat_y = std::string(value_name(rv.id));
                else if (rv.kind == ValueKind::Pair && rv.items.size() == 2) {
                    d->repeat_x = std::string(value_name(rv.items[0].id));
                    d->repeat_y = std::string(value_name(rv.items[1].id));
                }
                PaintItem p;
                p.kind = Kind::BorderImage; p.style = &s; p.node = b.node;
                p.rect = { b.border.x - d->outset[3], b.border.y - d->outset[0], b.border.w + d->outset[1] + d->outset[3],
                           b.border.h + d->outset[0] + d->outset[2] };
                for (int i = 0; i < 4; i++) p.widths[i] = bwv[i];
                p.border_image = d;
                bool ok = true;
                if (src.kind == ValueKind::Url) p.url = src.text;
                else {
                    auto g = std::make_shared<ResolvedGradient>();
                    GradientEnv env;
                    env.font_px = s.font_px(); env.root_font_px = s.root_font_px(); env.current = current;
                    ok = resolve_gradient(src.text, env, p.rect.w, p.rect.h, *g);
                    p.gradient = std::move(g);
                }
                if (ok) { push(p); border_image_drawn = true; }
            }
        }

        /* border */
        if (!border_image_drawn) {
            static const P styles[4] = { P::BorderTopStyle, P::BorderRightStyle, P::BorderBottomStyle, P::BorderLeftStyle };
            static const P colors[4] = { P::BorderTopColor, P::BorderRightColor, P::BorderBottomColor, P::BorderLeftColor };
            double w[4] = { bw.top, bw.right, bw.bottom, bw.left };
            PaintItem p;
            p.kind = Kind::Border; p.rect = b.border; p.radii = radii;
            bool any = false;
            for (int i = 0; i < 4; i++) {
                p.widths[i] = w[i];
                const ComputedStyle &ss = b.border_src[i] ? *b.border_src[i] : s;
                int si = b.border_src[i] ? b.border_src_side[i] : i;
                p.styles[i] = line_style_of(ss.get(styles[si]));
                p.colors[i] = current;
                to_rgba(ss.get(colors[si]), b.border_src[i] ? style_color(ss, P::Color) : current, p.colors[i]);
                if (w[i] > 0 && p.styles[i] != LineStyle::None && p.styles[i] != LineStyle::Hidden && p.colors[i].a) any = true;
            }
            if (any) push(p);
        }

        for (const Rect &r : b.column_rules) {
            PaintItem p;
            p.kind = Kind::FillRect; p.rect = r; p.color = style_color(s, P::ColumnRuleColor);
            if (p.color.a) push(p);
        }
        /* outline: drawn above everything else of the context */
        if (outlines) {
            double ow = px_of(s.get(P::OutlineWidth));
            LineStyle ls = line_style_of(s.get(P::OutlineStyle));
            const Value &osv = s.get(P::OutlineStyle);
            bool auto_style = is_kw(osv, V::Auto);
            if (ow > 0 && (ls != LineStyle::None || auto_style)) {
                double off = px_of(s.get(P::OutlineOffset));
                PaintItem p;
                p.kind = Kind::Outline;
                double e = ow + off;
                p.rect = { b.border.x - e, b.border.y - e, b.border.w + 2 * e, b.border.h + 2 * e };
                p.radii = radii;
                Rgba oc = current;
                to_rgba(s.get(P::OutlineColor), current, oc);
                for (int i = 0; i < 4; i++) { p.widths[i] = ow; p.styles[i] = auto_style ? LineStyle::Solid : ls; p.colors[i] = oc; }
                if (oc.a) outlines->push_back(p);
            }
        }
    }

    void text_run(const TextRun &r)
    {
        {
            {
                if (!r.style || hidden(*r.style) || r.text.empty()) return;
                Rgba color = style_color(*r.style, P::Color);
                Rect box { r.x, r.baseline - r.ascent, r.width, r.ascent + r.descent };
                if (r.vertical) box = r.ccw ? Rect { r.x - r.ascent, r.baseline - r.width, r.ascent + r.descent, r.width }
                                            : Rect { r.x - r.descent, r.baseline, r.ascent + r.descent, r.width };
                auto sh = shadows_of(r.style->get(P::TextShadow), color, false);
                for (auto it = sh.rbegin(); it != sh.rend(); ++it) {
                    if (!it->color.a) continue;
                    PaintItem p;
                    p.kind = Kind::Text; p.text = r.text; p.rect = { box.x + it->dx, box.y + it->dy, box.w, box.h };
                    p.baseline = r.baseline + it->dy; p.color = it->color; p.style = r.style; p.node = r.node;
                    p.shadow_dx = it->dx; p.shadow_dy = it->dy; p.shadow_blur = it->blur;
                    p.vertical = r.vertical; p.upright = r.upright; p.combine = r.combine; p.ccw = r.ccw;
                    if (r.vertical) p.baseline = r.x + it->dx;
                    push(p);
                }
                PaintItem p;
                p.kind = Kind::Text; p.text = r.text; p.rect = box; p.baseline = r.vertical ? r.x : r.baseline; p.color = color;
                p.style = r.style; p.node = r.node; p.vertical = r.vertical; p.upright = r.upright; p.combine = r.combine; p.ccw = r.ccw;
                push(p);
                if (r.deco && r.deco_style) {
                    const ComputedStyle &ds = *r.deco_style;
                    Rgba dc = style_color(ds, P::TextDecorationColor);
                    double fs = r.style->font_px();
                    double th = 0;
                    const Value &tv = ds.get(P::TextDecorationThickness);
                    if (tv.kind == ValueKind::Numeric) th = tv.unit == Unit::Percentage ? fs * tv.number / 100 : tv.number;
                    if (th <= 0) th = std::max(1.0, std::round(fs / 16));
                    LineStyle st = line_style_of(ds.get(P::TextDecorationStyle));
                    if (st == LineStyle::None) st = LineStyle::Solid;
                    /* `at` is the line's offset from the baseline toward the ascent side (its top edge's, for
                       horizontal text); a vertical run's ascent points right, so its lines run down the page */
                    auto line = [&](double at) {
                        PaintItem d;
                        d.kind = Kind::TextDecoration;
                        if (r.vertical && r.ccw) d.rect = { r.x - at, r.baseline - r.width, th, r.width };
                        else if (r.vertical) d.rect = { r.x + at - th, r.baseline, th, r.width };
                        else d.rect = { r.x, r.baseline - at, r.width, th };
                        d.color = dc; d.line_style = st;
                        d.style = r.style; d.node = r.node;
                        push(d);
                    };
                    if (r.deco & 1) line(-std::max(1.0, r.descent * 0.35));
                    if (r.deco & 2) line(r.ascent);
                    if (r.deco & 4) line(r.ascent * 0.35 + th / 2);
                }
            }
        }
    }

    /* where a replaced element's content is drawn (object-fit, object-position against its natural size); the
       host clips it to the content box */
    static Rect fitted(const LayoutBox &b)
    {
        Rect c = b.content();
        double nw = b.natural_w, nh = b.natural_h;
        if (!b.style || nw <= 0 || nh <= 0 || c.w <= 0 || c.h <= 0) return c;
        const Value &fit = b.style->get(P::ObjectFit);
        double w = c.w, h = c.h;
        double contain = std::min(c.w / nw, c.h / nh), cover = std::max(c.w / nw, c.h / nh);
        if (is_kw(fit, V::Contain)) { w = nw * contain; h = nh * contain; }
        else if (is_kw(fit, V::Cover)) { w = nw * cover; h = nh * cover; }
        else if (is_kw(fit, V::None)) { w = nw; h = nh; }
        else if (is_kw(fit, V::ScaleDown)) { double k = std::min(1.0, contain); w = nw * k; h = nh * k; }
        const Value &pos = b.style->get(P::ObjectPosition);
        double ox = (c.w - w) / 2, oy = (c.h - h) / 2;
        if (pos.items.size() == 2) {
            double v;
            if (resolve_length(pos.items[0], c.w - w, v)) ox = v;
            if (resolve_length(pos.items[1], c.h - h, v)) oy = v;
        }
        return { c.x + ox, c.y + oy, w, h };
    }

    Rect padding_box(const LayoutBox &b) const
    {
        return { b.border.x + b.border_width.left, b.border.y + b.border_width.top,
                 b.border.w - b.border_width.horizontal(), b.border.h - b.border_width.vertical() };
    }

    void push_clip(const LayoutBox &b)
    {
        PaintItem c;
        c.kind = Kind::PushClip;
        c.rect = padding_box(b);
        c.radii = shrink(radii_of(b), b.border_width.top, b.border_width.right, b.border_width.bottom, b.border_width.left);
        push(c);
    }
    void pop_clip() { PaintItem c; c.kind = Kind::PopClip; push(c); }

    struct Layered { const LayoutBox *box; long z; };

    /* gathers the stacking contexts below `b` (not entering them) */
    void collect(const LayoutBox &b, std::vector<Layered> &layers)
    {
        auto visit = [&](const LayoutBox &c) {
            long z;
            if (c.style && !c.anonymous && forms_context(*c.style, z)) layers.push_back({ &c, z });
            else collect(c, layers);
        };
        for (const auto &c : b.children) visit(*c);
        for (const LineBox &l : b.lines)
            for (LayoutBox *a : l.atoms) visit(*a);
    }

    /* pass A: backgrounds and borders of the in-flow, non-context descendants */
    void blocks(const LayoutBox &b, std::vector<PaintItem> &outlines)
    {
        auto go = [&](const LayoutBox &c) {
            long z;
            if (c.style && !c.anonymous && forms_context(*c.style, z)) return;
            if (c.inline_block) return; /* atomic: painted whole with the inline content */
            decoration(c, &outlines);
            bool cl = c.style && !c.anonymous && clips(*c.style);
            if (cl) push_clip(c);
            blocks(c, outlines);
            if (cl) pop_clip();
        };
        for (const auto &c : b.children) go(*c);
    }

    /* pass B: inline content (text, inline-blocks) of the box and the non-context descendants */
    void inline_content(const LayoutBox &b, std::vector<PaintItem> &outlines)
    {
        for (LayoutBox *f : b.floats) context(*f, outlines, false);
        if (b.has_marker) text_run(b.marker);
        if (b.replaced && b.style && !hidden(*b.style)) {
            PaintItem p;
            p.kind = Kind::Replaced;
            p.rect = b.content();
            p.radii = radii_of(b);
            p.style = b.style; p.node = b.node;
            p.tile = fitted(b);
            push(p);
        }
        for (const LineBox &l : b.lines) {
            /* inline boxes' backgrounds and borders under the line's content; a sliced fragment has no edge
               where the box continues on another line */
            for (const InlineFragment &f : l.inlines) {
                if (!f.style || hidden(*f.style)) continue;
                LayoutBox frag;
                frag.style = f.style;
                frag.node = f.node;
                frag.border = f.rect;
                auto w = [&](P p) { double v = 0; return resolve_length(f.style->get(p), 0, v) ? std::max(0.0, v) : 0.0; };
                frag.border_width = { w(P::BorderTopWidth), f.last ? w(P::BorderRightWidth) : 0, w(P::BorderBottomWidth),
                                      f.first ? w(P::BorderLeftWidth) : 0 };
                frag.padding = { w(P::PaddingTop), f.last ? w(P::PaddingRight) : 0, w(P::PaddingBottom), f.first ? w(P::PaddingLeft) : 0 };
                decoration(frag, &outlines);
            }
            struct Piece { double x; const TextRun *run; LayoutBox *atom; };
            std::vector<Piece> pieces;
            for (const TextRun &r : l.runs) pieces.push_back({ r.x, &r, nullptr });
            for (LayoutBox *a : l.atoms) pieces.push_back({ a->border.x, nullptr, a });
            std::stable_sort(pieces.begin(), pieces.end(), [](const Piece &p, const Piece &q) { return p.x < q.x; });
            for (const Piece &p : pieces) {
                if (p.run) { text_run(*p.run); continue; }
                long z;
                if (p.atom->style && forms_context(*p.atom->style, z)) continue; /* painted with the contexts */
                context(*p.atom, outlines, false);
            }
        }
        for (const auto &c : b.children) {
            long z;
            if (c->style && !c->anonymous && forms_context(*c->style, z)) continue;
            bool cl = c->style && !c->anonymous && clips(*c->style);
            if (cl) push_clip(*c);
            inline_content(*c, outlines);
            if (cl) pop_clip();
        }
    }

    /* ---- preserve-3d: planes in a BSP tree, split where they intersect (painter's algorithm, viewer on +z) ---- */
    struct Frag {
        const LayoutBox *box; long z; std::shared_ptr<const ClipShape> piece;
        /* nested 3D contexts: the boxes between the context root and this one, whose transforms (and
           perspectives) are pushed around it; `flat`: its own 3D children are planes of their own */
        std::vector<const LayoutBox *> chain = {};
        bool flat = false;
    };
    struct V3 { double x, y, z; };
    struct Poly {
        size_t layer;
        std::vector<V3> p3;                           /* in the 3D context's space */
        std::vector<std::pair<double, double>> p2;    /* the same corners in the box's own (untransformed) coordinates */
        bool whole = true;
    };
    static V3 sub(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
    static V3 cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
    static double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

    /* the plane of a polygon: unit normal and offset (n.p = d); a degenerate one faces the viewer */
    static void plane_of(const Poly &p, V3 &n, double &d)
    {
        n = { 0, 0, 1 };
        for (size_t i = 2; i < p.p3.size(); i++) {
            V3 c = cross(sub(p.p3[1], p.p3[0]), sub(p.p3[i], p.p3[0]));
            double len = std::sqrt(dot(c, c));
            if (len > 1e-9) { n = { c.x / len, c.y / len, c.z / len }; break; }
        }
        d = dot(n, p.p3[0]);
    }

    /* splits p by the plane into the part in front (n.p > d) and behind */
    static void split(const Poly &p, V3 n, double d, Poly &front, Poly &back)
    {
        front = back = Poly { p.layer, {}, {}, false };
        size_t k = p.p3.size();
        for (size_t i = 0; i < k; i++) {
            size_t j = (i + 1) % k;
            double si = dot(n, p.p3[i]) - d, sj = dot(n, p.p3[j]) - d;
            if (si >= -1e-6) { front.p3.push_back(p.p3[i]); front.p2.push_back(p.p2[i]); }
            if (si <= 1e-6) { back.p3.push_back(p.p3[i]); back.p2.push_back(p.p2[i]); }
            if ((si > 1e-6 && sj < -1e-6) || (si < -1e-6 && sj > 1e-6)) {
                double t = si / (si - sj);
                V3 q { p.p3[i].x + (p.p3[j].x - p.p3[i].x) * t, p.p3[i].y + (p.p3[j].y - p.p3[i].y) * t,
                       p.p3[i].z + (p.p3[j].z - p.p3[i].z) * t };
                std::pair<double, double> q2 { p.p2[i].first + (p.p2[j].first - p.p2[i].first) * t,
                                               p.p2[i].second + (p.p2[j].second - p.p2[i].second) * t };
                front.p3.push_back(q); front.p2.push_back(q2);
                back.p3.push_back(q); back.p2.push_back(q2);
            }
        }
    }

    /* back to front: the polygons behind the first one's plane (as the viewer sees it), it and those in its
       plane, then those in front; a polygon across the plane is split in two */
    static void bsp_order(std::vector<Poly> polys, std::vector<Poly> &out)
    {
        if (polys.empty()) return;
        V3 n;
        double d;
        plane_of(polys[0], n, d);
        std::vector<Poly> front, back, on { polys[0] };
        for (size_t i = 1; i < polys.size(); i++) {
            const Poly &p = polys[i];
            bool f = false, b = false;
            for (const V3 &v : p.p3) {
                double sd = dot(n, v) - d;
                f = f || sd > 1e-6;
                b = b || sd < -1e-6;
            }
            if (f && b) {
                Poly pf, pb;
                split(p, n, d, pf, pb);
                if (pf.p3.size() >= 3) front.push_back(std::move(pf));
                if (pb.p3.size() >= 3) back.push_back(std::move(pb));
            } else if (f) front.push_back(p);
            else if (b) back.push_back(p);
            else on.push_back(p);
        }
        bool viewer_front = n.z >= 0;
        bsp_order(std::move(viewer_front ? back : front), out);
        for (Poly &p : on) out.push_back(std::move(p));
        bsp_order(std::move(viewer_front ? front : back), out);
    }

    /* the children of a 3D rendering context, back to front, split where their planes intersect */
    /* does a child extend its parent's 3D rendering context (preserve-3d, and nothing that groups its content
       into a flat image: opacity, filters, clips, masks, blending, clipped overflow)? */
    static bool extends_3d(const LayoutBox &b)
    {
        if (!b.style || b.anonymous) return false;
        const ComputedStyle &s = *b.style;
        if (!is_kw(s.get(P::TransformStyle), V::Preserve3d)) return false;
        if (opacity_of(s) < 1 || clips(s)) return false;
        auto none = [&](P p) { const Value &v = s.get(p); return v.kind == ValueKind::Keyword && (v.id == V::None || v.id == V::Invalid); };
        if (!none(P::Filter) || !none(P::ClipPath) || !none(P::MaskImage) || !none(P::BackdropFilter)) return false;
        const Value &bm = s.get(P::MixBlendMode);
        return !(bm.kind == ValueKind::Keyword && bm.id != V::Normal);
    }

    /* the planes of a 3D rendering context: its layers, and through children that extend it, their layers in
       turn, each with its transform into the context's space */
    struct Plane { const LayoutBox *box; long z; Matrix m; std::vector<const LayoutBox *> chain; bool flat; };
    void planes_of(const std::vector<Layered> &layers, const Matrix &parent, const std::vector<const LayoutBox *> &chain,
                   std::vector<Plane> &out, int depth)
    {
        for (const Layered &l : layers) {
            Matrix t;
            const LayoutBox &c = *l.box;
            bool has = c.style && !c.anonymous && transform_matrix(*c.style, c.border, t);
            Matrix m = has ? parent * t : parent;
            bool flat = depth < 32 && extends_3d(c);
            out.push_back({ &c, l.z, m, chain, flat });
            if (!flat) continue;
            std::vector<Layered> sub;
            collect(c, sub);
            Matrix pm, inner = m;
            if (perspective_matrix(*c.style, c.border, pm)) inner = m * pm;
            std::vector<const LayoutBox *> next = chain;
            next.push_back(&c);
            planes_of(sub, inner, next, out, depth + 1);
        }
    }

    std::vector<Frag> order_3d(const std::vector<Layered> &layers)
    {
        std::vector<Frag> out;
        for (size_t i = 0; i < layers.size();) {
            size_t j = i;
            while (j < layers.size() && layers[j].z == layers[i].z) j++;
            std::vector<Plane> planes;
            planes_of(std::vector<Layered>(layers.begin() + long(i), layers.begin() + long(j)), Matrix::identity(), {}, planes, 0);
            std::vector<Poly> polys;
            for (size_t k = 0; k < planes.size(); k++) {
                const Matrix &m = planes[k].m;
                Poly p { k, {}, {}, true };
                const Rect &r = planes[k].box->border;
                for (auto [x, y] : { std::pair { r.x, r.y }, { r.right(), r.y }, { r.right(), r.bottom() }, { r.x, r.bottom() } }) {
                    double w = m.m[3] * x + m.m[7] * y + m.m[15];
                    if (std::fabs(w) < 1e-9) w = 1;
                    p.p3.push_back({ (m.m[0] * x + m.m[4] * y + m.m[12]) / w, (m.m[1] * x + m.m[5] * y + m.m[13]) / w,
                                     (m.m[2] * x + m.m[6] * y + m.m[14]) / w });
                    p.p2.push_back({ x, y });
                }
                polys.push_back(std::move(p));
            }
            std::vector<Poly> ordered;
            bsp_order(std::move(polys), ordered);
            for (Poly &p : ordered) {
                std::shared_ptr<const ClipShape> piece;
                if (!p.whole) {
                    auto cs = std::make_shared<ClipShape>();
                    cs->kind = ClipShape::Kind::Polygon;
                    cs->points = std::move(p.p2);
                    piece = std::move(cs);
                }
                const Plane &pl = planes[p.layer];
                out.push_back({ pl.box, layers[i].z, std::move(piece), pl.chain, pl.flat });
            }
            i = j;
        }
        return out;
    }

    /* a fragment of a 3D context: its ancestors' transforms within the context around it */
    void paint_frag(const Frag &f, std::vector<PaintItem> &inner)
    {
        int pushed = 0;
        for (const LayoutBox *a : f.chain) {
            Matrix tm, pm;
            if (transform_matrix(*a->style, a->border, tm)) { PaintItem o; o.kind = Kind::PushTransform; o.matrix = tm; push(o); pushed++; }
            if (perspective_matrix(*a->style, a->border, pm)) { PaintItem o; o.kind = Kind::PushTransform; o.matrix = pm; push(o); pushed++; }
        }
        context(*f.box, inner, false, f.piece, f.flat);
        while (pushed-- > 0) { PaintItem o; o.kind = Kind::PopTransform; push(o); }
    }

    /* one box as a stacking context root (or an atomic inline); `piece`: only this part of it (a plane split
       in a 3D context), in its own coordinates */
    void context(const LayoutBox &b, std::vector<PaintItem> &, bool, std::shared_ptr<const ClipShape> piece = nullptr,
                 bool skip_layers = false)
    {
        double op = b.style ? opacity_of(*b.style) : 1;
        if (op < 1) { PaintItem o; o.kind = Kind::PushOpacity; o.opacity = op; push(o); }
        Matrix tm, pm;
        bool has_tm = b.style && !b.anonymous && transform_matrix(*b.style, b.border, tm);
        if (has_tm) { PaintItem o; o.kind = Kind::PushTransform; o.matrix = tm; push(o); }
        if (piece) { PaintItem o; o.kind = Kind::PushShapeClip; o.shape = piece; push(o); }
        bool has_blend = false, has_clip_shape = false, has_filter = false, has_mask = false;
        if (b.style && !b.anonymous) {
            const Value &bm = b.style->get(P::MixBlendMode);
            if (bm.kind == ValueKind::Keyword && bm.id != V::Normal) {
                PaintItem o; o.kind = Kind::PushBlend; o.blend = std::string(value_name(bm.id)); push(o);
                has_blend = true;
            }
            if (std::shared_ptr<const ClipShape> cs = kw_none(b.style->get(P::ClipPath)) ? nullptr : clip_shape_of(b)) {
                PaintItem o; o.kind = Kind::PushShapeClip; o.shape = cs; push(o);
                has_clip_shape = true;
            }
            Rgba cur = style_color(*b.style, P::Color);
            {
                std::vector<const Value *> mi = layer_list(b.style->get(P::MaskImage));
                bool any = false;
                for (const Value *v : mi) if (v->kind == ValueKind::Url || v->kind == ValueKind::Gradient) any = true;
                if (any) {
                    PaintItem o; o.kind = Kind::PushMask; o.rect = b.border; o.radii = radii_of(b); o.style = b.style; o.node = b.node;
                    auto modes = layer_list(b.style->get(P::MaskMode));
                    o.blend = modes.empty() || modes[0]->kind != ValueKind::Keyword ? "match-source" : std::string(value_name(modes[0]->id));
                    push(o);
                    layers(b, *b.style, cur, radii_of(b), true);
                    PaintItem m; m.kind = Kind::MaskContent; push(m);
                    has_mask = true;
                }
            }
            if (auto f = filters_of(b.style->get(P::Filter), cur)) {
                PaintItem o; o.kind = Kind::PushFilter; o.filters = f; push(o);
                has_filter = true;
            }
            if (auto f = filters_of(b.style->get(P::BackdropFilter), cur)) {
                PaintItem o; o.kind = Kind::BackdropFilter; o.filters = f; o.rect = b.border; o.radii = radii_of(b); push(o);
            }
        }
        std::vector<PaintItem> outlines;
        decoration(b, &outlines);
        if (!b.image.empty() && !(b.style && hidden(*b.style))) { /* a generated image: drawn once over its box */
            PaintItem im;
            im.kind = Kind::Image;
            im.url = b.image;
            im.rect = b.content();
            im.tile = b.content();
            im.repeat_x = im.repeat_y = PaintItem::Repeat::Once;
            im.style = b.style;
            push(im);
        }
        bool has_pm = b.style && !b.anonymous && perspective_matrix(*b.style, b.border, pm);
        if (has_pm) { PaintItem o; o.kind = Kind::PushTransform; o.matrix = pm; push(o); }

        std::vector<Layered> layers;
        if (!skip_layers) collect(b, layers); /* a plane of an outer 3D context: its layers are planes there */
        std::stable_sort(layers.begin(), layers.end(), [](const Layered &x, const Layered &y) { return x.z < y.z; });
        /* transform-style: preserve-3d: among equal z-index, the children of the 3D context paint back to front
           in a BSP tree of their planes, split where they intersect */
        std::vector<Frag> frags;
        if (b.style && !b.anonymous && is_kw(b.style->get(P::TransformStyle), V::Preserve3d)) frags = order_3d(layers);
        else for (const Layered &l : layers) frags.push_back({ l.box, l.z, nullptr });
        std::vector<PaintItem> inner;
        for (const Frag &l : frags)
            if (l.z < 0) paint_frag(l, inner);

        bool cl = b.style && !b.anonymous && clips(*b.style);
        if (cl) push_clip(b);
        blocks(b, outlines);
        inline_content(b, outlines);
        for (const Frag &l : frags)
            if (l.z == 0) paint_frag(l, inner);
        for (const Frag &l : frags)
            if (l.z > 0) paint_frag(l, inner);
        if (cl) pop_clip();
        if (has_pm) { PaintItem o; o.kind = Kind::PopTransform; push(o); }
        for (PaintItem &o : outlines) push(std::move(o));
        if (has_filter) { PaintItem o; o.kind = Kind::PopFilter; push(o); }
        if (has_mask) { PaintItem o; o.kind = Kind::PopMask; push(o); }
        if (has_clip_shape) { PaintItem o; o.kind = Kind::PopClip; push(o); }
        if (has_blend) { PaintItem o; o.kind = Kind::PopBlend; push(o); }
        if (piece) { PaintItem o; o.kind = Kind::PopClip; push(o); }
        if (has_tm) { PaintItem o; o.kind = Kind::PopTransform; push(o); }
        if (op < 1) { PaintItem o; o.kind = Kind::PopOpacity; push(o); }
    }
};

} // namespace

DisplayList build_display_list(const LayoutBox &root, const ImageSizer &sizer)
{
    DisplayList list;
    /* items are large: room for about two per box and per text run, so the list rarely grows */
    size_t estimate = 0;
    std::vector<const LayoutBox *> stack { &root };
    while (!stack.empty()) {
        const LayoutBox *b = stack.back();
        stack.pop_back();
        estimate += 2;
        for (const LineBox &l : b->lines) estimate += l.runs.size() + 1;
        for (const auto &c : b->children) stack.push_back(c.get());
        for (const auto &a : b->atoms) stack.push_back(a.get());
    }
    list.items.reserve(estimate);
    Painter p { list, &sizer };
    std::vector<PaintItem> unused;
    p.context(root, unused, true);
    return list;
}

} // namespace veyra::css
