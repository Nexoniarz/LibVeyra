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
    const Value &t = s.get(P::Transform);
    return !(t.kind == ValueKind::Keyword && (t.id == V::None || t.id == V::Invalid));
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
    const Value &d = s.get(P::Display);
    (void)d;
    return false;
}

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
    Rgba out = current;
    if (to_rgba(style.get(property), current, out))
        return out;
    return current;
}

namespace {

struct Painter {
    DisplayList &out;

    void push(PaintItem it) { out.items.push_back(std::move(it)); }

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
        const Value &img = s.get(P::BackgroundImage);
        bool has_img = !(img.kind == ValueKind::Keyword && (img.id == V::None || img.id == V::Invalid)) &&
                       !(img.kind == ValueKind::CommaList && img.items.size() == 1 && is_kw(img.items[0], V::None));
        if (has_img && b.border.w > 0 && b.border.h > 0) {
            PaintItem p;
            p.kind = Kind::BackgroundImage; p.rect = area; p.radii = area_radii; p.style = &s; p.node = b.node;
            push(p);
        }
        for (const Shadow &sh : shadows) {
            if (!sh.inset || !sh.color.a) continue;
            PaintItem p;
            p.kind = Kind::BoxShadow; p.rect = b.border; p.radii = radii; p.color = sh.color;
            p.shadow_dx = sh.dx; p.shadow_dy = sh.dy; p.shadow_blur = sh.blur; p.shadow_spread = sh.spread;
            p.inset = true;
            push(p);
        }

        /* border */
        {
            static const P styles[4] = { P::BorderTopStyle, P::BorderRightStyle, P::BorderBottomStyle, P::BorderLeftStyle };
            static const P colors[4] = { P::BorderTopColor, P::BorderRightColor, P::BorderBottomColor, P::BorderLeftColor };
            double w[4] = { bw.top, bw.right, bw.bottom, bw.left };
            PaintItem p;
            p.kind = Kind::Border; p.rect = b.border; p.radii = radii;
            bool any = false;
            for (int i = 0; i < 4; i++) {
                p.widths[i] = w[i];
                p.styles[i] = line_style_of(s.get(styles[i]));
                p.colors[i] = current;
                to_rgba(s.get(colors[i]), current, p.colors[i]);
                if (w[i] > 0 && p.styles[i] != LineStyle::None && p.styles[i] != LineStyle::Hidden && p.colors[i].a) any = true;
            }
            if (any) push(p);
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
                auto sh = shadows_of(r.style->get(P::TextShadow), color, false);
                for (auto it = sh.rbegin(); it != sh.rend(); ++it) {
                    if (!it->color.a) continue;
                    PaintItem p;
                    p.kind = Kind::Text; p.text = r.text; p.rect = { box.x + it->dx, box.y + it->dy, box.w, box.h };
                    p.baseline = r.baseline + it->dy; p.color = it->color; p.style = r.style; p.node = r.node;
                    p.shadow_dx = it->dx; p.shadow_dy = it->dy; p.shadow_blur = it->blur;
                    push(p);
                }
                PaintItem p;
                p.kind = Kind::Text; p.text = r.text; p.rect = box; p.baseline = r.baseline; p.color = color;
                p.style = r.style; p.node = r.node;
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
                    auto line = [&](double y) {
                        PaintItem d;
                        d.kind = Kind::TextDecoration; d.rect = { r.x, y, r.width, th }; d.color = dc; d.line_style = st;
                        d.style = r.style; d.node = r.node;
                        push(d);
                    };
                    if (r.deco & 1) line(r.baseline + std::max(1.0, r.descent * 0.35));
                    if (r.deco & 2) line(r.baseline - r.ascent);
                    if (r.deco & 4) line(r.baseline - r.ascent * 0.35 - th / 2);
                }
            }
        }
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
            push(p);
        }
        for (const LineBox &l : b.lines) {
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

    /* one box as a stacking context root (or an atomic inline) */
    void context(const LayoutBox &b, std::vector<PaintItem> &, bool)
    {
        double op = b.style ? opacity_of(*b.style) : 1;
        if (op < 1) { PaintItem o; o.kind = Kind::PushOpacity; o.opacity = op; push(o); }
        std::vector<PaintItem> outlines;
        decoration(b, &outlines);

        std::vector<Layered> layers;
        collect(b, layers);
        std::stable_sort(layers.begin(), layers.end(), [](const Layered &x, const Layered &y) { return x.z < y.z; });
        std::vector<PaintItem> inner;
        for (const Layered &l : layers)
            if (l.z < 0) context(*l.box, inner, false);

        bool cl = b.style && !b.anonymous && clips(*b.style);
        if (cl) push_clip(b);
        blocks(b, outlines);
        inline_content(b, outlines);
        for (const Layered &l : layers)
            if (l.z == 0) context(*l.box, inner, false);
        for (const Layered &l : layers)
            if (l.z > 0) context(*l.box, inner, false);
        if (cl) pop_clip();
        for (PaintItem &o : outlines) push(std::move(o));
        if (op < 1) { PaintItem o; o.kind = Kind::PopOpacity; push(o); }
    }
};

} // namespace

DisplayList build_display_list(const LayoutBox &root)
{
    DisplayList list;
    Painter p { list };
    std::vector<PaintItem> unused;
    p.context(root, unused, true);
    return list;
}

} // namespace veyra::css
