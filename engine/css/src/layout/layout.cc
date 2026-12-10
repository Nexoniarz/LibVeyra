/* See layout.h */
#include "layout.h"
#include "../paint/display_list.h"
#include <deque>
#include "bidi.h"
#include "linebreak.h"
#include "dictionary.h"

#include "../values/strings.h"
#include "../media/media_query.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace veyra::css {

using V = ValueId;
using P = PropertyId;

FontMetrics LayoutHost::metrics(const ComputedStyle &style) const
{
    double f = style.font_px();
    return { f * 0.9, f * 0.3 }; /* normal line-height 1.2em, as most fonts give */
}

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

/* ---- values ---- */

bool eval_math(const Value &v, double base, double &out)
{
    switch (v.kind) {
    case ValueKind::Numeric:
        if (v.unit == Unit::Px || v.unit == Unit::Number || v.unit == Unit::UserUnits) { out = v.number; return true; }
        if (v.unit == Unit::Percentage) {
            if (std::isnan(base)) return false;
            out = base * v.number / 100;
            return true;
        }
        return false;
    case ValueKind::MathOp: {
        char op = static_cast<char>(v.number);
        double r = 0;
        for (size_t i = 0; i < v.items.size(); i++) {
            double x;
            if (!eval_math(v.items[i], base, x)) return false;
            if (i == 0) r = x;
            else if (op == '+') r += x;
            else if (op == '-') r -= x;
            else if (op == '*') r *= x;
            else if (op == '/') r = x == 0 ? kInf : r / x;
        }
        out = r;
        return true;
    }
    case ValueKind::Math: {
        std::vector<double> a;
        for (const Value &i : v.items) {
            double x;
            if (!eval_math(i, base, x)) return false;
            a.push_back(x);
        }
        if (a.empty()) return false;
        switch (v.id) {
        case V::Calc: out = a[0]; return true;
        case V::Min: out = *std::min_element(a.begin(), a.end()); return true;
        case V::Max: out = *std::max_element(a.begin(), a.end()); return true;
        case V::Clamp:
            if (a.size() != 3) return false;
            out = std::max(a[0], std::min(a[1], a[2]));
            return true;
        default: return false;
        }
    }
    default: return false;
    }
}

bool is_kw(const Value &v, V id) { return v.kind == ValueKind::Keyword && v.id == id; }

/* UAX #50 Vertical_Orientation, approximately: is the character set upright in vertical text (U, Tu) rather
   than turned sideways (R, Tr)? CJK ideographs, kana, Hangul, fullwidth forms and CJK punctuation are upright;
   brackets and the prolonged sound mark turn. */
bool vertical_upright(uint32_t c)
{
    if ((c >= 0x3008 && c <= 0x3011) || (c >= 0x3014 && c <= 0x301B) || c == 0x30FC || c == 0xFF08 || c == 0xFF09 ||
        c == 0xFF3B || c == 0xFF3D || c == 0xFF5B || c == 0xFF5D || c == 0xFF5F || c == 0xFF60 || c == 0xFF62 || c == 0xFF63 ||
        c == 0x2013 || c == 0x2014 || c == 0x2026)
        return false;
    return (c >= 0x1100 && c <= 0x11FF) || (c >= 0x2E80 && c <= 0xA4CF) || (c >= 0xA960 && c <= 0xA97F) ||
           (c >= 0xAC00 && c <= 0xD7FF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFE10 && c <= 0xFE1F) ||
           (c >= 0xFE30 && c <= 0xFE4F) || (c >= 0xFF00 && c <= 0xFFEF) || (c >= 0x1F000 && c <= 0x1FAFF) ||
           (c >= 0x20000 && c <= 0x3FFFF) || c == 0x00A7 || c == 0x00A9 || c == 0x00AE || c == 0x00B1 || c == 0x00BC ||
           c == 0x00BD || c == 0x00BE || c == 0x00D7 || c == 0x00F7;
}

/* does an inline box paint anything of its own: a background, a border, a shadow or an outline? */
bool visible_inline(const ComputedStyle &s)
{
    const Value &bg = s.get(P::BackgroundColor), &bi = s.get(P::BackgroundImage);
    Rgba c;
    bool color = bg.kind == ValueKind::Keyword ? bg.id == V::Currentcolor : (to_rgba(bg, Rgba { 0, 0, 0, 255 }, c) && c.a > 0);
    bool image = !(bi.kind == ValueKind::Keyword && bi.id == V::None) &&
                 !(bi.kind == ValueKind::CommaList && bi.items.size() == 1 && bi.items[0].kind == ValueKind::Keyword && bi.items[0].id == V::None);
    auto line = [&](P st) { const Value &v = s.get(st); return !(v.kind == ValueKind::Keyword && (v.id == V::None || v.id == V::Hidden)); };
    bool border = line(P::BorderTopStyle) || line(P::BorderRightStyle) || line(P::BorderBottomStyle) || line(P::BorderLeftStyle);
    const Value &sh = s.get(P::BoxShadow);
    bool shadow = !(sh.kind == ValueKind::Keyword && sh.id == V::None);
    return color || image || border || shadow || line(P::OutlineStyle);
}

double line_height_px(const ComputedStyle &s, const FontMetrics &m)
{
    const Value &v = s.get(P::LineHeight);
    double f = s.font_px();
    if (v.kind == ValueKind::Numeric) {
        if (v.unit == Unit::Number) return v.number * f;
        if (v.unit == Unit::Px) return v.number;
        if (v.unit == Unit::Percentage) return v.number * f / 100;
    }
    return m.ascent + m.descent;
}

enum class Disp { None, Contents, Block, Inline, InlineBlock };

Disp display_of(const ComputedStyle &s)
{
    const Value &d = s.get(P::Display);
    if (d.kind != ValueKind::Keyword) return Disp::Block;
    switch (d.id) {
    case V::None: return Disp::None;
    case V::Contents: return Disp::Contents;
    case V::Inline: case V::Ruby: return Disp::Inline;
    case V::InlineBlock: case V::InlineFlex: case V::InlineGrid: case V::InlineTable: case V::InlineGridLanes: return Disp::InlineBlock;
    default: return Disp::Block;
    }
}

bool out_of_flow(const ComputedStyle &s)
{
    const Value &p = s.get(P::Position);
    return is_kw(p, V::Absolute) || is_kw(p, V::Fixed);
}

uint8_t decoration_mask(const ComputedStyle &s)
{
    const Value &v = s.get(P::TextDecorationLine);
    auto bit = [](const Value &k) -> uint8_t {
        if (k.kind != ValueKind::Keyword) return 0;
        return k.id == V::Underline ? 1 : k.id == V::Overline ? 2 : k.id == V::LineThrough ? 4 : 0;
    };
    if (v.kind == ValueKind::List) {
        uint8_t m = 0;
        for (const Value &i : v.items) m |= bit(i);
        return m;
    }
    return bit(v);
}

/* 1 = left float, 2 = right float, 0 = not floated (absolute boxes are never floats) */
int float_side(const ComputedStyle &s)
{
    const Value &f = s.get(P::Float);
    if (f.kind != ValueKind::Keyword || out_of_flow(s)) return 0;
    bool rtl = is_kw(s.get(P::Direction), V::Rtl);
    switch (f.id) {
    case V::Left: return 1;
    case V::Right: return 2;
    case V::InlineStart: return rtl ? 2 : 1;
    case V::InlineEnd: return rtl ? 1 : 2;
    default: return 0;
    }
}

bool is_fixed(const ComputedStyle &s) { return is_kw(s.get(P::Position), V::Fixed); }

/* does the element contain absolutely positioned descendants? */
bool creates_cb(const ComputedStyle &s)
{
    const Value &p = s.get(P::Position);
    if (p.kind == ValueKind::Keyword && p.id != V::Static) return true;
    /* transform, the individual transform properties, perspective and filter make boxes' containing block */
    for (P q : { P::Transform, P::Translate, P::Rotate, P::Scale, P::Perspective, P::Filter, P::BackdropFilter }) {
        const Value &t = s.get(q);
        if (!(t.kind == ValueKind::Keyword && (t.id == V::None || t.id == V::Invalid))) return true;
    }
    return false;
}

bool establishes_bfc(const ComputedStyle &s)
{
    const Value &d = s.get(P::Display);
    if (is_kw(d, V::FlowRoot) || is_kw(d, V::Flex) || is_kw(d, V::Grid) || is_kw(d, V::Table)) return true;
    if (s.get(P::ColumnCount).kind != ValueKind::Keyword || s.get(P::ColumnWidth).kind != ValueKind::Keyword) return true;
    for (P p : { P::OverflowX, P::OverflowY }) {
        const Value &o = s.get(p);
        if (o.kind == ValueKind::Keyword && o.id != V::Visible && o.id != V::Clip) return true;
    }
    return false;
}

/* width / height from aspect-ratio (auto alone, or none, gives 0) */
double aspect_of(const ComputedStyle &s)
{
    const Value &v = s.get(P::AspectRatio);
    const Value *r = nullptr;
    if (v.kind == ValueKind::Pair) r = &v;
    else if (v.kind == ValueKind::List && v.items.size() == 2 && v.items[1].kind == ValueKind::Pair) r = &v.items[1];
    if (!r || r->items.size() != 2) return 0;
    double w = r->items[0].number, h = r->items[1].number;
    return w > 0 && h > 0 ? w / h : 0;
}

bool is_table_box(const ComputedStyle &s)
{
    const Value &d = s.get(P::Display);
    return is_kw(d, V::Table) || is_kw(d, V::InlineTable);
}

bool is_grid(const ComputedStyle &s)
{
    const Value &d = s.get(P::Display);
    return is_kw(d, V::Grid) || is_kw(d, V::InlineGrid) || is_kw(d, V::GridLanes) || is_kw(d, V::InlineGridLanes);
}

/* display: grid-lanes (css-grid-3, "masonry"): items flow into the shortest lane (columns, or rows when only
   grid-template-rows is set) */
bool is_lanes(const ComputedStyle &s)
{
    const Value &d = s.get(P::Display);
    return is_kw(d, V::GridLanes) || is_kw(d, V::InlineGridLanes);
}

bool is_flex(const ComputedStyle &s)
{
    const Value &d = s.get(P::Display);
    return is_kw(d, V::Flex) || is_kw(d, V::InlineFlex);
}

/* sizes a flex container imposes on an item: border-box width and/or height */
struct Force {
    double w = kNaN, h = kNaN;
};

/* ---- margin collapsing state ---- */

struct Acc {
    double pos = 0, neg = 0;
    void add(double m) { if (m > 0) pos = std::max(pos, m); else neg = std::min(neg, m); }
    double value() const { return pos + neg; }
    void reset() { pos = neg = 0; }
};

struct Flow {
    double cursor = 0;
    Acc acc;
    std::vector<LayoutBox *> pending; /* boxes whose top edge waits for their margins to resolve */
    void resolve()
    {
        cursor += acc.value();
        acc.reset();
        for (LayoutBox *b : pending) b->border.y = cursor;
        pending.clear();
    }
};

void translate(LayoutBox &b, double dx, double dy)
{
    b.border.x += dx; b.border.y += dy;
    for (auto &c : b.children) translate(*c, dx, dy);
    for (auto &a : b.atoms) translate(*a, dx, dy);
    for (LineBox &l : b.lines) {
        l.rect.x += dx; l.rect.y += dy; l.baseline += dy;
        for (TextRun &r : l.runs) { r.x += dx; r.baseline += dy; }
        for (InlineFragment &f : l.inlines) { f.rect.x += dx; f.rect.y += dy; }
    }
    if (b.has_marker) { b.marker.x += dx; b.marker.baseline += dy; }
}

std::string roman(long n, bool upper)
{
    static const struct { int v; const char *s; } t[] = { { 1000, "m" }, { 900, "cm" }, { 500, "d" }, { 400, "cd" }, { 100, "c" }, { 90, "xc" },
                                                        { 50, "l" }, { 40, "xl" }, { 10, "x" }, { 9, "ix" }, { 5, "v" }, { 4, "iv" }, { 1, "i" } };
    if (n <= 0 || n >= 4000) return std::to_string(n);
    std::string r;
    for (auto &e : t) while (n >= e.v) { r += e.s; n -= e.v; }
    if (upper) for (char &c : r) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return r;
}

std::string alpha(long n, bool upper)
{
    if (n <= 0) return std::to_string(n);
    std::string r;
    while (n > 0) { n--; r.insert(r.begin(), static_cast<char>((upper ? 'A' : 'a') + n % 26)); }
    return r;
}

/* the marker's text for item number n, or empty for list-style-type none */
std::string marker_text(const Value &type, long n)
{
    if (type.kind == ValueKind::String) return type.text;
    std::string name;
    if (type.kind == ValueKind::CustomIdent) name = type.text;
    else if (type.kind == ValueKind::Keyword) {
        switch (type.id) {
        case V::None: return "";
        case V::Disc: return "\xE2\x80\xA2 ";
        case V::Circle: return "\xE2\x97\xA6 ";
        case V::Square: return "\xE2\x96\xAA ";
        case V::DisclosureOpen: return "\xE2\x96\xBE ";
        case V::DisclosureClosed: return "\xE2\x96\xB8 ";
        default: return std::to_string(n) + ". ";
        }
    }
    if (name == "lower-alpha" || name == "lower-latin") return alpha(n, false) + ". ";
    if (name == "upper-alpha" || name == "upper-latin") return alpha(n, true) + ". ";
    if (name == "lower-roman") return roman(n, false) + ". ";
    if (name == "upper-roman") return roman(n, true) + ". ";
    if (name == "decimal-leading-zero") return (n >= 0 && n < 10 ? "0" : "") + std::to_string(n) + ". ";
    if (name == "disc") return "\xE2\x80\xA2 ";
    return std::to_string(n) + ". ";
}

/* baseline of the first line in the box (descending into children), false if there is none */
bool first_baseline(const LayoutBox &b, double &out, const ComputedStyle *&st, ElementHandle &node)
{
    if (!b.lines.empty()) {
        const LineBox &l = b.lines[0];
        out = l.baseline;
        st = l.runs.empty() ? b.style : l.runs[0].style;
        node = b.node;
        return true;
    }
    for (const auto &c : b.children)
        if (first_baseline(*c, out, st, node)) return true;
    return false;
}


/* ---- text transforms (UTF-8 in, UTF-8 out) ---- */

uint32_t upper_cp(uint32_t c)
{
    if (c >= 'a' && c <= 'z') return c - 32;
    if (c < 0x80) return c;
    if (c == 0xB5) return 0x39C;
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7) return c - 32;
    if (c == 0xFF) return 0x178;
    if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) return (c & 1) ? c - 1 : c;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return (c & 1) ? c : c - 1;
    if (c >= 0x3B1 && c <= 0x3C9) return c == 0x3C2 ? 0x3A3 : c - 32;
    if (c >= 0x3AC && c <= 0x3AF) return c == 0x3AC ? 0x386 : c - 0x25;
    if (c >= 0x430 && c <= 0x44F) return c - 32;
    if (c >= 0x450 && c <= 0x45F) return c - 80;
    return c;
}

uint32_t lower_cp(uint32_t c)
{
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c < 0x80) return c;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
    if (c == 0x178) return 0xFF;
    if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) return (c & 1) ? c : c + 1;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return (c & 1) ? c + 1 : c;
    if (c >= 0x391 && c <= 0x3A9 && c != 0x3A2) return c + 32;
    if (c >= 0x410 && c <= 0x42F) return c + 32;
    if (c >= 0x400 && c <= 0x40F) return c + 80;
    return c;
}

void put_utf8(std::string &out, uint32_t c)
{
    if (c < 0x80) out.push_back(char(c));
    else if (c < 0x800) { out.push_back(char(0xC0 | (c >> 6))); out.push_back(char(0x80 | (c & 63))); }
    else if (c < 0x10000) { out.push_back(char(0xE0 | (c >> 12))); out.push_back(char(0x80 | ((c >> 6) & 63))); out.push_back(char(0x80 | (c & 63))); }
    else { out.push_back(char(0xF0 | (c >> 18))); out.push_back(char(0x80 | ((c >> 12) & 63))); out.push_back(char(0x80 | ((c >> 6) & 63))); out.push_back(char(0x80 | (c & 63))); }
}

/* the code points of s: byte offset and value of each */
void code_points(std::string_view s, std::vector<std::pair<size_t, uint32_t>> &out)
{
    out.clear();
    for (size_t i = 0; i < s.size();) {
        unsigned char b = static_cast<unsigned char>(s[i]);
        size_t n = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : (b >> 3) == 30 ? 4 : 1;
        uint32_t c = n == 1 ? b : (b & (0xFF >> (n + 1)));
        for (size_t k = 1; k < n && i + k < s.size(); k++) c = (c << 6) | (static_cast<unsigned char>(s[i + k]) & 63);
        out.emplace_back(i, c);
        i += n;
    }
}

std::string transform_text(std::string_view w, V mode)
{
    std::vector<std::pair<size_t, uint32_t>> cps;
    code_points(w, cps);
    std::string out;
    bool first = true;
    for (auto &[at, c] : cps) {
        (void)at;
        if (mode == V::Uppercase) {
            if (c == 0xDF) { out += "SS"; continue; }
            put_utf8(out, upper_cp(c));
        } else if (mode == V::Lowercase) put_utf8(out, lower_cp(c));
        else if (mode == V::Capitalize) { put_utf8(out, first ? upper_cp(c) : c); first = false; }
        else if (mode == V::FullWidth) {
            if (c >= 0x21 && c <= 0x7E) put_utf8(out, c + 0xFEE0);
            else if (c == ' ') put_utf8(out, 0x3000);
            else put_utf8(out, c);
        } else put_utf8(out, c);
    }
    return out;
}

/* ---- inline items ---- */

struct Item {
    enum Kind { Word, Space, Open, Close, Atom, Break, Float } kind = Word;
    std::string text;
    double width = 0;
    bool collapsible = true;   /* Space */
    bool can_wrap = true;
    const ComputedStyle *style = nullptr;
    ElementHandle node = nullptr;
    LayoutBox *box = nullptr;  /* Atom, in layout mode */
    bool glue = false;         /* Word: no break opportunity before it (it continues the word before) */
    bool brk = false;          /* Word: may be broken anywhere when it alone is too wide (overflow-wrap) */
    bool hyphen = false;       /* Word: a soft hyphen follows it; a line that breaks there shows a hyphen */
    bool paints = false;       /* Open: the inline box has a background, border, shadow or outline of its own */
    bool upright = false;      /* Word, in vertical text: set upright (a 1em advance per character) */
    bool combine = false;      /* Word: text-combine-upright, one 1em cell */
    double shift = 0;          /* vertical-align: how far up the item's baseline sits from the line's */
    uint8_t deco = 0;
    const ComputedStyle *deco_style = nullptr;
    double min_w = 0;          /* Atom: its min-content outer width, in intrinsic mode */
    uint8_t level = 0;         /* bidi embedding level on its line */
    uint32_t group = 0;        /* vertical-align top/bottom subtree it belongs to (0: the line's baseline group) */
};

struct Layouter {
    const LayoutHost &host;
    const StyleEngine &styles;
    double vw, vh;
    Layouter(const LayoutHost &h, const StyleEngine &st, double w, double hgt) : host(h), styles(st), vw(w), vh(hgt) {}
    std::unordered_map<const ComputedStyle *, double> space_w;
    std::unordered_map<const ComputedStyle *, FontMetrics> metric_cache;

    const ComputedStyle *style_of(ElementHandle e) const
    {
        const ComputedStyle *cs = styles.style(e);
        return vdepth && cs && vertical_mode(*cs) ? vview(cs) : cs;
    }

    /* ---- vertical writing modes: laid out as horizontal text in a virtual space, then rotated ---- */
    int vdepth = 0;
    mutable std::deque<ComputedStyle> vstore;
    mutable std::unordered_map<const ComputedStyle *, const ComputedStyle *> vcache, vback;
    static bool vertical_mode(const ComputedStyle &s)
    {
        const Value &w = s.get(P::WritingMode);
        return w.kind == ValueKind::Keyword && (w.id == V::VerticalRl || w.id == V::VerticalLr || w.id == V::SidewaysRl || w.id == V::SidewaysLr);
    }
    static bool block_starts_right(const ComputedStyle &s)
    {
        const Value &w = s.get(P::WritingMode);
        return w.id == V::VerticalRl || w.id == V::SidewaysRl;
    }
    static bool runs_up(const ComputedStyle &s) { return s.get(P::WritingMode).id == V::SidewaysLr; }
    const ComputedStyle *vview(const ComputedStyle *cs) const
    {
        auto it = vcache.find(cs);
        if (it != vcache.end()) return it->second;
        vstore.push_back(cs->axis_swapped(block_starts_right(*cs), runs_up(*cs)));
        const ComputedStyle *v = &vstore.back();
        vcache[cs] = v;
        vback[v] = cs;
        return v;
    }
    const ComputedStyle *vorig(const ComputedStyle *p) const
    {
        auto it = vback.find(p);
        return it == vback.end() ? p : it->second;
    }

    /* maps a box tree laid out in the virtual space (origin ox,oy; block size W) to physical coordinates */
    /* mode 0: vertical-rl / sideways-rl (blocks from the right, inline down), 1: vertical-lr (from the left,
       inline down), 2: sideways-lr (from the left, inline up); W the block size, I the inline size */
    void vrotate(LayoutBox &bx, double ox, double oy, double W, int mode, double I) const
    {
        if (bx.orthogonal) { /* a horizontal box: its own layout, placed where its placeholder lands */
            Rect pr = mode == 0 ? Rect { W - (bx.border.y - oy) - bx.border.h, bx.border.x - ox, bx.border.h, bx.border.w }
                    : mode == 1 ? Rect { bx.border.y - oy, bx.border.x - ox, bx.border.h, bx.border.w }
                                : Rect { bx.border.y - oy, I - (bx.border.x - ox) - bx.border.w, bx.border.h, bx.border.w };
            std::unique_ptr<LayoutBox> real = std::move(bx.orthogonal);
            Rect mb = real->margin_box();
            translate(*real, pr.x - mb.x, pr.y - mb.y);
            bx = std::move(*real);
            return;
        }
        auto mapr = [&](const Rect &r) {
            double rx = r.x - ox, ry = r.y - oy;
            if (mode == 2) return Rect { ry, I - rx - r.w, r.h, r.w };
            return Rect { mode == 0 ? W - ry - r.h : ry, rx, r.h, r.w };
        };
        auto mape = [&](const Edges &e) {
            if (mode == 2) return Edges { e.right, e.bottom, e.left, e.top };
            return mode == 0 ? Edges{ e.left, e.top, e.right, e.bottom } : Edges{ e.left, e.bottom, e.right, e.top };
        };
        auto fix_run = [&](TextRun &r, double line_top, double line_h_x, double line_w) {
            double top_off = r.baseline - line_top;
            double start = r.x - ox;
            if (mode == 2) { /* ascent to the left, running up from the bottom */
                r.x = line_h_x + top_off;
                r.baseline = I - start;
                r.ccw = true;
                r.upright = false;
            } else {
                r.x = line_h_x + line_w - top_off;
                r.baseline = start;
            }
            r.vertical = true; /* r.upright was set from the items (text-orientation, mixed per character) */
            if (r.deco_style) r.deco_style = vorig(r.deco_style); /* decorations are drawn along the run */
            r.style = vorig(r.style);
        };
        for (LineBox &l : bx.lines) {
            Rect pr = mapr(l.rect);
            for (InlineFragment &f : l.inlines) f.rect = mapr(f.rect);
            for (TextRun &r : l.runs) fix_run(r, l.rect.y, pr.x, pr.w);
            l.rect = pr;
            l.baseline = pr.y;
        }
        if (bx.has_marker) {
            Rect line { bx.border.x, bx.marker.baseline - bx.marker.ascent, 0, bx.marker.ascent + bx.marker.descent };
            Rect pr = mapr(line);
            fix_run(bx.marker, line.y, pr.x, pr.w);
        }
        for (Rect &r : bx.column_rules) r = mapr(r);
        bx.border = mapr(bx.border);
        bx.margin = mape(bx.margin);
        bx.border_width = mape(bx.border_width);
        bx.padding = mape(bx.padding);
        bx.style = vorig(bx.style);
        for (const ComputedStyle *&bs : bx.border_src) bs = vorig(bs);
        for (auto &c : bx.children) vrotate(*c, ox, oy, W, mode, I);
        for (auto &a : bx.atoms) vrotate(*a, ox, oy, W, mode, I);
    }

    /* a horizontal-tb box inside vertical text (an orthogonal flow, css-writing-modes 7.3): laid out upright in
       its own space, its width fitted to the initial containing block's; in the virtual space it is a placeholder
       of the rotated size, swapped for the real layout when the vertical box is rotated */
    std::unique_ptr<LayoutBox> orthogonal_box(ElementHandle n, const ComputedStyle &cs)
    {
        int saved = vdepth;
        vdepth = 0;
        auto real = std::make_unique<LayoutBox>();
        Flow f;
        std::vector<AbsPending> sink;
        abs_stack.push_back(&sink);
        double avail = vw > 0 ? vw : 800;
        block(*real, n, cs, avail, kNaN, 0, f, true, true, false);
        f.resolve();
        abs_stack.pop_back();
        if (!sink.empty()) flush_abs(*real, sink, real->border);
        vdepth = saved;
        Rect mb = real->margin_box();
        auto ph = std::make_unique<LayoutBox>();
        ph->style = &cs;
        ph->anonymous = true;
        ph->border = { 0, 0, mb.h, mb.w };
        ph->orthogonal = std::move(real);
        return ph;
    }

    void vertical_block(LayoutBox &b, ElementHandle el, const ComputedStyle &s, double cbw, double cbh, double x, Flow &flow,
                        bool shrink_to_fit, const Force *force)
    {
        bool rl = block_starts_right(s);
        LayoutBox ph;
        edges(s, cbw, ph);
        const Value &ml = s.get(P::MarginLeft), &mr = s.get(P::MarginRight);
        bool ml_auto = is_kw(ml, V::Auto), mr_auto = is_kw(mr, V::Auto);
        double mlv = ml_auto ? 0 : px(ml, cbw), mrv = mr_auto ? 0 : px(mr, cbw);
        bool border_box = is_kw(s.get(P::BoxSizing), V::BorderBox);
        double pbv = ph.padding.vertical() + ph.border_width.vertical();
        double pbh = ph.padding.horizontal() + ph.border_width.horizontal();
        double v;
        double H = kNaN, W = kNaN;
        if (force && !std::isnan(force->h)) H = force->h;
        else if (eval_math(s.get(P::Height), cbh, v) && !std::isnan(v)) H = border_box ? v : v + pbv;
        if (std::isnan(H)) H = std::max(0.0, (!std::isnan(cbh) ? cbh : (vh > 0 ? vh : 600.0)) - ph.margin.vertical());
        if (eval_math(s.get(P::MaxHeight), cbh, v) && !std::isnan(v)) H = std::min(H, border_box ? v : v + pbv);
        if (eval_math(s.get(P::MinHeight), cbh, v) && !std::isnan(v)) H = std::max(H, border_box ? v : v + pbv);
        if (force && !std::isnan(force->w)) W = force->w;
        else if (eval_math(s.get(P::Width), cbw, v) && !std::isnan(v)) W = border_box ? v : v + pbh;

        Force vf;
        vf.w = H;
        vf.h = W;
        LayoutBox vb;
        Flow vflow;
        std::vector<AbsPending> sink;
        abs_stack.push_back(&sink);
        vdepth++;
        block(vb, el, *vview(&s), H, kNaN, 0, vflow, true, false, false, &vf);
        vflow.resolve();
        vdepth--;
        abs_stack.pop_back();
        if (!sink.empty()) flush_abs(vb, sink, vb.border);
        double Wd = vb.border.h;
        vrotate(vb, vb.border.x, vb.border.y, Wd, runs_up(s) ? 2 : rl ? 0 : 1, vb.border.w);

        double rest = cbw - (Wd + mlv + mrv);
        double left = mlv, right = mrv;
        if (!shrink_to_fit) {
            if (ml_auto && mr_auto) { left += std::max(0.0, rest) / 2; right += std::max(0.0, rest) / 2; }
            else if (ml_auto) left += std::max(0.0, rest);
            else if (mr_auto) right += std::max(0.0, rest);
            else right += rest;
        }
        b = std::move(vb);
        b.margin = { ph.margin.top, right, ph.margin.bottom, left };
        flow.acc.add(ph.margin.top);
        flow.resolve();
        translate(b, x + left - b.border.x, flow.cursor - b.border.y);
        flow.cursor += H;
        flow.acc.add(ph.margin.bottom);
    }


    FontMetrics metrics(const ComputedStyle &s)
    {
        auto it = metric_cache.find(&s);
        if (it != metric_cache.end()) return it->second;
        return metric_cache[&s] = host.metrics(s);
    }
    double space_width(const ComputedStyle &s)
    {
        auto it = space_w.find(&s);
        if (it != space_w.end()) return it->second;
        return space_w[&s] = host.measure_text(" ", s);
    }

    /* ---- box edges ---- */
    static double px(const Value &v, double base, double fallback = 0)
    {
        double out;
        return eval_math(v, base, out) ? out : fallback;
    }

    struct CollapsedEdges { double w[4] = { 0, 0, 0, 0 }; const ComputedStyle *src[4] = { nullptr, nullptr, nullptr, nullptr }; unsigned char side[4] = { 0, 1, 2, 3 }; };
    std::unordered_map<const ComputedStyle *, CollapsedEdges> collapsed_; /* cell style -> its resolved border sides */

    void edges(const ComputedStyle &s, double cbw, LayoutBox &b, bool horizontal_margins_auto_ok = true)
    {
        (void)horizontal_margins_auto_ok;
        b.padding = { px(s.get(P::PaddingTop), cbw), px(s.get(P::PaddingRight), cbw), px(s.get(P::PaddingBottom), cbw), px(s.get(P::PaddingLeft), cbw) };
        auto w = [&](P p) { return std::max(0.0, px(s.get(p), 0)); };
        b.border_width = { w(P::BorderTopWidth), w(P::BorderRightWidth), w(P::BorderBottomWidth), w(P::BorderLeftWidth) };
        if (is_table_box(s) && is_kw(s.get(P::BorderCollapse), V::Collapse)) {
            b.border_width = { 0, 0, 0, 0 }; /* the cells carry the collapsed borders */
        } else if (!collapsed_.empty()) {
            auto it = collapsed_.find(&s);
            if (it != collapsed_.end()) {
                b.border_width = { it->second.w[0], it->second.w[1], it->second.w[2], it->second.w[3] };
                for (int i = 0; i < 4; i++) { b.border_src[i] = it->second.src[i]; b.border_src_side[i] = it->second.side[i]; }
            }
        }
        b.margin.top = px(s.get(P::MarginTop), cbw);
        b.margin.bottom = px(s.get(P::MarginBottom), cbw);
    }

    /* ---- children classification ---- */

    template <typename F> void each_node(ElementHandle el, F &&f)
    {
        for (ElementHandle n = host.first_node(el); n; n = host.next_node(n)) {
            if (!host.is_text(n)) {
                const ComputedStyle *cs = style_of(n);
                if (cs && display_of(*cs) == Disp::Contents) { each_node(n, f); continue; }
            }
            f(n);
        }
    }

    bool has_block_child(ElementHandle el)
    {
        if (block_pseudo(el, StyledPseudo::Before) || block_pseudo(el, StyledPseudo::After)) return true;
        bool found = false;
        each_node(el, [&](ElementHandle n) {
            if (found || host.is_text(n)) return;
            const ComputedStyle *cs = style_of(n);
            if (cs && display_of(*cs) == Disp::Block && !out_of_flow(*cs)) found = true;
        });
        return found;
    }

    /* ---- inline item collection ---- */

    struct Collect {
        std::vector<Item> items;
        bool last_space = true; /* collapsing: the previous character was a space (or the start) */
        bool intrinsic = false;
        double atom_avail = 0;
    };

    void add_text(Collect &c, std::string_view t, const ComputedStyle &s, ElementHandle node)
    {
        const Value &col = s.get(P::WhiteSpaceCollapse);
        bool preserve = col.kind == ValueKind::Keyword && (col.id == V::Preserve || col.id == V::BreakSpaces);
        bool keep_breaks = col.kind == ValueKind::Keyword && (col.id == V::PreserveBreaks || preserve);
        bool wrap = !is_kw(s.get(P::TextWrapMode), V::Nowrap);
        size_t i = 0;
        const Value &ttv = s.get(P::TextTransform);
        V transform = ttv.kind == ValueKind::Keyword ? ttv.id : V::None;
        double ls = 0, ws = 0;
        {
            const Value &lv = s.get(P::LetterSpacing), &wv = s.get(P::WordSpacing);
            if (lv.kind == ValueKind::Numeric) ls = px(lv, 0);
            if (wv.kind == ValueKind::Numeric) ws = px(wv, 0);
        }
        const Value &owv = s.get(P::OverflowWrap), &wbv = s.get(P::WordBreak), &lbv = s.get(P::LineBreak);
        bool break_all = is_kw(wbv, V::BreakAll);
        /* word-break: break-word is normal with overflow-wrap: anywhere */
        bool brk = break_all || is_kw(wbv, V::BreakWord) || is_kw(owv, V::BreakWord) || is_kw(owv, V::Anywhere);
        LineBreakOptions lb_opts;
        if (break_all) lb_opts.words = LineBreakOptions::Words::BreakAll;
        else if (is_kw(wbv, V::KeepAll)) lb_opts.words = LineBreakOptions::Words::KeepAll;
        if (is_kw(lbv, V::Strict)) lb_opts.strictness = LineBreakOptions::Strictness::Strict;
        else if (is_kw(lbv, V::Loose)) lb_opts.strictness = LineBreakOptions::Strictness::Loose;
        else if (is_kw(lbv, V::Anywhere)) lb_opts.strictness = LineBreakOptions::Strictness::Anywhere;
        bool hyphenate = wrap && !is_kw(s.get(P::Hyphens), V::None);
        /* vertical text (laid out in the virtual horizontal space): which characters stand upright, and digit
           runs combined into one cell */
        const ComputedStyle *orig = vorig(&s);
        bool vtext = orig != &s;
        int orient = 0; /* 0 mixed, 1 upright, 2 sideways */
        int combine_digits = 0;
        bool combine_all = false;
        if (vtext) {
            const Value &wm = orig->get(P::WritingMode), &to = orig->get(P::TextOrientation);
            if (is_kw(wm, V::SidewaysRl) || is_kw(wm, V::SidewaysLr) || is_kw(to, V::Sideways)) orient = 2;
            else if (is_kw(to, V::Upright)) orient = 1;
            const Value &tcu = orig->get(P::TextCombineUpright);
            if (is_kw(tcu, V::All)) combine_all = true;
            else if (is_kw(tcu, V::Digits)) combine_digits = 2;
            else if (tcu.kind == ValueKind::List && !tcu.items.empty() && is_kw(tcu.items[0], V::Digits))
                combine_digits = tcu.items.size() > 1 && tcu.items[1].kind == ValueKind::Numeric ? std::clamp(int(tcu.items[1].number), 2, 4) : 2;
        }
        if (vtext && combine_all) { /* the whole text in one upright cell */
            std::string all;
            for (char ch : t) if (!(ch == '\n' || ch == '\r' || ch == '\t')) all += ch;
            while (!all.empty() && all.back() == ' ') all.pop_back();
            size_t lead = all.find_first_not_of(' ');
            if (lead == std::string::npos) return;
            Item it;
            it.kind = Item::Word; it.text = all.substr(lead); it.width = s.font_px();
            it.style = &s; it.node = node; it.can_wrap = wrap; it.upright = true; it.combine = true;
            bool g = !c.last_space;
            if (g) {
                g = false;
                for (size_t k = c.items.size(); k-- > 0;) {
                    if (c.items[k].kind == Item::Open || c.items[k].kind == Item::Close) continue;
                    g = c.items[k].kind == Item::Word;
                    break;
                }
            }
            it.glue = g;
            stamp(it);
            c.items.push_back(std::move(it));
            c.last_space = false;
            return;
        }
        /* hyphens: auto: soft hyphens where the language's patterns allow, before the break rules see the word */
        const std::string *auto_hyphens = nullptr;
        if (wrap && is_kw(s.get(P::Hyphens), V::Auto)) {
            const std::string &lang = lang_of(node);
            if (can_hyphenate(lang)) auto_hyphens = &lang;
        }
        std::vector<std::pair<size_t, uint32_t>> cps;
        auto glued = [&] {
            if (c.last_space) return false;
            for (size_t k = c.items.size(); k-- > 0;) {
                Item::Kind kd = c.items[k].kind;
                if (kd == Item::Open || kd == Item::Close) continue;
                return kd == Item::Word;
            }
            return false;
        };
        auto flush_word = [&](size_t from, size_t to) {
            if (to <= from) return;
            std::string text = transform == V::None ? std::string(t.substr(from, to - from)) : transform_text(t.substr(from, to - from), transform);
            if (auto_hyphens) text = insert_hyphens(text, *auto_hyphens);
            auto push_one = [&](const std::string &piece, bool glue, bool hyphen, bool upright, bool combine) {
                Item it;
                it.hyphen = hyphen;
                it.upright = upright;
                it.combine = combine;
                it.kind = Item::Word;
                it.text = piece;
                it.width = host.measure_text(piece, s);
                if (ls != 0) { std::vector<std::pair<size_t, uint32_t>> n; code_points(piece, n); it.width += ls * double(n.size()); }
                it.style = &s; it.node = node; it.can_wrap = wrap; it.glue = glue; it.brk = brk && wrap;
                if (upright) { /* each character, or the combined cell, advances 1em down the line */
                    std::vector<std::pair<size_t, uint32_t>> n;
                    code_points(piece, n);
                    it.width = s.font_px() * double(combine ? 1 : n.size());
                }
                stamp(it);
                c.items.push_back(std::move(it));
                c.last_space = false;
            };
            /* in vertical text a piece splits where characters change between upright and sideways (and at digit
               runs to combine); the parts stay glued */
            auto push = [&](const std::string &piece, bool glue, bool hyphen = false) {
                if (!vtext || (orient == 2 && !combine_digits)) { push_one(piece, glue, hyphen, false, false); return; }
                std::vector<std::pair<size_t, uint32_t>> n;
                code_points(piece, n);
                auto kind = [&](size_t k) { /* 0 sideways, 1 upright, 2 a digit */
                    uint32_t cp = n[k].second;
                    if (combine_digits && cp >= '0' && cp <= '9') return 2;
                    if (orient == 1) return 1;
                    if (orient == 2) return 0;
                    return vertical_upright(cp) ? 1 : 0;
                };
                size_t k = 0;
                bool first = true;
                while (k < n.size()) {
                    int kd = kind(k);
                    size_t e = k + 1;
                    while (e < n.size() && kind(e) == kd) e++;
                    size_t b0 = n[k].first, b1 = e < n.size() ? n[e].first : piece.size();
                    std::string part = piece.substr(b0, b1 - b0);
                    bool last = e == n.size();
                    if (kd == 2) {
                        bool fits = int(e - k) <= combine_digits;
                        bool up = fits || orient == 1 || (orient == 0 && vertical_upright('0'));
                        push_one(part, first ? glue : true, last && hyphen, up, fits);
                    } else {
                        push_one(part, first ? glue : true, last && hyphen, kd == 1, false);
                    }
                    first = false;
                    k = e;
                }
            };
            /* break opportunities inside the word (UAX #14, as line-break and word-break tailor it); soft hyphens
               are dropped, and with hyphens other than none a break after one shows a hyphen */
            bool simple = true; /* ASCII letters and digits never break between themselves */
            for (unsigned char ch : text)
                if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9'))) { simple = false; break; }
            if (simple && lb_opts.words != LineBreakOptions::Words::BreakAll && lb_opts.strictness != LineBreakOptions::Strictness::Anywhere)
                { push(text, glued()); return; }
            code_points(text, cps);
            lb_cps.clear();
            for (auto &cp : cps) lb_cps.push_back(cp.second);
            if (wrap) line_break_opportunities(lb_cps, lb_opts, lb_out);
            else lb_out.assign(lb_cps.size(), BreakKind::None);
            std::string piece;
            bool piece_glue = glued();
            for (size_t k = 0; k < cps.size(); k++) {
                uint32_t cp = cps[k].second;
                size_t e = k + 1 < cps.size() ? cps[k + 1].first : text.size();
                if (k > 0 && lb_out[k] != BreakKind::None && !piece.empty()) {
                    bool after_shy = cps[k - 1].second == 0xAD;
                    if (!after_shy || hyphenate) {
                        push(piece, piece_glue, after_shy);
                        piece.clear();
                        piece_glue = false;
                    }
                }
                if (cp == 0xAD) continue; /* invisible unless the line breaks there */
                piece.append(text, cps[k].first, e - cps[k].first);
            }
            if (!piece.empty()) push(piece, piece_glue);
            return;
        };
        size_t word_start = 0;
        for (i = 0; i <= t.size(); i++) {
            char ch = i < t.size() ? t[i] : ' ';
            bool is_ws = ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f';
            if (!is_ws && i < t.size()) continue;
            flush_word(word_start, i);
            word_start = i + 1;
            if (i >= t.size()) break;
            if (ch == '\n' && keep_breaks) {
                Item b; b.kind = Item::Break; b.style = &s; b.node = node;
                c.items.push_back(b);
                c.last_space = true;
            } else if (preserve || (keep_breaks && ch != '\n')) {
                if (!preserve && c.last_space) continue; /* preserve-breaks collapses spaces */
                /* a tab is tab-size spaces wide (a number), or that length */
                int n = 1;
                double tab_px = -1;
                if (ch == '\t') {
                    const Value &tv = s.get(P::TabSize);
                    n = 8;
                    if (tv.kind == ValueKind::Numeric && (tv.unit == Unit::Number || tv.unit == Unit::Integer)) n = std::max(0, int(tv.number));
                    else if (eval_math(tv, 0, tab_px) && !std::isnan(tab_px)) n = 1;
                    else tab_px = -1;
                }
                for (int k = 0; k < n; k++) {
                    Item sp; sp.kind = Item::Space; sp.width = tab_px >= 0 ? tab_px : space_width(s) + ws + ls; sp.collapsible = false;
                    sp.style = &s; sp.node = node; sp.can_wrap = wrap && !is_kw(col, V::BreakSpaces) ? wrap : wrap;
                    sp.text = " ";
                    stamp(sp);
                    c.items.push_back(sp);
                }
                c.last_space = true;
            } else if (!c.last_space) {
                Item sp; sp.kind = Item::Space; sp.width = space_width(s) + ws + ls; sp.collapsible = true;
                sp.style = &s; sp.node = node; sp.can_wrap = wrap; sp.text = " ";
                stamp(sp);
                c.items.push_back(sp);
                c.last_space = true;
            }
        }
    }

    /* ::before / ::after with string content, as inline text (block-level generated boxes, counters
       and attr() are not laid out yet) */

    /* ---- counters and generated-content strings ---- */
    static std::string format_counter(long n, const Value *style)
    {
        std::string st = style ? ident_text(*style) : "decimal";
        if (st == "none") return "";
        if (st == "decimal-leading-zero") { std::string d = std::to_string(n < 0 ? -n : n); if (d.size() < 2) d = "0" + d; return (n < 0 ? "-" : "") + d; }
        if (st == "lower-roman") return roman(n, false);
        if (st == "upper-roman") return roman(n, true);
        if (st == "lower-alpha" || st == "lower-latin") return alpha(n, false);
        if (st == "upper-alpha" || st == "upper-latin") return alpha(n, true);
        if (st == "disc") return "\xE2\x80\xA2";
        if (st == "circle") return "\xE2\x97\xA6";
        if (st == "square") return "\xE2\x96\xAA";
        return std::to_string(n);
    }

    struct CounterEntry { std::string name; long value; };
    std::vector<CounterEntry> counter_stack;
    std::unordered_map<std::string, std::string> counter_text; /* "<element ptr>:<pseudo>" -> content text */
    bool counters_ready = false;
    ElementHandle doc_root = nullptr;

    static std::string pseudo_key(ElementHandle e, StyledPseudo w)
    {
        return std::to_string(reinterpret_cast<uintptr_t>(e)) + ":" + std::to_string(int(w));
    }

    static bool uses_counters(const Value &cv)
    {
        if (cv.kind != ValueKind::List) return false;
        for (const Value &i : cv.items)
            if (i.kind == ValueKind::Function && (i.text == "counter" || i.text == "counters")) return true;
        return false;
    }

    std::string eval_content(ElementHandle owner, const Value &cv)
    {
        std::string text;
        for (const Value &i : cv.items) {
            if (i.kind == ValueKind::String) text += i.text;
            else if (i.kind == ValueKind::Keyword) {
                if (i.id == V::OpenQuote) text += "\xE2\x80\x9C";
                else if (i.id == V::CloseQuote) text += "\xE2\x80\x9D";
            } else if (i.kind == ValueKind::Function && !i.items.empty()) {
                if (i.text == "attr") {
                    std::string_view val;
                    if (host.attribute(owner, ident_text(i.items[0]), val)) text += val;
                } else if (i.text == "counter") {
                    std::string name = ident_text(i.items[0]);
                    long v = 0;
                    for (size_t k = counter_stack.size(); k-- > 0;)
                        if (counter_stack[k].name == name) { v = counter_stack[k].value; break; }
                    text += format_counter(v, i.items.size() > 1 ? &i.items[1] : nullptr);
                } else if (i.text == "counters" && i.items.size() >= 2) {
                    std::string name = ident_text(i.items[0]);
                    std::string sep = i.items[1].kind == ValueKind::String ? i.items[1].text : ".";
                    bool first = true;
                    for (const CounterEntry &e : counter_stack)
                        if (e.name == name) {
                            if (!first) text += sep;
                            first = false;
                            text += format_counter(e.value, i.items.size() > 2 ? &i.items[2] : nullptr);
                        }
                    if (first) text += format_counter(0, i.items.size() > 2 ? &i.items[2] : nullptr);
                }
            }
        }
        return text;
    }

    static void each_counter_op(const Value &v, const std::function<void(const std::string &, bool, long)> &fn, long dflt)
    {
        if (v.kind != ValueKind::List) return;
        for (const Value &pr : v.items) {
            if (pr.kind != ValueKind::List || pr.items.empty()) continue;
            bool has = pr.items.size() > 1;
            fn(ident_text(pr.items[0]), has, has ? static_cast<long>(pr.items[1].number) : dflt);
        }
    }

    CounterEntry *find_counter(const std::string &name)
    {
        for (size_t k = counter_stack.size(); k-- > 0;)
            if (counter_stack[k].name == name) return &counter_stack[k];
        return nullptr;
    }

    void counter_walk(ElementHandle el)
    {
        const ComputedStyle *cs = styles.style(el);
        if (!cs || display_of(*cs) == Disp::None) return;
        each_counter_op(cs->get(P::CounterReset), [&](const std::string &n, bool, long v) { counter_stack.push_back({ n, v }); }, 0);
        bool listed = false;
        each_counter_op(cs->get(P::CounterIncrement), [&](const std::string &n, bool, long v) {
            if (n == "list-item") listed = true;
            CounterEntry *e = find_counter(n);
            if (!e) { counter_stack.push_back({ n, 0 }); e = &counter_stack.back(); }
            e->value += v;
        }, 1);
        if (!listed && is_kw(cs->get(P::Display), V::ListItem)) {
            CounterEntry *e = find_counter("list-item");
            if (!e) { counter_stack.push_back({ "list-item", 0 }); e = &counter_stack.back(); }
            e->value += 1;
        }
        each_counter_op(cs->get(P::CounterSet), [&](const std::string &n, bool, long v) {
            CounterEntry *e = find_counter(n);
            if (!e) { counter_stack.push_back({ n, 0 }); e = &counter_stack.back(); }
            e->value = v;
        }, 0);
        const ElementStyle *es = styles.get(el);
        auto pseudo = [&](StyledPseudo w) {
            const ComputedStyle *ps = es ? es->pseudo_style(w) : nullptr;
            if (!ps || !uses_counters(ps->get(P::Content))) return;
            /* a ::marker's list-item counter is the item's number (start, reversed and value applied) */
            CounterEntry *li = w == StyledPseudo::Marker ? find_counter("list-item") : nullptr;
            long saved = li ? li->value : 0;
            if (li) li->value = list_ordinal(el);
            counter_text[pseudo_key(el, w)] = eval_content(el, ps->get(P::Content));
            if (li) li->value = saved;
        };
        if (is_kw(cs->get(P::Display), V::ListItem)) pseudo(StyledPseudo::Marker);
        size_t mark = counter_stack.size();
        pseudo(StyledPseudo::Before);
        for (ElementHandle ch = host.first_child(el); ch; ch = host.next_sibling(ch)) counter_walk(ch);
        pseudo(StyledPseudo::After);
        counter_stack.resize(mark);
    }

    void ensure_counters()
    {
        if (counters_ready) return;
        counters_ready = true;
        if (doc_root) counter_walk(doc_root);
        counter_stack.clear();
    }

    /* the style of a ::before / ::after that generates a box (display not none, content a list), else null */
    const ComputedStyle *pseudo_of(ElementHandle owner, StyledPseudo which) const
    {
        const ElementStyle *es = styles.get(owner);
        const ComputedStyle *ps = es ? es->pseudo_style(which) : nullptr;
        if (!ps) return nullptr;
        const Value &d = ps->get(P::Display);
        if (d.kind == ValueKind::Keyword && d.id == V::None) return nullptr;
        if (ps->get(P::Content).kind != ValueKind::List) return nullptr;
        return ps;
    }
    /* a block-level one: laid out as its own block box among the owner's block children */
    const ComputedStyle *block_pseudo(ElementHandle owner, StyledPseudo which) const
    {
        const ComputedStyle *ps = pseudo_of(owner, which);
        return ps && display_of(*ps) == Disp::Block && !out_of_flow(*ps) && !float_side(*ps) ? ps : nullptr;
    }
    std::string pseudo_text(ElementHandle owner, StyledPseudo which, const ComputedStyle &ps)
    {
        const Value &cv = ps.get(P::Content);
        if (!uses_counters(cv)) return eval_content(owner, cv);
        ensure_counters();
        auto it = counter_text.find(pseudo_key(owner, which));
        return it != counter_text.end() ? it->second : std::string();
    }

    /* a list item's marker: ::marker's content when it has one (none: no marker), else list-style-type for
       the item's number; `style` is what it is drawn in (::marker's style, else the item's) */
    std::string marker_for(ElementHandle el, const ComputedStyle &s, const ComputedStyle *&style)
    {
        const ElementStyle *es = styles.get(el);
        const ComputedStyle *ms = es ? es->pseudo_style(StyledPseudo::Marker) : nullptr;
        style = ms ? ms : &s;
        if (ms) {
            const Value &cv = ms->get(P::Content);
            if (is_kw(cv, V::None)) return {};
            if (cv.kind == ValueKind::List) {
                if (!uses_counters(cv)) return eval_content(el, cv);
                ensure_counters();
                auto it = counter_text.find(pseudo_key(el, StyledPseudo::Marker));
                return it != counter_text.end() ? it->second : std::string();
            }
        }
        return marker_text(style->get(P::ListStyleType), list_ordinal(el));
    }

    /* inline-level generated content, as text in the owner's inline content */
    void generated(Collect &c, ElementHandle owner, StyledPseudo which)
    {
        const ComputedStyle *ps = pseudo_of(owner, which);
        if (!ps || display_of(*ps) == Disp::Block) return;
        std::string text = pseudo_text(owner, which, *ps);
        if (display_of(*ps) == Disp::InlineBlock) { /* inline-block (inline-flex...): an atom of its own */
            const ComputedStyle *os = styles.style(owner);
            Item a;
            a.kind = Item::Atom; a.style = ps; a.node = owner;
            a.group = group_stack.empty() ? 0 : group_stack.back();
            a.shift = (shift_stack.empty() ? 0.0 : shift_stack.back()) + (os ? own_shift(*ps, *os, true) : 0.0);
            if (c.intrinsic) {
                auto [mn, mx] = pseudo_intrinsic(owner, which, *ps);
                a.width = mx; a.min_w = mn;
            } else {
                auto box = std::make_unique<LayoutBox>();
                std::vector<Deco> saved;
                saved.swap(deco_stack);
                bool was = in_pseudo_box;
                in_pseudo_box = true;
                pseudo_fill = &text;
                layout_atom(*box, owner, *ps, c.atom_avail);
                pseudo_fill = nullptr;
                in_pseudo_box = was;
                deco_stack.swap(saved);
                box->node = nullptr;
                a.width = box->margin_box().w;
                a.box = box.get();
                atom_store.push_back(std::move(box));
            }
            c.items.push_back(std::move(a));
            c.last_space = false;
            return;
        }
        /* images in the content list: each an atom of its natural size, between the text around it */
        const Value &cv = ps->get(P::Content);
        bool images = false;
        for (const Value &i : cv.items) images = images || i.kind == ValueKind::Url;
        if (text.empty() && !images) return;
        /* an inline box of its own: its edges take room on the line and it can have a background and borders */
        const ComputedStyle *os = styles.style(owner);
        auto len = [&](P p) { return px(ps->get(p), 0); };
        Item o; o.kind = Item::Open; o.style = ps;
        o.width = std::max(0.0, len(P::PaddingLeft)) + std::max(0.0, len(P::BorderLeftWidth)) + len(P::MarginLeft);
        push_deco(*ps);
        shift_stack.push_back((shift_stack.empty() ? 0.0 : shift_stack.back()) + (os ? own_shift(*ps, *os) : 0.0));
        o.shift = shift_stack.back();
        o.group = group_stack.empty() ? 0 : group_stack.back();
        o.paints = visible_inline(*ps);
        c.items.push_back(o);
        if (!images || uses_counters(cv)) {
            if (!text.empty()) add_text(c, text, *ps, owner);
        } else {
            for (const Value &i : cv.items) {
                if (i.kind != ValueKind::Url) {
                    Value one = Value::list(ValueKind::List, { i });
                    std::string t = eval_content(owner, one);
                    if (!t.empty()) add_text(c, t, *ps, owner);
                    continue;
                }
                ReplacedInfo info;
                double w = 0, h = 0;
                if (host.image_size(i.text, info)) {
                    w = info.has_width ? info.width : 0;
                    h = info.has_height ? info.height : 0;
                    if (info.has_width && !info.has_height && info.ratio > 0) h = w / info.ratio;
                    if (info.has_height && !info.has_width && info.ratio > 0) w = h * info.ratio;
                }
                Item a;
                a.kind = Item::Atom; a.style = ps; a.node = owner;
                a.group = group_stack.empty() ? 0 : group_stack.back();
                a.shift = shift_stack.back();
                a.width = w; a.min_w = w;
                if (!c.intrinsic) {
                    auto box = std::make_unique<LayoutBox>();
                    box->style = ps;
                    box->anonymous = true;
                    box->inline_block = true;
                    box->border = { 0, 0, w, h };
                    box->image = i.text;
                    a.box = box.get();
                    atom_store.push_back(std::move(box));
                }
                c.items.push_back(std::move(a));
                c.last_space = false;
            }
        }
        shift_stack.pop_back();
        pop_deco();
        Item cl; cl.kind = Item::Close; cl.style = ps;
        cl.width = std::max(0.0, len(P::PaddingRight)) + std::max(0.0, len(P::BorderRightWidth)) + len(P::MarginRight);
        c.items.push_back(cl);
    }

    /* a block-level ::before / ::after: a block box holding its text */
    const std::string *pseudo_fill = nullptr; /* the text of the generated box block() is laying out */
    void pseudo_block(LayoutBox &parent, ElementHandle owner, StyledPseudo which, const ComputedStyle &ps, double cx, double cw,
                      double cbh, Flow &flow)
    {
        std::string text = pseudo_text(owner, which, ps);
        auto child = std::make_unique<LayoutBox>();
        pseudo_fill = &text;
        block(*child, owner, ps, cw, cbh, cx, flow, establishes_bfc(ps), false, false);
        pseudo_fill = nullptr;
        child->node = nullptr; /* it is no element's own box */
        parent.children.push_back(std::move(child));
    }
    /* min- and max-content width of a block-level one (its margin box) */
    std::pair<double, double> pseudo_intrinsic(ElementHandle owner, StyledPseudo which, const ComputedStyle &ps)
    {
        std::string text = pseudo_text(owner, which, ps);
        pseudo_fill = &text;
        auto r = outer_intrinsic(owner, ps); /* its width, or its text's, plus margins, borders and padding */
        pseudo_fill = nullptr;
        return { r.min, r.max };
    }

    void collect_node(Collect &c, ElementHandle n, ElementHandle parent, const ComputedStyle &parent_style)
    {
        if (host.is_text(n)) {
            add_text(c, host.text(n), parent_style, parent);
            return;
        }
        const ComputedStyle *cs = style_of(n);
        if (!cs) return;
        Disp d = display_of(*cs);
        if (d != Disp::None && out_of_flow(*cs)) { if (!c.intrinsic) add_abs(n, *cs, static_x, static_y); return; }
        if (d == Disp::None) return;
        if (float_side(*cs)) {
            Item f; f.kind = Item::Float; f.style = cs; f.node = n;
            if (c.intrinsic) { Intr in = outer_intrinsic(n, *cs); f.width = in.max; f.min_w = in.min; } /* it sits beside the line */
            c.items.push_back(f);
            return;
        }
        if (d == Disp::Contents) {
            for (ElementHandle k = host.first_node(n); k; k = host.next_node(k))
                collect_node(c, k, parent, parent_style);
            return;
        }
        if (host.local_name(n) == "br") {
            Item b; b.kind = Item::Break; b.style = cs; b.node = n;
            c.items.push_back(b);
            c.last_space = true;
            return;
        }
        bool repl = host.local_name(n) != "br" && is_replaced(n);
        if (d == Disp::Inline && !repl) {
            double pw = std::max(0.0, px(cs->get(P::PaddingLeft), 0)), bw = std::max(0.0, px(cs->get(P::BorderLeftWidth), 0));
            double ml = px(cs->get(P::MarginLeft), 0);
            Item o; o.kind = Item::Open; o.width = pw + bw + ml; o.style = cs; o.node = n;
            push_deco(*cs);
            uint8_t mode = line_relative(*cs);
            if (mode) { group_stack.push_back(new_group(mode)); shift_stack.push_back(0); }
            else shift_stack.push_back((shift_stack.empty() ? 0.0 : shift_stack.back()) + own_shift(*cs, parent_style));
            o.shift = shift_stack.back();
            o.group = group_stack.empty() ? 0 : group_stack.back();
            o.paints = visible_inline(*cs);
            c.items.push_back(o);
            generated(c, n, StyledPseudo::Before);
            for (ElementHandle k = host.first_node(n); k; k = host.next_node(k))
                collect_node(c, k, n, *cs);
            generated(c, n, StyledPseudo::After);
            shift_stack.pop_back();
            if (mode) group_stack.pop_back();
            pop_deco();
            double pr = std::max(0.0, px(cs->get(P::PaddingRight), 0)), br = std::max(0.0, px(cs->get(P::BorderRightWidth), 0));
            double mr = px(cs->get(P::MarginRight), 0);
            Item cl; cl.kind = Item::Close; cl.width = pr + br + mr; cl.style = cs; cl.node = n;
            c.items.push_back(cl);
            return;
        }
        /* an atomic inline: inline-block, or a block inside inline content */
        Item a;
        a.kind = Item::Atom; a.style = cs; a.node = n;
        uint8_t amode = line_relative(*cs);
        if (amode) { a.group = new_group(amode); a.shift = 0; }
        else {
            a.group = group_stack.empty() ? 0 : group_stack.back();
            a.shift = (shift_stack.empty() ? 0.0 : shift_stack.back()) + own_shift(*cs, parent_style, true);
        }
        if (vdepth > 0 && !vertical_mode(*vorig(cs)) && !c.intrinsic) { /* a horizontal inline-block in vertical text */
            auto ph = orthogonal_box(n, *cs);
            a.width = ph->border.w;
            a.box = ph.get();
            atom_store.push_back(std::move(ph));
        } else if (c.intrinsic) {
            Intr in = outer_intrinsic(n, *cs);
            a.width = in.max; a.min_w = in.min;
        } else {
            auto box = std::make_unique<LayoutBox>();
            std::vector<Deco> saved;
            saved.swap(deco_stack);
            layout_atom(*box, n, *cs, c.atom_avail);
            deco_stack.swap(saved);
            a.width = box->margin_box().w;
            a.box = box.get();
            /* text-top / text-bottom need the atom's height: own_shift gave 0 for them */
            const Value &va = cs->get(P::VerticalAlign);
            if (!amode && (is_kw(va, V::TextTop) || is_kw(va, V::TextBottom))) {
                FontMetrics pm = metrics(parent_style);
                a.shift += is_kw(va, V::TextTop) ? pm.ascent - box->margin_box().h : -pm.descent;
            }
            atom_store.push_back(std::move(box));
        }
        c.items.push_back(std::move(a));
        c.last_space = false;
    }

    std::vector<std::unique_ptr<LayoutBox>> atom_store;
    /* the language of an element (its or its nearest ancestor's lang attribute) */
    std::unordered_map<ElementHandle, std::string> lang_cache;
    const std::string &lang_of(ElementHandle e)
    {
        static const std::string none;
        if (!e) return none;
        if (auto it = lang_cache.find(e); it != lang_cache.end()) return it->second;
        std::string_view v;
        std::string r;
        if (host.attribute(e, "lang", v)) r = std::string(v);
        else if (ElementHandle p = host.parent(e)) r = lang_of(p);
        return lang_cache[e] = r;
    }
    /* soft hyphens inserted at the hyphenation points of each run of letters in a word */
    std::string insert_hyphens(const std::string &text, const std::string &lang)
    {
        std::vector<std::pair<size_t, uint32_t>> cps;
        code_points(text, cps);
        auto letter = [](uint32_t c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c != 0xD7 && c != 0xF7 && c < 0x2000 &&
                                                                       line_break_class(c) == LB::AL);
        };
        std::string out;
        size_t k = 0;
        while (k < cps.size()) {
            size_t e = k;
            while (e < cps.size() && letter(cps[e].second)) e++;
            if (e == k) { /* not a letter */
                size_t b1 = k + 1 < cps.size() ? cps[k + 1].first : text.size();
                out.append(text, cps[k].first, b1 - cps[k].first);
                k++;
                continue;
            }
            std::u32string word;
            for (size_t j = k; j < e; j++) {
                uint32_t c = cps[j].second;
                if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
                word += char32_t(c);
            }
            std::vector<size_t> at = hyphenation_points(word, lang);
            size_t next = 0;
            for (size_t j = k; j < e; j++) {
                if (next < at.size() && at[next] == j - k) { out += "\xC2\xAD"; next++; }
                size_t b1 = j + 1 < cps.size() ? cps[j + 1].first : text.size();
                out.append(text, cps[j].first, b1 - cps[j].first);
            }
            k = e;
        }
        return out;
    }
    std::vector<uint32_t> lb_cps;  /* scratch for line breaking */
    std::vector<BreakKind> lb_out;

    /* ---- replaced elements ---- */

    bool is_replaced(ElementHandle el, ReplacedInfo *info = nullptr) const
    {
        ReplacedInfo tmp;
        return host.replaced_size(el, info ? *info : tmp);
    }

    /* content-box width and height of a replaced element (css 2.1 10.3.2, 10.6.2) */
    void replaced_dims(ElementHandle el, const ComputedStyle &st, const LayoutBox &b, double cbw, double cbh, double &w, double &h)
    {
        ReplacedInfo ri;
        host.replaced_size(el, ri);
        double pb_w = b.padding.horizontal() + b.border_width.horizontal();
        double pb_v = b.padding.vertical() + b.border_width.vertical();
        bool border_box = is_kw(st.get(P::BoxSizing), V::BorderBox);
        double v;
        bool has_w = eval_math(st.get(P::Width), cbw, v) && !std::isnan(v), has_h = false;
        double sw = 0, sh = 0;
        if (has_w) sw = std::max(0.0, border_box ? v - pb_w : v);
        if (eval_math(st.get(P::Height), cbh, v) && !std::isnan(v)) { has_h = true; sh = std::max(0.0, border_box ? v - pb_v : v); }
        double ratio = ri.ratio;
        if (ratio <= 0 && ri.has_width && ri.has_height && ri.height > 0) ratio = ri.width / ri.height;
        if (has_w && has_h) { w = sw; h = sh; }
        else if (has_w) { w = sw; h = ratio > 0 ? sw / ratio : (ri.has_height ? ri.height : 150); }
        else if (has_h) { h = sh; w = ratio > 0 ? sh * ratio : (ri.has_width ? ri.width : 300); }
        else {
            w = ri.has_width ? ri.width : (ratio > 0 && ri.has_height ? ri.height * ratio : 300);
            h = ri.has_height ? ri.height : (ratio > 0 ? w / ratio : 150);
        }
        double mx, mn;
        bool w_clamped = false;
        if (eval_math(st.get(P::MaxWidth), cbw, mx) && !std::isnan(mx)) { mx = std::max(0.0, border_box ? mx - pb_w : mx); if (w > mx) { w = mx; w_clamped = true; } }
        if (eval_math(st.get(P::MinWidth), cbw, mn) && !std::isnan(mn)) { mn = std::max(0.0, border_box ? mn - pb_w : mn); if (w < mn) { w = mn; w_clamped = true; } }
        if (w_clamped && !has_h && ratio > 0) h = w / ratio;
        if (eval_math(st.get(P::MaxHeight), cbh, mx) && !std::isnan(mx)) h = std::min(h, std::max(0.0, border_box ? mx - pb_v : mx));
        if (eval_math(st.get(P::MinHeight), cbh, mn) && !std::isnan(mn)) h = std::max(h, std::max(0.0, border_box ? mn - pb_v : mn));
    }

    /* ---- intrinsic sizes ---- */

    struct Intr { double min = 0, max = 0; };

    Intr inline_intrinsic(std::vector<Item> &items)
    {
        Intr r;
        double line = 0, word = 0, longest = 0;
        auto end_word = [&] { longest = std::max(longest, word); word = 0; };
        for (Item &i : items) {
            switch (i.kind) {
            case Item::Word: line += i.width; word += i.width; break;
            case Item::Space: line += i.width; end_word(); break;
            case Item::Open: case Item::Close: line += i.width; word += i.width; break;
            case Item::Atom: line += i.width; end_word(); longest = std::max(longest, i.min_w); break;
            case Item::Break: end_word(); r.max = std::max(r.max, line); line = 0; break;
            case Item::Float: line += i.width; longest = std::max(longest, i.min_w); break;
            }
        }
        end_word();
        r.max = std::max(r.max, line);
        r.min = longest;
        return r;
    }

    Intr nodes_intrinsic(const std::vector<ElementHandle> &nodes, ElementHandle el, const ComputedStyle &st)
    {
        Collect c;
        c.intrinsic = true;
        for (ElementHandle n : nodes) collect_node(c, n, el, st);
        return inline_intrinsic(c.items);
    }

    /* content-box min/max width of an element's contents */
    Intr intrinsic(ElementHandle el, const ComputedStyle &st)
    {
        if (pseudo_fill) { /* a generated box: just its text */
            Collect c;
            c.intrinsic = true;
            if (!pseudo_fill->empty()) add_text(c, *pseudo_fill, st, el);
            return inline_intrinsic(c.items);
        }
        Intr r;
        if (is_replaced(el)) {
            LayoutBox tmp;
            edges(st, 0, tmp);
            double w, h;
            replaced_dims(el, st, tmp, 0, kNaN, w, h);
            return { w, w };
        }
        if (is_table_box(st)) return table_intrinsic(el, st);
        if (is_grid(st)) return grid_intrinsic(el, st);
        if (is_flex(st)) {
            const Value &dir = st.get(P::FlexDirection);
            bool row = !(is_kw(dir, V::Column) || is_kw(dir, V::ColumnReverse));
            bool wrap = !is_kw(st.get(P::FlexWrap), V::Nowrap);
            double gap = 0;
            px_gap(st.get(P::ColumnGap), gap);
            int n = 0;
            std::vector<ElementHandle> text;
            auto add = [&](Intr i) {
                if (row) { r.max += i.max; r.min = wrap ? std::max(r.min, i.min) : r.min + i.min; }
                else { r.max = std::max(r.max, i.max); r.min = std::max(r.min, i.min); }
                n++;
            };
            each_node(el, [&](ElementHandle nd) {
                const ComputedStyle *cs = host.is_text(nd) ? nullptr : style_of(nd);
                if (cs) {
                    if (display_of(*cs) == Disp::None || out_of_flow(*cs)) return;
                    add(outer_intrinsic(nd, *cs));
                } else if (!all_space(host.text(nd))) {
                    add(nodes_intrinsic({ nd }, el, st));
                }
            });
            if (row && n > 1) { r.max += gap * (n - 1); if (!wrap) r.min += gap * (n - 1); }
            return r;
        }
        if (has_block_child(el)) {
            Collect run;
            run.intrinsic = true;
            auto flush = [&] {
                if (run.items.empty()) return;
                Intr i = inline_intrinsic(run.items);
                r.min = std::max(r.min, i.min); r.max = std::max(r.max, i.max);
                run = Collect();
                run.intrinsic = true;
            };
            /* floats sit beside what follows them until cleared: their widths add up */
            double fl_left = 0, fl_right = 0;
            auto pseudo_part = [&](StyledPseudo which) {
                const ComputedStyle *ps = pseudo_of(el, which);
                if (!ps) return;
                if (display_of(*ps) != Disp::Block) { generated(run, el, which); return; }
                flush();
                auto [mn, mx] = pseudo_intrinsic(el, which, *ps);
                r.min = std::max(r.min, mn); r.max = std::max(r.max, mx);
            };
            pseudo_part(StyledPseudo::Before);
            each_node(el, [&](ElementHandle n) {
                const ComputedStyle *cs = host.is_text(n) ? nullptr : style_of(n);
                if (cs && display_of(*cs) != Disp::None && !out_of_flow(*cs) && float_side(*cs)) {
                    flush();
                    const Value &cl = cs->get(P::Clear);
                    if (is_kw(cl, V::Both) || is_kw(cl, V::Left)) fl_left = 0;
                    if (is_kw(cl, V::Both) || is_kw(cl, V::Right)) fl_right = 0;
                    Intr i = outer_intrinsic(n, *cs);
                    (float_side(*cs) == 1 ? fl_left : fl_right) += i.max;
                    r.min = std::max(r.min, i.min); r.max = std::max(r.max, fl_left + fl_right);
                } else if (cs && display_of(*cs) == Disp::Block && !out_of_flow(*cs)) {
                    flush();
                    const Value &cl = cs->get(P::Clear);
                    if (is_kw(cl, V::Both) || is_kw(cl, V::Left)) fl_left = 0;
                    if (is_kw(cl, V::Both) || is_kw(cl, V::Right)) fl_right = 0;
                    Intr i = outer_intrinsic(n, *cs);
                    r.min = std::max(r.min, i.min); r.max = std::max(r.max, i.max + fl_left + fl_right);
                } else {
                    collect_node(run, n, el, st);
                }
            });
            pseudo_part(StyledPseudo::After);
            flush();
            return r;
        }
        Collect c;
        c.intrinsic = true;
        generated(c, el, StyledPseudo::Before);
        each_node(el, [&](ElementHandle n) { collect_node(c, n, el, st); });
        generated(c, el, StyledPseudo::After);
        return inline_intrinsic(c.items);
    }

    /* margin-box min/max widths of a child */
    Intr outer_intrinsic(ElementHandle el, const ComputedStyle &st)
    {
        LayoutBox tmp;
        edges(st, 0, tmp);
        double ml = px(st.get(P::MarginLeft), 0), mr = px(st.get(P::MarginRight), 0);
        double extra = ml + mr + tmp.padding.horizontal() + tmp.border_width.horizontal();
        double w;
        Intr in;
        const Value &wv = st.get(P::Width);
        bool border_box = is_kw(st.get(P::BoxSizing), V::BorderBox);
        if (eval_math(wv, kNaN, w) && !std::isnan(w)) {
            if (border_box) w -= tmp.padding.horizontal() + tmp.border_width.horizontal();
            in.min = in.max = std::max(0.0, w);
        } else {
            in = intrinsic(el, st);
        }
        double mx;
        if (eval_math(st.get(P::MaxWidth), kNaN, mx)) {
            if (border_box) mx -= tmp.padding.horizontal() + tmp.border_width.horizontal();
            in.max = std::min(in.max, mx); in.min = std::min(in.min, mx);
        }
        double mn;
        if (eval_math(st.get(P::MinWidth), kNaN, mn)) {
            if (border_box) mn -= tmp.padding.horizontal() + tmp.border_width.horizontal();
            in.max = std::max(in.max, mn); in.min = std::max(in.min, mn);
        }
        return { in.min + extra, in.max + extra };
    }

    /* ---- used width ---- */

    /* the content width and horizontal margins of a block-level box in a containing block of cbw */
    bool table_block_ = false;
    void used_width(const ComputedStyle &s, ElementHandle el, double cbw, LayoutBox &b, bool shrink_to_fit, double &content_w)
    {
        double pb = b.padding.horizontal() + b.border_width.horizontal();
        bool border_box = is_kw(s.get(P::BoxSizing), V::BorderBox);
        const Value &wv = s.get(P::Width);
        const Value &ml = s.get(P::MarginLeft), &mr = s.get(P::MarginRight);
        bool ml_auto = is_kw(ml, V::Auto), mr_auto = is_kw(mr, V::Auto);
        double mlv = ml_auto ? 0 : px(ml, cbw), mrv = mr_auto ? 0 : px(mr, cbw);

        auto adjust = [&](double w) { return std::max(0.0, border_box ? w - pb : w); };
        double w = kNaN;
        bool have = false;
        if (is_kw(wv, V::MinContent) || is_kw(wv, V::MaxContent) || is_kw(wv, V::FitContent)) {
            Intr in = intrinsic(el, s);
            double avail = std::max(0.0, cbw - mlv - mrv - pb);
            w = is_kw(wv, V::MinContent) ? in.min : is_kw(wv, V::MaxContent) ? in.max : std::min(std::max(in.min, avail), in.max);
            have = true;
        } else if (wv.kind == ValueKind::Function && wv.id == V::FitContent && !wv.items.empty()) {
            Intr in = intrinsic(el, s);
            double lim = 0;
            eval_math(wv.items[0], cbw, lim);
            w = std::min(in.max, std::max(in.min, adjust(lim + (border_box ? 0 : 0))));
            have = true;
        } else if (eval_math(wv, cbw, w)) {
            w = adjust(w);
            have = true;
        }
        if (!have && shrink_to_fit) {
            Intr in = intrinsic(el, s);
            double avail = std::max(0.0, cbw - mlv - mrv - pb);
            w = std::min(std::max(in.min, avail), in.max);
            have = true;
        }
        auto clamp = [&](double x) {
            double mx, mn;
            if (eval_math(s.get(P::MaxWidth), cbw, mx)) x = std::min(x, adjust(mx));
            if (eval_math(s.get(P::MinWidth), cbw, mn)) x = std::max(x, adjust(mn));
            return x;
        };
        if (!have) {
            w = clamp(std::max(0.0, cbw - mlv - mrv - pb));
            if (!ml_auto && !mr_auto) { b.margin.left = mlv; b.margin.right = mrv; content_w = w; return; }
            have = true; /* clamped: fall through to margin distribution */
        } else {
            w = clamp(w);
        }
        content_w = w;
        if (shrink_to_fit && !table_block_) { b.margin.left = mlv; b.margin.right = mrv; return; } /* inline-blocks: auto margins are 0 */
        double rest = cbw - (w + pb) - mlv - mrv;
        if (ml_auto && mr_auto) { b.margin.left = mlv + std::max(0.0, rest) / 2; b.margin.right = mrv + std::max(0.0, rest) / 2; }
        else if (ml_auto) { b.margin.left = std::max(0.0, rest) + mlv; b.margin.right = mrv; }
        else if (mr_auto) { b.margin.left = mlv; b.margin.right = std::max(0.0, rest) + mrv; }
        else { b.margin.left = mlv; b.margin.right = mrv + rest; } /* over-constrained: margin-right takes the difference (ltr) */
    }

    static bool all_space(std::string_view t)
    {
        for (char c : t)
            if (!(c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f')) return false;
        return true;
    }
    static bool px_gap(const Value &v, double &out)
    {
        if (v.kind == ValueKind::Keyword) { out = 0; return true; } /* normal */
        return eval_math(v, kNaN, out) && !std::isnan(out);
    }

    /* ---- blocks ---- */

    /* ---- floats ---- */
    struct FloatBox {
        Rect mb;
        bool left;
        std::shared_ptr<const ClipShape> shape; /* shape-outside: what lines wrap around instead of mb */
        double shape_margin = 0;
        /* shape-outside: <image>: per pixel row of the image laid over the content box, the x range where its
           alpha passes shape-image-threshold (lo > hi: none) */
        struct ImageRows { Rect box; std::vector<std::pair<double, double>> rows; };
        std::shared_ptr<const ImageRows> image;
    };
    /* the horizontal extent of an image shape within the band [y1, y2] */
    static bool image_extent(const FloatBox::ImageRows &im, double y1, double y2, double &lo, double &hi)
    {
        if (im.rows.empty() || y2 <= im.box.y || y1 >= im.box.bottom()) return false;
        double rh = im.box.h / double(im.rows.size());
        size_t r0 = size_t(std::max(0.0, std::floor((y1 - im.box.y) / rh)));
        size_t r1 = std::min(im.rows.size(), size_t(std::max(0.0, std::ceil((y2 - im.box.y) / rh))));
        lo = kInf; hi = -kInf;
        for (size_t r = r0; r < r1; r++)
            if (im.rows[r].first <= im.rows[r].second) { lo = std::min(lo, im.rows[r].first); hi = std::max(hi, im.rows[r].second); }
        return lo <= hi;
    }
    /* builds an image shape from the host's alpha channel, the image stretched over the float's content box */
    std::shared_ptr<const FloatBox::ImageRows> image_shape(const LayoutBox &box, const Value &so, const ComputedStyle &cs) const
    {
        const Value *url = &so;
        if (so.kind == ValueKind::List || so.kind == ValueKind::CommaList)
            for (const Value &i : so.items) if (i.kind == ValueKind::Url) url = &i;
        if (url->kind != ValueKind::Url) return nullptr;
        int w = 0, h = 0;
        std::vector<uint8_t> alpha;
        if (!host.image_alpha(url->text, w, h, alpha) || w <= 0 || h <= 0 || alpha.size() < size_t(w) * size_t(h)) return nullptr;
        double threshold = 0;
        const Value &tv = cs.get(P::ShapeImageThreshold);
        if (tv.kind == ValueKind::Numeric) threshold = tv.unit == Unit::Percentage ? tv.number / 100 : tv.number;
        int cut = int(std::floor(std::clamp(threshold, 0.0, 1.0) * 255));
        auto im = std::make_shared<FloatBox::ImageRows>();
        im->box = box.content();
        double cw = im->box.w / double(w);
        for (int y = 0; y < h; y++) {
            int first = -1, last = -1;
            for (int x = 0; x < w; x++)
                if (alpha[size_t(y) * size_t(w) + size_t(x)] > cut) { if (first < 0) first = x; last = x; }
            if (first < 0) im->rows.push_back({ kInf, -kInf });
            else im->rows.push_back({ im->box.x + first * cw, im->box.x + (last + 1) * cw });
        }
        return im;
    }

    /* the horizontal extent [lo, hi] of a shape within the band [y1, y2]; false if they don't meet */
    static bool shape_extent(const ClipShape &sh, double y1, double y2, double &lo, double &hi)
    {
        switch (sh.kind) {
        case ClipShape::Kind::Inset: {
            const Rect &r = sh.rect;
            if (r.w <= 0 || r.h <= 0 || y2 <= r.y || y1 >= r.bottom()) return false;
            lo = r.x; hi = r.right();
            /* rounded corners: the widest point of the band's part of each corner ellipse */
            const CornerRadii &c = sh.radii;
            /* how far a corner's curve pulls the edge in, at the band's point nearest the straight part */
            auto corner_inset = [&](double rx, double ry, bool top) {
                if (rx <= 0 || ry <= 0) return 0.0;
                double cy = top ? r.y + ry : r.bottom() - ry;
                double dy = top ? cy - y2 : y1 - cy;
                if (dy <= 0) return 0.0;
                double d = std::min(1.0, dy / ry);
                return rx * (1 - std::sqrt(1 - d * d));
            };
            lo += std::min(corner_inset(c.tl_x, c.tl_y, true), corner_inset(c.bl_x, c.bl_y, false));
            hi -= std::min(corner_inset(c.tr_x, c.tr_y, true), corner_inset(c.br_x, c.br_y, false));
            return hi > lo;
        }
        case ClipShape::Kind::Ellipse: {
            if (sh.rx <= 0 || sh.ry <= 0 || y2 <= sh.cy - sh.ry || y1 >= sh.cy + sh.ry) return false;
            double dy = (y1 <= sh.cy && y2 >= sh.cy) ? 0 : std::min(std::fabs(y1 - sh.cy), std::fabs(y2 - sh.cy));
            double d = std::min(1.0, dy / sh.ry);
            double half = sh.rx * std::sqrt(1 - d * d);
            lo = sh.cx - half; hi = sh.cx + half;
            return true;
        }
        case ClipShape::Kind::Polygon: {
            bool any = false;
            lo = kInf; hi = -kInf;
            auto take = [&](double x) { lo = std::min(lo, x); hi = std::max(hi, x); any = true; };
            size_t n = sh.points.size();
            for (size_t i = 0; i < n; i++) {
                auto [ax, ay] = sh.points[i];
                auto [bx, by] = sh.points[(i + 1) % n];
                if (ay >= y1 && ay <= y2) take(ax);
                /* where the edge crosses the band's top and bottom */
                for (double yy : { y1, y2 })
                    if ((ay - yy) * (by - yy) < 0) take(ax + (bx - ax) * (yy - ay) / (by - ay));
            }
            return any && hi >= lo;
        }
        }
        return false;
    }
    std::vector<FloatBox> floats; /* of the current block formatting context, in absolute coordinates */

    /* the room beside the floats over [y, y + h]; with `shapes`, floats with shape-outside exclude their
       shape (plus shape-margin) instead of their margin box: that is what line boxes wrap around */
    void fit(double y, double h, double lo, double hi, double &L, double &R, bool shapes = false) const
    {
        L = lo; R = hi;
        double y2 = y + std::max(h, 0.01);
        for (const FloatBox &f : floats) {
            if (!(f.mb.y < y2 && f.mb.bottom() > y)) continue;
            if (shapes && (f.shape || f.image)) {
                double a, b, m = f.shape_margin;
                if (f.image ? !image_extent(*f.image, y - m, y2 + m, a, b) : !shape_extent(*f.shape, y - m, y2 + m, a, b)) continue;
                /* the exclusion never reaches past the float's margin box */
                if (f.left) L = std::max(L, std::min(b + m, f.mb.right()));
                else R = std::min(R, std::max(a - m, f.mb.x));
                continue;
            }
            if (f.left) L = std::max(L, f.mb.right());
            else R = std::min(R, f.mb.x);
        }
    }

    /* the lowest bottom edge among floats ending below y, or y if none */
    double next_float_bottom(double y) const
    {
        double nb = kInf;
        for (const FloatBox &f : floats)
            if (f.mb.bottom() > y) nb = std::min(nb, f.mb.bottom());
        return nb == kInf ? y : nb;
    }

    double clear_bottom(const ComputedStyle &s) const
    {
        const Value &c = s.get(P::Clear);
        if (c.kind != ValueKind::Keyword || floats.empty()) return 0;
        bool rtl = is_kw(s.get(P::Direction), V::Rtl);
        bool l = c.id == V::Left || c.id == V::Both || (c.id == V::InlineStart && !rtl) || (c.id == V::InlineEnd && rtl);
        bool r = c.id == V::Right || c.id == V::Both || (c.id == V::InlineStart && rtl) || (c.id == V::InlineEnd && !rtl);
        double bottom = 0;
        for (const FloatBox &f : floats)
            if ((f.left && l) || (!f.left && r)) bottom = std::max(bottom, f.mb.bottom());
        return bottom;
    }

    void place_float(LayoutBox &owner, ElementHandle n, const ComputedStyle &cs, double cx, double cw, double y)
    {
        auto box = std::make_unique<LayoutBox>();
        std::vector<Deco> saved;
        saved.swap(deco_stack);
        layout_atom(*box, n, cs, cw);
        deco_stack.swap(saved);
        Rect mb = box->margin_box();
        bool left = float_side(cs) == 1;
        y = std::max(y, clear_bottom(cs));
        for (const FloatBox &f : floats) y = std::max(y, f.mb.y); /* never above an earlier float */
        double L = cx, R = cx + cw;
        for (int guard = 0; guard < 10000; guard++) {
            fit(y, mb.h, cx, cx + cw, L, R);
            bool narrowed = L > cx + 1e-9 || R < cx + cw - 1e-9;
            if (R - L >= mb.w - 0.001 || !narrowed) break;
            double nb = kInf, y2 = y + std::max(mb.h, 0.01);
            for (const FloatBox &f : floats)
                if (f.mb.y < y2 && f.mb.bottom() > y) nb = std::min(nb, f.mb.bottom());
            if (nb == kInf || nb <= y) break;
            y = nb;
        }
        double x = left ? L : R - mb.w;
        translate(*box, x - mb.x, y - mb.y);
        FloatBox fb { { x, y, mb.w, mb.h }, left, nullptr, 0, nullptr };
        const Value &so = cs.get(P::ShapeOutside);
        if (!is_kw(so, V::None)) {
            fb.image = image_shape(*box, so, cs);
            if (!fb.image) fb.shape = shape_of(*box, so, true);
            if (fb.shape || fb.image) fb.shape_margin = std::max(0.0, px(cs.get(P::ShapeMargin), cw));
        }
        floats.push_back(std::move(fb));
        owner.floats.push_back(box.get());
        owner.atoms.push_back(std::move(box));
    }

    /* a block box that establishes a formatting context must not overlap the margin boxes of floats in
       its parent's context (css2 9.5): it is laid out in the band beside them, narrowed if its width is
       auto, and moved below floats until it fits */
    std::unique_ptr<LayoutBox> bfc_beside_floats(ElementHandle n, const ComputedStyle &cs, double cw, double cbh, double cx, Flow &flow)
    {
        Flow saved = flow;
        size_t abs_n = abs_stack.empty() ? 0 : abs_stack.back()->size(), fixed_n = fixed_list.size();
        Acc probe = flow.acc;
        probe.add(px(cs.get(P::MarginTop), cw));
        double y = flow.cursor + probe.value(), h = 0;
        std::unique_ptr<LayoutBox> child;
        for (int guard = 0; guard < 64; guard++) {
            double L, R;
            fit(y, h, cx, cx + cw, L, R);
            child = std::make_unique<LayoutBox>();
            block(*child, n, cs, R - L, cbh, L, flow, true, false, false);
            const Rect r = child->border;
            double L2, R2;
            fit(r.y, r.h, cx, cx + cw, L2, R2);
            bool fits = r.x >= L2 - 0.001 && r.right() <= R2 + 0.001;
            bool narrowed = L2 > cx + 1e-9 || R2 < cx + cw - 1e-9;
            if (fits || !narrowed) return child;
            /* undo the attempt */
            flow = saved;
            if (!abs_stack.empty()) abs_stack.back()->resize(abs_n);
            fixed_list.resize(fixed_n);
            if (r.w <= R2 - L2 + 0.001 && r.h > h + 1e-9) { y = r.y; h = r.h; continue; } /* taller than guessed: same place, narrower band */
            double nb = kInf, y2 = r.y + std::max(r.h, 0.01);
            for (const FloatBox &f : floats)
                if (f.mb.y < y2 && f.mb.bottom() > r.y) nb = std::min(nb, f.mb.bottom());
            if (nb == kInf) break;
            /* clearance: start the box's margin below the float */
            flow.resolve();
            flow.cursor = std::max(flow.cursor, nb);
            saved = flow;
            y = nb + px(cs.get(P::MarginTop), cw);
            h = 0;
        }
        /* no place found: lay it out over the floats as before */
        child = std::make_unique<LayoutBox>();
        block(*child, n, cs, cw, cbh, cx, flow, true, false, false);
        return child;
    }

    void layout_atom(LayoutBox &b, ElementHandle el, const ComputedStyle &s, double avail)
    {
        b.node = el; b.style = &s; b.inline_block = true;
        Flow f;
        block(b, el, s, std::max(0.0, avail), kNaN, 0, f, true, true, false);
        /* sit at the origin; the line moves it */
    }

    /* ---- positioned boxes ---- */
    struct AbsPending {
        ElementHandle el;
        const ComputedStyle *st;
        double sx, sy; /* the static position: where the box would have been in flow */
    };
    std::vector<std::vector<AbsPending> *> abs_stack;
    std::vector<AbsPending> fixed_list;

    /* text-decoration propagates to in-flow descendants, not into atomic inlines */
    struct Deco { uint8_t mask; const ComputedStyle *style; };
    std::vector<Deco> deco_stack;
    void push_deco(const ComputedStyle &s)
    {
        uint8_t m = decoration_mask(s);
        if (!m) { deco_stack.push_back(deco_stack.empty() ? Deco{ 0, nullptr } : deco_stack.back()); return; }
        uint8_t all = static_cast<uint8_t>(m | (deco_stack.empty() ? 0 : deco_stack.back().mask));
        deco_stack.push_back({ all, &s });
    }
    void pop_deco() { deco_stack.pop_back(); }
    std::vector<double> shift_stack;
    void stamp(Item &it) const
    {
        if (!deco_stack.empty()) { it.deco = deco_stack.back().mask; it.deco_style = deco_stack.back().style; }
        if (!shift_stack.empty()) it.shift = shift_stack.back();
        if (!group_stack.empty()) it.group = group_stack.back();
    }
    /* vertical-align: top (1) and bottom (2) align a subtree to the line box rather than the baseline */
    std::vector<uint8_t> va_modes{ 0 };
    std::vector<uint32_t> group_stack;
    static uint8_t line_relative(const ComputedStyle &cs)
    {
        const Value &v = cs.get(P::VerticalAlign);
        return is_kw(v, V::Top) ? 1 : is_kw(v, V::Bottom) ? 2 : 0;
    }
    uint32_t new_group(uint8_t mode)
    {
        va_modes.push_back(mode);
        return static_cast<uint32_t>(va_modes.size() - 1);
    }
    /* the baseline shift (px, up) an element's own vertical-align gives its box */
    double own_shift(const ComputedStyle &cs, const ComputedStyle &parent, bool atom = false)
    {
        const Value &v = cs.get(P::VerticalAlign);
        double f = parent.font_px();
        if (v.kind == ValueKind::Numeric) {
            if (v.unit == Unit::Percentage) return v.number / 100 * line_height_px(cs, metrics(cs));
            return v.number;
        }
        if (v.kind != ValueKind::Keyword) return 0;
        switch (v.id) {
        case V::Sub: return -(f / 5 + 1);
        case V::Super: return f / 3 + 1;
        case V::Middle: { FontMetrics m = metrics(cs); return 0.25 * f - (m.ascent - m.descent) / 2; }
        case V::TextTop:
        case V::TextBottom: {
            if (atom) return 0; /* settled once the atom is laid out */
            FontMetrics m = metrics(cs), pm = metrics(parent);
            double half = (line_height_px(cs, m) - (m.ascent + m.descent)) / 2;
            return v.id == V::TextTop ? pm.ascent - (m.ascent + half) : (m.descent + half) - pm.descent;
        }
        default: return 0;
        }
    }
    double static_x = 0, static_y = 0; /* for out-of-flow boxes met inside inline content */

    void add_abs(ElementHandle n, const ComputedStyle &cs, double sx, double sy)
    {
        if (is_fixed(cs)) fixed_list.push_back({ n, &cs, sx, sy });
        else if (!abs_stack.empty()) abs_stack.back()->push_back({ n, &cs, sx, sy });
    }

    static bool offset(const Value &v, double base, double &out)
    {
        if (is_kw(v, V::Auto)) return false;
        return eval_math(v, base, out) && !std::isnan(out);
    }

    /* lays out an absolutely positioned box in the containing block `cb` (a padding box) */
    void layout_abs(LayoutBox &owner, const AbsPending &p, const Rect &cb)
    {
        const ComputedStyle &st = *p.st;
        auto box = std::make_unique<LayoutBox>();
        edges(st, cb.w, *box);
        double pb_w = box->padding.horizontal() + box->border_width.horizontal();
        double pb_v = box->padding.vertical() + box->border_width.vertical();
        bool border_box = is_kw(st.get(P::BoxSizing), V::BorderBox);
        auto to_content = [&](double v, double pb) { return std::max(0.0, border_box ? v - pb : v); };

        double l = 0, r = 0, t = 0, b = 0;
        bool has_l = offset(st.get(P::Left), cb.w, l), has_r = offset(st.get(P::Right), cb.w, r);
        bool has_t = offset(st.get(P::Top), cb.h, t), has_b = offset(st.get(P::Bottom), cb.h, b);
        const Value &mlv = st.get(P::MarginLeft), &mrv = st.get(P::MarginRight);
        bool ml_auto = is_kw(mlv, V::Auto), mr_auto = is_kw(mrv, V::Auto);
        double ml = ml_auto ? 0 : px(mlv, cb.w), mr = mr_auto ? 0 : px(mrv, cb.w);

        /* width */
        double content_w, v;
        bool w_given = false;
        if (eval_math(st.get(P::Width), cb.w, v) && !std::isnan(v)) { content_w = to_content(v, pb_w); w_given = true; }
        else if (has_l && has_r) content_w = std::max(0.0, cb.w - l - r - ml - mr - pb_w);
        else {
            Intr in = intrinsic(p.el, st);
            double avail = std::max(0.0, cb.w - (has_l ? l : 0) - (has_r ? r : 0) - ml - mr - pb_w);
            content_w = std::min(std::max(in.min, avail), in.max);
        }
        {
            double mx, mn;
            if (eval_math(st.get(P::MaxWidth), cb.w, mx) && !std::isnan(mx)) content_w = std::min(content_w, to_content(mx, pb_w));
            if (eval_math(st.get(P::MinWidth), cb.w, mn) && !std::isnan(mn)) content_w = std::max(content_w, to_content(mn, pb_w));
        }
        if (has_l && has_r && (w_given || true) && (ml_auto || mr_auto)) {
            double rest = std::max(0.0, cb.w - l - r - content_w - pb_w - ml - mr);
            if (ml_auto && mr_auto) { ml = rest / 2; mr = rest / 2; }
            else if (ml_auto) ml = rest;
            else mr = rest;
        }
        box->margin.left = ml; box->margin.right = mr;

        /* height: stretched between top and bottom when auto */
        Force f;
        f.w = content_w + pb_w;
        bool h_given = eval_math(st.get(P::Height), cb.h, v) && !std::isnan(v);
        if (h_given) f.h = to_content(v, pb_v) + pb_v;
        else if (has_t && has_b) {
            double mt = px(st.get(P::MarginTop), cb.w), mb = px(st.get(P::MarginBottom), cb.w);
            f.h = std::max(0.0, cb.h - t - b - mt - mb);
        }
        Flow flow;
        std::vector<Deco> saved;
        saved.swap(deco_stack); /* out-of-flow boxes don't take their ancestors' decorations */
        block(*box, p.el, st, cb.w, cb.h, 0, flow, true, false, false, &f);
        deco_stack.swap(saved);

        double x = has_l ? cb.x + l + box->margin.left
                         : has_r ? cb.x + cb.w - r - box->margin.right - box->border.w
                                 : p.sx + box->margin.left;
        double y = has_t ? cb.y + t + box->margin.top
                         : has_b ? cb.y + cb.h - b - box->margin.bottom - box->border.h
                                 : p.sy + box->margin.top;
        translate(*box, x - box->border.x, y - box->border.y);
        owner.children.push_back(std::move(box));
    }

    void flush_abs(LayoutBox &owner, std::vector<AbsPending> &list, const Rect &cb)
    {
        for (size_t i = 0; i < list.size(); i++) /* layout may not add to this list, but index anyway */
            layout_abs(owner, list[i], cb);
        list.clear();
    }

    struct ChildBlock { ElementHandle el; const ComputedStyle *style; };

    /* Lays out `b` (an element's box, or an anonymous one when el is null) with its border box's
       left margin edge at x. cbh is the containing block's height, NaN when it depends on content. */
    /* paged media: an element on a named page whose area has another width is laid out at that width (its
       containing block grows or shrinks by the difference, so the insets around it stay) */
    std::function<double(std::string_view)> page_width;
    double page_w_cur = 0;
    struct PageWidth {
        Layouter &L;
        double saved;
        PageWidth(Layouter &l, const ComputedStyle *s, double &cbw) : L(l), saved(l.page_w_cur)
        {
            if (!s || !L.page_width) return;
            const Value &pv = s->get(P::Page);
            if (pv.kind != ValueKind::CustomIdent) return;
            double w = L.page_width(pv.text);
            if (std::fabs(w - L.page_w_cur) < 1e-9) return;
            cbw = std::max(0.0, cbw + (w - L.page_w_cur));
            L.page_w_cur = w;
        }
        ~PageWidth() { L.page_w_cur = saved; }
    };

    void block(LayoutBox &b, ElementHandle el, const ComputedStyle &s, double cbw, double cbh, double x, Flow &flow,
               bool bfc, bool shrink_to_fit, bool anonymous, const Force *force = nullptr,
               const std::vector<ElementHandle> *nodes = nullptr)
    {
        PageWidth page_scope(*this, anonymous || !el || pseudo_fill ? nullptr : &s, cbw);
        if (!anonymous && el && !pseudo_fill && vertical_mode(s) && !is_replaced(el)) {
            vertical_block(b, el, s, cbw, cbh, x, flow, shrink_to_fit, force);
            return;
        }
        b.node = anonymous ? nullptr : el; b.style = &s; b.anonymous = anonymous;
        double content_w;
        Force repl_force;
        bool repl = !anonymous && el && is_replaced(el);
        if (anonymous) {
            content_w = force && !std::isnan(force->w) ? force->w : cbw;
        } else if (repl && !(force && !std::isnan(force->w))) {
            edges(s, cbw, b);
            double rw, rh;
            replaced_dims(el, s, b, cbw, cbh, rw, rh);
            content_w = rw;
            (void)rh;
            /* margins: auto ones centre a block-level replaced element */
            const Value &ml = s.get(P::MarginLeft), &mr = s.get(P::MarginRight);
            bool ml_auto = is_kw(ml, V::Auto), mr_auto = is_kw(mr, V::Auto);
            double mlv = ml_auto ? 0 : px(ml, cbw), mrv = mr_auto ? 0 : px(mr, cbw);
            double pbw = b.padding.horizontal() + b.border_width.horizontal();
            double rest = cbw - (content_w + pbw) - mlv - mrv;
            if (shrink_to_fit) { b.margin.left = mlv; b.margin.right = mrv; }
            else if (ml_auto && mr_auto) { b.margin.left = mlv + std::max(0.0, rest) / 2; b.margin.right = mrv + std::max(0.0, rest) / 2; }
            else if (ml_auto) { b.margin.left = mlv + std::max(0.0, rest); b.margin.right = mrv; }
            else if (mr_auto) { b.margin.left = mlv; b.margin.right = mrv + std::max(0.0, rest); }
            else { b.margin.left = mlv; b.margin.right = mrv + rest; }
        } else {
            edges(s, cbw, b);
            if (force && !std::isnan(force->w))
                content_w = std::max(0.0, force->w - (b.padding.horizontal() + b.border_width.horizontal()));
            else if (is_table_box(s)) {
                table_block_ = !shrink_to_fit; /* a block-level table is as narrow as its content but centres on auto margins */
                used_width(s, el, cbw, b, true, content_w);
                table_block_ = false;
            } else
                used_width(s, el, cbw, b, shrink_to_fit, content_w);
        }
        if (repl && !(force && !std::isnan(force->h))) {
            /* the height from the replaced element's own size and ratio, at the width we got */
            double rw, rh, v;
            replaced_dims(el, s, b, cbw, cbh, rw, rh);
            bool h_auto = !(eval_math(s.get(P::Height), cbh, v) && !std::isnan(v));
            double h = rh;
            if (h_auto && rw > 0 && std::fabs(content_w - rw) > 1e-9) h = rh * content_w / rw;
            repl_force.h = h + b.padding.vertical() + b.border_width.vertical();
            force = &repl_force;
        }
        double pb_h = b.padding.horizontal() + b.border_width.horizontal();
        b.border.x = x + b.margin.left;
        b.border.w = content_w + pb_h;

        /* the height we know before the contents */
        double explicit_h = kNaN;
        bool border_box = is_kw(s.get(P::BoxSizing), V::BorderBox);
        double pb_v = b.padding.vertical() + b.border_width.vertical();
        if (!anonymous) {
            double h;
            if (eval_math(s.get(P::Height), cbh, h) && !std::isnan(h)) explicit_h = std::max(0.0, border_box ? h - pb_v : h);
        }
        if (force && !std::isnan(force->h)) explicit_h = std::max(0.0, force->h - pb_v);
        else if (!anonymous && !repl && std::isnan(explicit_h)) {
            double r = aspect_of(s);
            if (r > 0) explicit_h = std::max(0.0, border_box ? (content_w + pb_h) / r - pb_v : content_w / r);
        }
        double min_h = 0, max_h = kInf;
        if (!anonymous) {
            double v;
            if (eval_math(s.get(P::MinHeight), cbh, v) && !std::isnan(v)) min_h = std::max(0.0, border_box ? v - pb_v : v);
            if (eval_math(s.get(P::MaxHeight), cbh, v) && !std::isnan(v)) max_h = std::max(0.0, border_box ? v - pb_v : v);
        }
        bool top_open = !bfc && b.border_width.top == 0 && b.padding.top == 0;
        bool bottom_open = !bfc && b.border_width.bottom == 0 && b.padding.bottom == 0 && std::isnan(explicit_h) && min_h == 0;

        if (!anonymous && !floats.empty()) {
            double cb = clear_bottom(s);
            if (cb > flow.cursor + flow.acc.value()) { flow.resolve(); flow.cursor = cb; }
        }
        std::vector<FloatBox> outer_floats;
        if (bfc) outer_floats.swap(floats);
        flow.acc.add(b.margin.top);
        if (top_open) {
            flow.pending.push_back(&b);
        } else {
            flow.resolve();
            b.border.y = flow.cursor;
            flow.cursor += b.border_width.top + b.padding.top;
        }

        if (!anonymous) push_deco(s);
        std::vector<AbsPending> my_abs;
        bool is_cb = !anonymous && creates_cb(s);
        if (is_cb) abs_stack.push_back(&my_abs);
        double content_x = b.border.x + b.border_width.left + b.padding.left;
        double child_cbh = std::isnan(explicit_h) ? kNaN : explicit_h;
        bool had_content = false;
        b.replaced = repl;
        if (repl) { /* its natural size, for object-fit when it is painted */
            ReplacedInfo ri;
            host.replaced_size(el, ri);
            double nw = ri.has_width ? ri.width : 0, nh = ri.has_height ? ri.height : 0;
            if (ri.ratio > 0 && nw > 0 && nh <= 0) nh = nw / ri.ratio;
            if (ri.ratio > 0 && nh > 0 && nw <= 0) nw = nh * ri.ratio;
            b.natural_w = nw; b.natural_h = nh;
        }
        static const std::vector<ElementHandle> kNoNodes;
        if (el && !repl) {
            if (anonymous && nodes) had_content = inline_content(b, el, s, content_x, content_w, flow, nodes);
            else if (pseudo_fill) had_content = inline_content(b, el, s, content_x, content_w, flow, &kNoNodes);
            else if (is_multicol(s) && !is_table_box(s)) had_content = multicol_children(b, el, s, content_x, content_w, child_cbh, flow, explicit_h);
            else if (is_table_box(s)) had_content = table_children(b, el, s, content_x, content_w, flow);
            else if (is_grid(s)) had_content = grid_children(b, el, s, content_x, content_w, child_cbh, flow);
            else if (is_flex(s)) had_content = flex_children(b, el, s, content_x, content_w, child_cbh, flow);
            else if (has_block_child(el)) had_content = block_children(b, el, s, content_x, content_w, child_cbh, flow);
            else had_content = inline_content(b, el, s, content_x, content_w, flow, nullptr);
        }
        (void)had_content;

        if (!anonymous) pop_deco();
        if (!anonymous && el && !in_pseudo_box && is_kw(s.get(P::Display), V::ListItem) && !is_kw(s.get(P::ListStylePosition), V::Inside)) {
            const ComputedStyle *mst = &s;
            std::string txt = marker_for(el, s, mst);
            double base;
            const ComputedStyle *fs = nullptr;
            ElementHandle fnode = nullptr;
            if (!txt.empty() && first_baseline(b, base, fs, fnode)) {
                b.has_marker = true;
                b.marker.text = txt;
                b.marker.style = mst;
                b.marker.node = el;
                b.marker.width = host.measure_text(txt, *mst);
                b.marker.x = content_x - b.marker.width;
                b.marker.baseline = base;
                FontMetrics fm = metrics(*mst);
                b.marker.ascent = fm.ascent; b.marker.descent = fm.descent;
            }
        }
        if (!bottom_open)
            flow.resolve();
        double content_top = b.border.y + b.border_width.top + b.padding.top;
        bool unresolved_empty = bottom_open && !flow.pending.empty() && flow.pending.back() == &b;
        double ch;
        if (!std::isnan(explicit_h)) ch = explicit_h;
        else if (unresolved_empty) ch = 0;
        else ch = std::max(0.0, flow.cursor - content_top);
        if (bfc) {
            if (std::isnan(explicit_h))
                for (const FloatBox &f : floats) ch = std::max(ch, f.mb.bottom() - content_top);
            floats.swap(outer_floats);
        }
        ch = std::max(min_h, std::min(ch, max_h));
        b.border.h = b.border_width.top + b.padding.top + ch + b.padding.bottom + b.border_width.bottom;
        if (!bottom_open) {
            flow.cursor = b.border.y + b.border.h;
        } else if (!unresolved_empty) {
            flow.cursor = std::max(flow.cursor, content_top + ch);
        }
        if (is_cb) {
            abs_stack.pop_back();
            if (!my_abs.empty()) {
                if (!flow.pending.empty()) flow.resolve(); /* the box's own position must be known */
                Rect pad { b.border.x + b.border_width.left, b.border.y + b.border_width.top,
                           b.border.w - b.border_width.horizontal(), b.border.h - b.border_width.vertical() };
                flush_abs(b, my_abs, pad);
            }
        }
        if (!anonymous && is_kw(s.get(P::Position), V::Sticky)) {
            double v;
            b.sticky.on = true;
            b.sticky.top = offset(s.get(P::Top), cbh, v) ? v : kNaN;
            b.sticky.bottom = offset(s.get(P::Bottom), cbh, v) ? v : kNaN;
            b.sticky.left = offset(s.get(P::Left), cbw, v) ? v : kNaN;
            b.sticky.right = offset(s.get(P::Right), cbw, v) ? v : kNaN;
        }
        if (!anonymous && is_kw(s.get(P::Position), V::Relative)) {
            double l, r, t, bt, dx = 0, dy = 0;
            bool hl = offset(s.get(P::Left), cbw, l), hr = offset(s.get(P::Right), cbw, r);
            bool ht = offset(s.get(P::Top), cbh, t), hb = offset(s.get(P::Bottom), cbh, bt);
            if (hl) dx = l; else if (hr) dx = -r;
            if (ht) dy = t; else if (hb) dy = -bt;
            if (dx != 0 || dy != 0) translate(b, dx, dy);
        }
        flow.acc.add(b.margin.bottom);
    }


    /* the list item's number among its list-item siblings (or its value / the list's start and reversed, as hosts give them) */
    long list_ordinal(ElementHandle el)
    {
        long n = 1;
        ElementHandle parent = host.parent(el);
        std::string_view v;
        long start = 1;
        bool reversed = false;
        if (parent) {
            if (host.attribute(parent, "reversed", v)) reversed = true;
            if (host.attribute(parent, "start", v)) start = std::atol(std::string(v).c_str());
            else if (reversed) {
                start = 0;
                for (ElementHandle k = host.first_child(parent); k; k = host.next_sibling(k)) {
                    const ComputedStyle *ks = style_of(k);
                    if (ks && is_kw(ks->get(P::Display), V::ListItem)) start++;
                }
            }
        }
        long step = reversed ? -1 : 1;
        long cur = start;
        for (ElementHandle p = host.previous_sibling(el); p; p = host.previous_sibling(p)) {
            const ComputedStyle *ps = style_of(p);
            if (ps && is_kw(ps->get(P::Display), V::ListItem)) n++;
        }
        cur = start + step * (n - 1);
        if (host.attribute(el, "value", v)) {
            /* an explicit value restarts the count for the items after it too: count from the nearest earlier one */
            cur = std::atol(std::string(v).c_str());
        } else {
            long steps = 0;
            for (ElementHandle p = host.previous_sibling(el); p; p = host.previous_sibling(p)) {
                const ComputedStyle *ps = style_of(p);
                if (!ps || !is_kw(ps->get(P::Display), V::ListItem)) continue;
                steps++;
                std::string_view pv;
                if (host.attribute(p, "value", pv)) { cur = std::atol(std::string(pv).c_str()) + step * steps; break; }
            }
        }
        return cur;
    }

    /* ---- multi-column ---- */
    static bool is_multicol(const ComputedStyle &s)
    {
        return s.get(P::ColumnCount).kind != ValueKind::Keyword || s.get(P::ColumnWidth).kind != ValueKind::Keyword;
    }

    struct ColUnit {
        LayoutBox *box; int line; double top, bottom;
        bool force = false; /* a forced break before it */
        bool keep = false;  /* a soft break before it would leave too few lines (orphans / widows) */
        /* paging only: */
        uint8_t side = 0;          /* a forced break asks for the next page to be 1 left, 2 right, 3 recto, 4 verso */
        bool attached = false;     /* an out-of-flow box: it moves with the unit before it and never breaks */
        std::string_view page = {}; /* the used page name */
        /* a line of an inline-block inside a line too tall for the fragmentainer: the unit of that outer line
           (which moves the whole inline-block) and the offset it was moved by */
        int parent = -1;
        double mdx = 0, mdy = 0;
    };
    /* a line taller than this (the fragmentainer, when known) may break inside its inline-blocks
       (css-break-3 4.1); their own lines then count for orphans and widows */
    double split_lines_taller_than = kInf;

    /* moves unit k to (dx, dy) from where layout put it */
    static void move_unit_at(std::vector<ColUnit> &us, size_t k, double dx, double dy)
    {
        ColUnit &u = us[k];
        double ax = dx, ay = dy;
        if (u.parent >= 0) { ax -= us[size_t(u.parent)].mdx; ay -= us[size_t(u.parent)].mdy; }
        move_unit(u, ax, ay);
        u.mdx = dx;
        u.mdy = dy;
    }

    /* pagination (layout_pages) reads page names and break sides off the units too */
    bool paging = false;
    std::vector<std::string_view> page_names;
    uint8_t pending_side = 0;
    static uint8_t break_side(const Value &v)
    {
        if (v.kind != ValueKind::Keyword) return 0;
        switch (v.id) {
        case V::Left: return 1;
        case V::Right: return 2;
        case V::Recto: return 3;
        case V::Verso: return 4;
        default: return 0;
        }
    }

    static bool forced_break(const Value &v)
    {
        return v.kind == ValueKind::Keyword && (v.id == V::Column || v.id == V::Page || v.id == V::Always || v.id == V::Left ||
                                                v.id == V::Right || v.id == V::Recto || v.id == V::Verso);
    }
    static bool avoid_break(const Value &v) { return is_kw(v, V::Avoid) || is_kw(v, V::AvoidColumn); }

    /* the pieces a column break may fall between: leaf boxes, or the lines of a multi-line one;
       break-before/after force a break, break-inside: avoid keeps a box whole */
    void col_units(LayoutBox &b, std::vector<ColUnit> &out, bool &pending)
    {
        const ComputedStyle *st = b.anonymous ? nullptr : b.style;
        if (paging && st && out_of_flow(*st)) {
            ColUnit u{ &b, -1, b.border.y, b.border.bottom() };
            u.attached = true;
            out.push_back(u);
            return;
        }
        if (paging) {
            std::string_view name = page_names.empty() ? std::string_view() : page_names.back();
            if (st) {
                const Value &pv = st->get(P::Page);
                if (pv.kind == ValueKind::CustomIdent) name = pv.text;
            }
            page_names.push_back(name);
        }
        auto note_break = [&](const Value &v) {
            if (!forced_break(v)) return;
            pending = true;
            if (uint8_t side = break_side(v)) pending_side = side;
        };
        if (st) note_break(st->get(P::BreakBefore));
        auto push = [&](ColUnit u) {
            u.force = pending;
            pending = false;
            if (paging) { u.side = pending_side; pending_side = 0; u.page = page_names.back(); }
            out.push_back(u);
        };
        if (st && avoid_break(st->get(P::BreakInside)) && (!b.children.empty() || b.lines.size() > 1)) {
            push({ &b, -1, b.border.y, b.border.bottom() });
        } else if (!b.children.empty()) {
            for (auto &c : b.children) col_units(*c, out, pending);
        } else if ((b.lines.size() > 1 || splits(b)) && b.floats.empty() && !b.has_marker && !b.replaced) {
            /* orphans: lines kept before a break; widows: lines kept after one */
            auto count = [](const LayoutBox &x, P p) {
                const Value &v = x.style ? x.style->get(p) : Value();
                return v.kind == ValueKind::Numeric ? std::max(1, int(v.number)) : 2;
            };
            int orphans = count(b, P::Orphans), widows = count(b, P::Widows), nl = int(b.lines.size());
            for (int i = 0; i < nl; i++) {
                const LineBox &line = b.lines[size_t(i)];
                ColUnit u{ &b, i, line.rect.y, line.rect.bottom() };
                u.keep = i > 0 && (i < orphans || nl - i < widows);
                LayoutBox *a = split_atom(line);
                if (!a) { push(u); continue; }
                /* the outer line goes with the inline-block's first line; its other lines follow on their own */
                u.bottom = a->lines[0].rect.bottom();
                push(u);
                int parent = int(out.size()) - 1;
                int ao = count(*a, P::Orphans), aw = count(*a, P::Widows), an = int(a->lines.size());
                for (int k = 1; k < an; k++) {
                    ColUnit su{ a, k, a->lines[size_t(k)].rect.y, a->lines[size_t(k)].rect.bottom() };
                    if (k == an - 1) su.bottom = std::max(su.bottom, line.rect.bottom());
                    su.keep = k < ao || an - k < aw;
                    su.parent = parent;
                    push(su);
                }
            }
        } else {
            push({ &b, -1, b.border.y, b.border.bottom() });
        }
        if (st) note_break(st->get(P::BreakAfter));
        if (paging) page_names.pop_back();
    }

    /* the inline-block a line too tall for the fragmentainer breaks inside: its tallest one of several lines */
    LayoutBox *split_atom(const LineBox &l) const
    {
        if (!(l.rect.h > split_lines_taller_than + 1e-9)) return nullptr;
        LayoutBox *best = nullptr;
        for (LayoutBox *a : l.atoms)
            if (a->lines.size() > 1 && a->children.empty() && a->floats.empty() && (!best || a->border.h > best->border.h)) best = a;
        return best;
    }
    bool splits(const LayoutBox &b) const
    {
        for (const LineBox &l : b.lines)
            if (split_atom(l)) return true;
        return false;
    }

    static void move_unit(ColUnit &u, double dx, double dy)
    {
        if (u.line < 0) { translate(*u.box, dx, dy); return; }
        if (u.line == 0) { u.box->border.x += dx; u.box->border.y += dy; }
        LineBox &l = u.box->lines[static_cast<size_t>(u.line)];
        l.rect.x += dx; l.rect.y += dy; l.baseline += dy;
        for (TextRun &r : l.runs) { r.x += dx; r.baseline += dy; }
        for (InlineFragment &f : l.inlines) { f.rect.x += dx; f.rect.y += dy; }
        for (LayoutBox *a : l.atoms) translate(*a, dx, dy);
    }

    /* the containers' own rects follow the columns their content landed in */
    static bool refit(LayoutBox &b, double colw, double &minx, double &miny, double &maxy)
    {
        bool any = false;
        double x0 = 1e30, y0 = 1e30, y1 = -1e30;
        for (auto &c : b.children) {
            double a, bb, cc;
            if (c->children.empty()) { a = c->border.x; bb = c->border.y; cc = c->border.bottom(); }
            else if (!refit(*c, colw, a, bb, cc)) continue;
            x0 = std::min(x0, a); y0 = std::min(y0, bb); y1 = std::max(y1, cc); any = true;
        }
        if (any) {
            /* a box whose children sit in several columns keeps the first column's part */
            if (y1 - y0 > 0) { b.border.y = std::min(b.border.y, y0); }
        }
        minx = x0; miny = y0; maxy = y1;
        return any;
    }

    /* children laid out by block_children: only these, when set (a multi-column segment) */
    const std::vector<ElementHandle> *block_subset = nullptr;
    /* in a column set cut by nested spanners: which children of a cut block belong to it */
    const std::unordered_map<ElementHandle, std::vector<ElementHandle>> *partial = nullptr;

    static bool is_spanner(const ComputedStyle &cs)
    {
        return is_kw(cs.get(P::ColumnSpan), V::All) && display_of(cs) == Disp::Block && !out_of_flow(cs) && !float_side(cs);
    }

    bool multicol_children(LayoutBox &b, ElementHandle el, const ComputedStyle &s, double cx, double cw, double, Flow &flow,
                           double explicit_h)
    {
        double gap = 0;
        const Value &gv = s.get(P::ColumnGap);
        if (gv.kind == ValueKind::Keyword) gap = s.font_px(); /* normal: 1em */
        else px_gap(gv, gap);
        const Value &cc = s.get(P::ColumnCount), &cwv = s.get(P::ColumnWidth);
        double want_w = 0, want_n = 0;
        if (cwv.kind != ValueKind::Keyword) eval_math(cwv, kNaN, want_w);
        if (cc.kind == ValueKind::Numeric) want_n = cc.number;
        int n;
        if (want_w > 0 && want_n > 0) n = static_cast<int>(std::min(want_n, std::floor((cw + gap) / (want_w + gap))));
        else if (want_w > 0) n = static_cast<int>(std::floor((cw + gap) / (want_w + gap)));
        else n = static_cast<int>(want_n);
        n = std::max(1, n);
        double colw = std::max(0.0, (cw - (n - 1) * gap) / n);

        /* column-span: all splits the content into column sets with the spanners between them. A spanner may sit
           deeper, in blocks that do not start a formatting context of their own: those blocks are cut, each piece
           holding the children on its side of the spanner (their borders and padding repeat on each piece). */
        struct Segment {
            ElementHandle spanner = nullptr;
            std::vector<ElementHandle> top;
            std::unordered_map<ElementHandle, std::vector<ElementHandle>> part;
        };
        std::function<bool(ElementHandle)> holds_spanner = [&](ElementHandle k) {
            if (host.is_text(k)) return false;
            const ComputedStyle *ks = style_of(k);
            if (!ks || display_of(*ks) != Disp::Block || out_of_flow(*ks) || float_side(*ks) || establishes_bfc(*ks)) return false;
            bool found = false;
            each_node(k, [&](ElementHandle c) {
                if (found || host.is_text(c)) return;
                const ComputedStyle *cs = style_of(c);
                if (cs && (is_spanner(*cs) || holds_spanner(c))) found = true;
            });
            return found;
        };
        std::vector<Segment> segs(1);
        std::vector<ElementHandle> path; /* the cut blocks around the current position */
        auto place = [&](ElementHandle node) {
            Segment &sg = segs.back();
            for (size_t d = 0; d <= path.size(); d++) {
                std::vector<ElementHandle> &list = d == 0 ? sg.top : sg.part[path[d - 1]];
                ElementHandle item = d < path.size() ? path[d] : node;
                if (d == path.size() || list.empty() || list.back() != item) list.push_back(item);
            }
        };
        std::function<void(ElementHandle)> walk = [&](ElementHandle parent) {
            each_node(parent, [&](ElementHandle k) {
                const ComputedStyle *ks = host.is_text(k) ? nullptr : style_of(k);
                if (ks && is_spanner(*ks)) {
                    Segment sp;
                    sp.spanner = k;
                    segs.push_back(std::move(sp));
                    segs.emplace_back();
                    return;
                }
                if (ks && holds_spanner(k)) {
                    path.push_back(k);
                    walk(k);
                    path.pop_back();
                    return;
                }
                place(k);
            });
        };
        walk(el);
        if (segs.size() == 1) return column_set(b, el, s, cx, cw, flow, explicit_h, n, colw, gap, nullptr);

        bool had = false;
        for (Segment &sg : segs) {
            if (sg.spanner) {
                auto child = std::make_unique<LayoutBox>();
                block(*child, sg.spanner, *style_of(sg.spanner), cw, kNaN, cx, flow, true, false, false);
                b.children.push_back(std::move(child));
                had = true;
                continue;
            }
            if (sg.top.empty()) continue;
            partial = &sg.part;
            had = column_set(b, el, s, cx, cw, flow, kNaN, n, colw, gap, &sg.top) || had;
            partial = nullptr;
        }
        flow.resolve();
        return had;
    }

    /* one set of columns: lay the content out at the column width, then deal the pieces into columns */
    bool column_set(LayoutBox &b, ElementHandle el, const ComputedStyle &s, double cx, double, Flow &flow, double explicit_h,
                    int n, double colw, double gap, const std::vector<ElementHandle> *subset)
    {
        flow.resolve();
        double top = flow.cursor;
        size_t first_child = b.children.size();
        bool had;
        if (subset || has_block_child(el)) {
            block_subset = subset;
            had = block_children(b, el, s, cx, colw, kNaN, flow);
        } else {
            had = inline_content(b, el, s, cx, colw, flow, nullptr);
        }
        flow.resolve();
        double total = flow.cursor - top;

        std::vector<ColUnit> units;
        bool pending = false;
        split_lines_taller_than = std::isnan(explicit_h) ? kInf : explicit_h;
        if (subset)
            for (size_t k = first_child; k < b.children.size(); k++) col_units(*b.children[k], units, pending);
        else
            col_units(b, units, pending);
        if (!units.empty()) units[0].force = false;
        if (units.empty() || n == 1) return had;
        double tallest = 0;
        for (const ColUnit &u : units) tallest = std::max(tallest, u.bottom - u.top);
        auto breaks_before = [&](const ColUnit &u, double start, double h) {
            return u.top > start + 1e-9 && (u.force || u.bottom - start > h + 1e-6);
        };
        /* where the columns start for a given height: greedy at unit boundaries; a soft break that orphans
           or widows forbid moves back to the nearest allowed one in the column, if there is one */
        std::vector<size_t> starts;
        int violations = 0; /* breaks the plan had to take against orphans / widows */
        auto plan = [&](double h) {
            starts.clear();
            violations = 0;
            size_t cs = 0;
            double start = units[0].top;
            for (size_t k = 1; k < units.size(); k++) {
                if (!breaks_before(units[k], start, h)) continue;
                size_t at = k;
                if (!units[k].force && units[k].keep)
                    for (size_t j = k - 1; j > cs; j--)
                        if (!units[j].keep && units[j].top > start + 1e-9) { at = j; break; }
                if (units[at].keep && !units[at].force) violations++;
                starts.push_back(at);
                cs = at;
                start = units[at].top;
                k = at;
            }
        };
        auto columns_for = [&](double h) {
            plan(h);
            return int(starts.size()) + 1;
        };
        double h;
        /* column-fill: balance (the initial value) balances a box with a height too, within that height */
        bool balance = !is_kw(s.get(P::ColumnFill), V::Auto);
        if (!std::isnan(explicit_h) && (!balance || columns_for(explicit_h) > n)) {
            h = explicit_h;
        } else {
            double lo = tallest, hi = std::max(total, tallest);
            if (!std::isnan(explicit_h)) { hi = std::min(hi, explicit_h); lo = std::min(lo, hi); }
            for (int i = 0; i < 40 && hi - lo > 0.01; i++) {
                double mid = (lo + hi) / 2;
                /* balancing: the shortest height that fits, and keeps orphans and widows if any height can */
                if (columns_for(mid) <= n && violations == 0) hi = mid; else lo = mid;
            }
            h = hi;
        }
        plan(h);
        double start = units[0].top;
        int col = 0;
        double col_h_used = 0;
        size_t next = 0;
        for (size_t k = 0; k < units.size(); k++) {
            ColUnit &u = units[k];
            if (next < starts.size() && starts[next] == k) { col++; start = u.top; next++; }
            double ut = u.top;
            double dx = col * (colw + gap);
            double dy = top - start;
            move_unit_at(units, k, dx, dy);
            col_h_used = std::max(col_h_used, ut + dy + (u.bottom - u.top) - top);
        }
        int used = col + 1;
        double minx, miny, maxy;
        if (subset)
            for (size_t k = first_child; k < b.children.size(); k++) refit(*b.children[k], colw, minx, miny, maxy);
        else
            refit(b, colw, minx, miny, maxy);
        flow.cursor = top + (std::isnan(explicit_h) ? std::max(h, col_h_used) : col_h_used);
        if (std::isnan(explicit_h)) flow.cursor = top + std::min(h, std::max(col_h_used, tallest));
        flow.cursor = std::max(flow.cursor, top + col_h_used);

        /* column rules */
        const Value &rs = s.get(P::ColumnRuleStyle);
        double rw = 0;
        if (rs.kind == ValueKind::Keyword && rs.id != V::None && rs.id != V::Hidden) px_gap(s.get(P::ColumnRuleWidth), rw);
        if (rw > 0) {
            double rh = flow.cursor - top;
            for (int i = 1; i < used; i++) {
                double x = cx + i * (colw + gap) - gap / 2 - rw / 2;
                b.column_rules.push_back({ x, top, rw, rh });
            }
        }
        return had;
    }

    /* block-level children, with anonymous boxes around the inline runs between them */
    /* generated content an anonymous run of inline content starts or ends with: the owner's inline ::before /
       ::after when it also has block children */
    ElementHandle run_before = nullptr, run_after = nullptr;
    bool in_pseudo_box = false;

    bool block_children(LayoutBox &b, ElementHandle el, const ComputedStyle &s, double cx, double cw, double cbh, Flow &flow)
    {
        std::vector<ElementHandle> run;
        bool any = false;
        const std::vector<ElementHandle> *subset = block_subset;
        if (!subset && partial)
            if (auto it = partial->find(el); it != partial->end()) subset = &it->second;
        /* ::before and ::after (not for a column set's slice of the children) */
        const ComputedStyle *pb = subset ? nullptr : pseudo_of(el, StyledPseudo::Before);
        const ComputedStyle *pa = subset ? nullptr : pseudo_of(el, StyledPseudo::After);
        bool before_inline = pb && display_of(*pb) != Disp::Block, after_inline = false;
        auto flush = [&] {
            bool visible = before_inline || after_inline;
            for (ElementHandle n : run) {
                if (!host.is_text(n)) { visible = true; break; }
                for (char c : host.text(n))
                    if (!(c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f')) { visible = true; break; }
                if (visible) break;
            }
            const Value &col = s.get(P::WhiteSpaceCollapse);
            if (is_kw(col, V::Preserve) || is_kw(col, V::PreserveBreaks) || is_kw(col, V::BreakSpaces)) visible = !run.empty();
            if (visible) {
                auto anon = std::make_unique<LayoutBox>();
                anon->style = &s;
                anon->anonymous = true;
                anon->border.x = cx;
                anon->border.w = cw;
                flow.pending.push_back(anon.get());
                if (before_inline) run_before = el;
                if (after_inline) run_after = el;
                before_inline = after_inline = false;
                inline_content(*anon, el, s, cx, cw, flow, &run);
                double top = anon->border.y;
                (void)top;
                anon->border.h = std::max(0.0, flow.cursor - anon->border.y);
                b.children.push_back(std::move(anon));
                any = true;
            }
            run.clear();
        };
        block_subset = nullptr; /* for this box only, not its children */
        auto pseudo_box = [&](StyledPseudo which, const ComputedStyle &ps) {
            bool saved = in_pseudo_box;
            in_pseudo_box = true;
            pseudo_block(b, el, which, ps, cx, cw, cbh, flow);
            in_pseudo_box = saved;
            any = true;
        };
        if (pb && !before_inline) pseudo_box(StyledPseudo::Before, *pb);
        auto visit = [&](auto &&f) {
            if (subset) for (ElementHandle n : *subset) f(n);
            else each_node(el, f);
        };
        visit([&](ElementHandle n) {
            const ComputedStyle *cs = host.is_text(n) ? nullptr : style_of(n);
            if (cs && display_of(*cs) != Disp::None && out_of_flow(*cs)) {
                add_abs(n, *cs, cx, flow.cursor + flow.acc.value());
            } else if (cs && vdepth > 0 && !vertical_mode(*vorig(cs)) && display_of(*cs) == Disp::Block && !out_of_flow(*cs) && !float_side(*cs)) {
                flush(); /* an orthogonal flow: a placeholder in the vertical box's flow */
                flow.resolve();
                auto ph = orthogonal_box(n, *cs);
                translate(*ph, cx, flow.cursor);
                flow.cursor += ph->border.h;
                b.children.push_back(std::move(ph));
                any = true;
            } else if (cs && display_of(*cs) == Disp::Block && !out_of_flow(*cs) && !float_side(*cs)) {
                flush();
                bool child_bfc = establishes_bfc(*cs);
                std::unique_ptr<LayoutBox> child;
                if (child_bfc && !floats.empty()) child = bfc_beside_floats(n, *cs, cw, cbh, cx, flow);
                else {
                    child = std::make_unique<LayoutBox>();
                    block(*child, n, *cs, cw, cbh, cx, flow, child_bfc, false, false);
                }
                b.children.push_back(std::move(child));
                any = true;
            } else if (!cs || (display_of(*cs) != Disp::None && !out_of_flow(*cs))) {
                run.push_back(n);
            }
        });
        if (pa && display_of(*pa) != Disp::Block) after_inline = true;
        flush();
        if (pa && display_of(*pa) == Disp::Block) pseudo_box(StyledPseudo::After, *pa);
        return any;
    }


    /* ---- tables (css 2.1 17, automatic layout; collapsed borders are approximated by spacing 0) ---- */

    struct TCell {
        ElementHandle el = nullptr;
        const ComputedStyle *st = nullptr;
        int row = 0, col = 0, rs = 1, cs = 1;
        double minw = 0, maxw = 0;
        std::unique_ptr<LayoutBox> box;
    };
    struct TRow {
        ElementHandle el = nullptr;
        const ComputedStyle *st = nullptr;
        ElementHandle group = nullptr;          /* the row group (thead, tbody, tfoot) it is in */
        const ComputedStyle *group_st = nullptr;
        std::vector<int> cells; /* indices of the cells that start here */
        double h = 0, y = 0;
    };
    struct Table {
        std::vector<TRow> rows;
        std::vector<TCell> cells;
        int ncols = 0;
        ElementHandle cap = nullptr;
        const ComputedStyle *cap_st = nullptr;
        std::vector<double> cmin, cmax, cw;
        std::vector<double> colw;       /* <col> widths in px, NaN where none */
        std::vector<double> firstw;     /* first-row cell widths per column (fixed layout), NaN where none */
        double sp_h = 0, sp_v = 0;
    };

    long span_attr(ElementHandle el, const char *name)
    {
        std::string_view v;
        if (!host.attribute(el, name, v)) return 1;
        long n = 0;
        for (char c : v) { if (c < '0' || c > '9') break; n = n * 10 + (c - '0'); if (n > 1000) return 1000; }
        return n < 1 ? 1 : n;
    }

    /* ---- collapsed borders (css 2.1 17.6.2): each shared edge takes the strongest of the borders that meet there,
       split in half between the two cells; the outer edges take the whole of it (the table has no border of its own) ---- */
    struct BorderCand {
        double w = 0;
        int rank = 0; /* line style strength; hidden wins everything */
        const ComputedStyle *st = nullptr;
        bool hidden = false, set = false;
        int side = 0;
    };

    static int style_rank(const Value &v)
    {
        if (v.kind != ValueKind::Keyword) return 0;
        switch (v.id) {
        case V::Double: return 8;
        case V::Solid: return 7;
        case V::Dashed: return 6;
        case V::Dotted: return 5;
        case V::Ridge: return 4;
        case V::Outset: return 3;
        case V::Groove: return 2;
        case V::Inset: return 1;
        default: return 0;
        }
    }

    BorderCand side_cand(const ComputedStyle &s, int side)
    {
        static const P widths[4] = { P::BorderTopWidth, P::BorderRightWidth, P::BorderBottomWidth, P::BorderLeftWidth };
        static const P styles[4] = { P::BorderTopStyle, P::BorderRightStyle, P::BorderBottomStyle, P::BorderLeftStyle };
        BorderCand c;
        c.st = &s;
        c.set = true;
        c.side = side;
        const Value &sty = s.get(styles[side]);
        if (is_kw(sty, V::Hidden)) { c.hidden = true; return c; }
        c.rank = style_rank(sty);
        c.w = c.rank ? std::max(0.0, px(s.get(widths[side]), 0)) : 0;
        return c;
    }

    /* the stronger of two candidates; `a` wins ties (it is above or to the left) */
    static const BorderCand &stronger(const BorderCand &a, const BorderCand &b)
    {
        if (!b.set) return a;
        if (!a.set) return b;
        if (a.hidden) return a;
        if (b.hidden) return b;
        if (b.w > a.w) return b;
        if (b.w < a.w) return a;
        return b.rank > a.rank ? b : a;
    }

    void collapse_borders(Table &tb, const ComputedStyle &ts, int nrows)
    {
        int ncols = tb.ncols;
        std::vector<std::vector<int>> grid(nrows, std::vector<int>(ncols, -1));
        for (size_t i = 0; i < tb.cells.size(); i++) {
            const TCell &c = tb.cells[i];
            for (int r = 0; r < c.rs; r++)
                for (int k = 0; k < c.cs; k++)
                    if (c.row + r < nrows && c.col + k < ncols) grid[c.row + r][c.col + k] = int(i);
        }
        auto cell_at = [&](int r, int c) -> int { return r < 0 || c < 0 || r >= nrows || c >= ncols ? -1 : grid[r][c]; };
        /* sides: 0 top, 1 right, 2 bottom, 3 left */
        for (size_t i = 0; i < tb.cells.size(); i++) {
            const TCell &c = tb.cells[i];
            CollapsedEdges ce;
            for (int side = 0; side < 4; side++) {
                BorderCand mine = side_cand(*c.st, side), other;
                bool outer = false;
                int n;
                switch (side) {
                case 0: n = cell_at(c.row - 1, c.col); break;
                case 1: n = cell_at(c.row, c.col + c.cs); break;
                case 2: n = cell_at(c.row + c.rs, c.col); break;
                default: n = cell_at(c.row, c.col - 1); break;
                }
                if (n >= 0) other = side_cand(*tb.cells[n].st, (side + 2) & 3);
                else { outer = true; other = side_cand(ts, side); }
                bool mine_first = side == 2 || side == 1 ? true : false; /* top/left neighbors come first */
                const BorderCand &win = side == 0 || side == 3 ? stronger(other, mine) : stronger(mine, other);
                (void)mine_first;
                double w = win.hidden ? 0 : win.w;
                ce.w[side] = outer ? w : w / 2;
                ce.src[side] = win.hidden ? nullptr : win.st;
                ce.side[side] = static_cast<unsigned char>(win.side);
                if (win.hidden || w == 0) ce.src[side] = nullptr;
            }
            collapsed_[c.st] = ce;
        }
    }

    void build_table(ElementHandle el, const ComputedStyle &ts, Table &tb, double base_w)
    {
        struct Src {
            ElementHandle el; const ComputedStyle *st; std::vector<ElementHandle> cells; bool implicit;
            ElementHandle group = nullptr; const ComputedStyle *group_st = nullptr;
        };
        ElementHandle cur_group = nullptr;
        const ComputedStyle *cur_group_st = nullptr;
        std::vector<Src> head, body, foot;
        auto is_d = [](const ComputedStyle *c, V id) { return c && is_kw(c->get(P::Display), id); };
        auto row_src = [&](ElementHandle n, const ComputedStyle *c, std::vector<Src> &into) {
            Src r { n, c, {}, false, cur_group, cur_group_st };
            each_node(n, [&](ElementHandle k) {
                if (host.is_text(k)) return;
                const ComputedStyle *kc = style_of(k);
                if (is_d(kc, V::TableCell)) r.cells.push_back(k);
            });
            into.push_back(std::move(r));
        };
        each_node(el, [&](ElementHandle n) {
            if (host.is_text(n)) return;
            const ComputedStyle *c = style_of(n);
            if (!c) return;
            if (is_d(c, V::TableCaption)) { if (!tb.cap) { tb.cap = n; tb.cap_st = c; } }
            else if (is_d(c, V::TableRow)) row_src(n, c, body);
            else if (is_d(c, V::TableRowGroup) || is_d(c, V::TableHeaderGroup) || is_d(c, V::TableFooterGroup)) {
                std::vector<Src> &into = is_d(c, V::TableHeaderGroup) ? head : is_d(c, V::TableFooterGroup) ? foot : body;
                cur_group = n; cur_group_st = c;
                each_node(n, [&](ElementHandle k) {
                    if (host.is_text(k)) return;
                    const ComputedStyle *kc = style_of(k);
                    if (is_d(kc, V::TableRow)) row_src(k, kc, into);
                    else if (is_d(kc, V::TableCell)) {
                        if (into.empty() || !into.back().implicit || into.back().group != n) into.push_back({ nullptr, nullptr, {}, true, n, c });
                        into.back().cells.push_back(k);
                    }
                });
                cur_group = nullptr; cur_group_st = nullptr;
            } else if (is_d(c, V::TableCell)) {
                if (body.empty() || !body.back().implicit) body.push_back({ nullptr, nullptr, {}, true });
                body.back().cells.push_back(n);
            }
        });
        std::vector<Src> all;
        for (auto *v : { &head, &body, &foot }) for (Src &r : *v) all.push_back(std::move(r));

        const Value &coll = ts.get(P::BorderCollapse);
        bool collapse = is_kw(coll, V::Collapse);
        tb.sp_h = collapse ? 0 : std::max(0.0, px(ts.get(P::WebkitBorderHorizontalSpacing), 0));
        tb.sp_v = collapse ? 0 : std::max(0.0, px(ts.get(P::WebkitBorderVerticalSpacing), 0));

        std::vector<std::vector<char>> occ(all.size());
        tb.rows.resize(all.size());
        for (size_t r = 0; r < all.size(); r++) {
            tb.rows[r].el = all[r].el; tb.rows[r].st = all[r].st;
            tb.rows[r].group = all[r].group; tb.rows[r].group_st = all[r].group_st;
            int col = 0;
            for (ElementHandle ce : all[r].cells) {
                const ComputedStyle *cst = style_of(ce);
                if (!cst) continue;
                TCell c;
                c.el = ce; c.st = cst; c.row = int(r);
                c.cs = int(span_attr(ce, "colspan"));
                c.rs = int(std::min<long>(span_attr(ce, "rowspan"), long(all.size() - r)));
                auto &o = occ[r];
                if (o.size() < size_t(col) + 1) o.resize(col + 1, 0);
                while (size_t(col) < o.size() && o[col]) col++;
                c.col = col;
                for (int rr = 0; rr < c.rs; rr++) {
                    auto &orow = occ[r + rr];
                    if (orow.size() < size_t(col + c.cs)) orow.resize(col + c.cs, 0);
                    for (int cc = 0; cc < c.cs; cc++) orow[col + cc] = 1;
                }
                col += c.cs;
                tb.ncols = std::max(tb.ncols, c.col + c.cs);

                LayoutBox tmp;
                edges(*cst, 0, tmp);
                double pb = tmp.padding.horizontal() + tmp.border_width.horizontal();
                Intr in = intrinsic(ce, *cst);
                c.minw = in.min + pb;
                c.maxw = in.max + pb;
                double w;
                if (eval_math(cst->get(P::Width), base_w, w) && !std::isnan(w)) {
                    double W = is_kw(cst->get(P::BoxSizing), V::BorderBox) ? w : w + pb;
                    c.maxw = std::max(c.minw, W);
                }
                tb.rows[r].cells.push_back(int(tb.cells.size()));
                tb.cells.push_back(std::move(c));
            }
        }
        if (collapse && !tb.cells.empty()) {
            collapse_borders(tb, ts, int(all.size()));
            for (TCell &c : tb.cells) {
                LayoutBox tmp;
                edges(*c.st, 0, tmp);
                double pb = tmp.padding.horizontal() + tmp.border_width.horizontal();
                Intr in = intrinsic(c.el, *c.st);
                c.minw = in.min + pb;
                c.maxw = in.max + pb;
                double w;
                if (eval_math(c.st->get(P::Width), base_w, w) && !std::isnan(w)) {
                    double W = is_kw(c.st->get(P::BoxSizing), V::BorderBox) ? w : w + pb;
                    c.maxw = std::max(c.minw, W);
                }
            }
        }
        tb.cmin.assign(tb.ncols, 0);
        tb.cmax.assign(tb.ncols, 0);
        for (TCell &c : tb.cells)
            if (c.cs == 1) {
                tb.cmin[c.col] = std::max(tb.cmin[c.col], c.minw);
                tb.cmax[c.col] = std::max(tb.cmax[c.col], c.maxw);
            }
        std::vector<int> order(tb.cells.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = int(i);
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return tb.cells[a].cs < tb.cells[b].cs; });
        for (int i : order) {
            TCell &c = tb.cells[i];
            if (c.cs == 1) continue;
            double have_min = 0, have_max = 0;
            for (int k = 0; k < c.cs; k++) { have_min += tb.cmin[c.col + k]; have_max += tb.cmax[c.col + k]; }
            double inner = tb.sp_h * (c.cs - 1);
            if (c.minw - inner > have_min) for (int k = 0; k < c.cs; k++) tb.cmin[c.col + k] += (c.minw - inner - have_min) / c.cs;
            if (c.maxw - inner > have_max) for (int k = 0; k < c.cs; k++) tb.cmax[c.col + k] += (c.maxw - inner - have_max) / c.cs;
        }
        /* <col> widths: a column with a width wants it */
        {
            int k = 0;
            auto take_col = [&](ElementHandle n, const ComputedStyle *c) {
                long span = span_attr(n, "span");
                double w;
                bool has = eval_math(c->get(P::Width), base_w, w) && !std::isnan(w);
                for (long i = 0; i < span; i++, k++) {
                    if (size_t(k) >= tb.colw.size()) tb.colw.resize(k + 1, kNaN);
                    if (has) tb.colw[k] = w;
                }
            };
            each_node(el, [&](ElementHandle n) {
                if (host.is_text(n)) return;
                const ComputedStyle *c = style_of(n);
                if (!c) return;
                if (is_d(c, V::TableColumn)) take_col(n, c);
                else if (is_d(c, V::TableColumnGroup)) {
                    bool any = false;
                    each_node(n, [&](ElementHandle ch) {
                        if (host.is_text(ch)) return;
                        const ComputedStyle *cc = style_of(ch);
                        if (cc && is_d(cc, V::TableColumn)) { take_col(ch, cc); any = true; }
                    });
                    if (!any) take_col(n, c);
                }
            });
            for (int i = 0; i < tb.ncols && size_t(i) < tb.colw.size(); i++)
                if (!std::isnan(tb.colw[i])) tb.cmax[i] = std::max(tb.cmin[i], tb.colw[i]);
        }
        /* the first row's cell widths, for table-layout: fixed */
        tb.firstw.assign(tb.ncols, kNaN);
        for (TCell &c : tb.cells) {
            if (c.row != 0) continue;
            double w;
            if (eval_math(c.st->get(P::Width), base_w, w) && !std::isnan(w)) {
                LayoutBox tmp;
                edges(*c.st, 0, tmp);
                double pb = tmp.padding.horizontal() + tmp.border_width.horizontal();
                double W = is_kw(c.st->get(P::BoxSizing), V::BorderBox) ? w : w + pb;
                for (int i = 0; i < c.cs; i++) tb.firstw[c.col + i] = (W - tb.sp_h * (c.cs - 1)) / c.cs;
            }
        }
        for (int k = 0; k < tb.ncols; k++) tb.cmax[k] = std::max(tb.cmax[k], tb.cmin[k]);
    }

    Intr table_intrinsic(ElementHandle el, const ComputedStyle &st)
    {
        Table tb;
        build_table(el, st, tb, 0);
        Intr r;
        for (int k = 0; k < tb.ncols; k++) { r.min += tb.cmin[k]; r.max += tb.cmax[k]; }
        double sp = tb.sp_h * (tb.ncols + 1);
        r.min += sp; r.max += sp;
        if (tb.cap) {
            Intr ci = intrinsic(tb.cap, *tb.cap_st);
            r.min = std::max(r.min, ci.min); r.max = std::max(r.max, ci.max);
        }
        return r;
    }

    bool table_children(LayoutBox &b, ElementHandle el, const ComputedStyle &s, double cx, double cw, Flow &flow)
    {
        Table tb;
        build_table(el, s, tb, cw);
        bool cap_bottom = tb.cap_st && is_kw(tb.cap_st->get(P::CaptionSide), V::Bottom);
        auto caption = [&] {
            if (!tb.cap) return;
            auto cb = std::make_unique<LayoutBox>();
            block(*cb, tb.cap, *tb.cap_st, cw, kNaN, cx, flow, true, false, false);
            flow.resolve();
            b.children.push_back(std::move(cb));
        };
        if (!cap_bottom) caption();

        double avail = std::max(0.0, cw - tb.sp_h * (tb.ncols + 1));
        double smin = 0, smax = 0;
        for (int k = 0; k < tb.ncols; k++) { smin += tb.cmin[k]; smax += tb.cmax[k]; }
        tb.cw.assign(tb.ncols, 0);
        double table_w;
        bool fixed = is_kw(s.get(P::TableLayout), V::Fixed) && eval_math(s.get(P::Width), kNaN, table_w) && !std::isnan(table_w);
        if (!fixed && is_kw(s.get(P::TableLayout), V::Fixed)) {
            /* fixed layout with an auto width behaves like auto layout */
        }
        if (fixed && tb.ncols > 0) {
            double used = 0;
            int unset = 0;
            for (int k = 0; k < tb.ncols; k++) {
                double w = size_t(k) < tb.colw.size() ? tb.colw[k] : kNaN;
                if (std::isnan(w)) w = tb.firstw[k];
                tb.cw[k] = std::isnan(w) ? -1 : w;
                if (std::isnan(w)) unset++; else used += w;
            }
            if (unset) {
                double each = std::max(0.0, avail - used) / unset;
                for (int k = 0; k < tb.ncols; k++) if (tb.cw[k] < 0) tb.cw[k] = each;
            } else if (used < avail) {
                for (int k = 0; k < tb.ncols; k++) tb.cw[k] += (avail - used) / tb.ncols;
            }
        } else
        for (int k = 0; k < tb.ncols; k++) {
            if (avail >= smax) tb.cw[k] = smax > 0 ? tb.cmax[k] + (avail - smax) * tb.cmax[k] / smax : (tb.ncols ? avail / tb.ncols : 0);
            else if (avail <= smin) tb.cw[k] = tb.cmin[k];
            else tb.cw[k] = tb.cmin[k] + (tb.cmax[k] - tb.cmin[k]) * (avail - smin) / (smax - smin);
        }
        std::vector<double> colx(tb.ncols, 0);
        {
            double x = cx + tb.sp_h;
            for (int k = 0; k < tb.ncols; k++) { colx[k] = x; x += tb.cw[k] + tb.sp_h; }
        }
        auto span_w = [&](const TCell &c) {
            double w = tb.sp_h * (c.cs - 1);
            for (int k = 0; k < c.cs; k++) w += tb.cw[c.col + k];
            return w;
        };

        /* lay out every cell at the origin to learn its height */
        for (TCell &c : tb.cells) {
            c.box = std::make_unique<LayoutBox>();
            Force f;
            f.w = span_w(c);
            Flow cf;
            block(*c.box, c.el, *c.st, cw, kNaN, 0, cf, true, false, false, &f);
        }
        for (TRow &r : tb.rows) {
            double v;
            if (r.st && eval_math(r.st->get(P::Height), kNaN, v) && !std::isnan(v)) r.h = std::max(0.0, v);
        }
        /* cells with vertical-align: baseline share their row's first baseline (css2 17.5.3); one with
           no line box uses its content-box bottom */
        auto cell_baseline = [&](const TCell &c, double &off) {
            const Value &va = c.st->get(P::VerticalAlign);
            if (!(is_kw(va, V::Baseline) || va.kind != ValueKind::Keyword)) return false;
            double base;
            const ComputedStyle *bst;
            ElementHandle bn;
            const LayoutBox &bx = *c.box;
            off = first_baseline(bx, base, bst, bn) ? base - bx.border.y
                                                    : bx.border.h - bx.border_width.bottom - bx.padding.bottom;
            return true;
        };
        std::vector<double> row_base(tb.rows.size(), -1);
        for (TCell &c : tb.cells) {
            double off;
            if (cell_baseline(c, off)) row_base[c.row] = std::max(row_base[c.row], off);
        }
        for (TCell &c : tb.cells) {
            double off, lift = 0;
            if (cell_baseline(c, off)) lift = row_base[c.row] - off;
            if (c.rs == 1) tb.rows[c.row].h = std::max(tb.rows[c.row].h, lift + c.box->border.h);
        }
        for (TCell &c : tb.cells)
            if (c.rs > 1) {
                double sum = tb.sp_v * (c.rs - 1);
                for (int k = 0; k < c.rs; k++) sum += tb.rows[c.row + k].h;
                if (c.box->border.h > sum) tb.rows[c.row + c.rs - 1].h += c.box->border.h - sum;
            }
        flow.resolve();
        double y = flow.cursor + tb.sp_v;
        for (TRow &r : tb.rows) { r.y = y; y += r.h + tb.sp_v; }
        if (tb.rows.empty()) y = flow.cursor;

        /* row groups get a box around their rows, so their backgrounds and borders paint */
        std::unique_ptr<LayoutBox> group_box;
        auto close_group = [&] {
            if (group_box) b.children.push_back(std::move(group_box));
        };
        for (size_t ri = 0; ri < tb.rows.size(); ri++) {
            TRow &r = tb.rows[ri];
            if (!group_box || group_box->node != r.group) {
                close_group();
                if (r.group) {
                    group_box = std::make_unique<LayoutBox>();
                    group_box->node = r.group;
                    group_box->style = r.group_st;
                    group_box->border = { cx, r.y, cw, 0 };
                }
            }
            auto rb = std::make_unique<LayoutBox>();
            rb->style = r.st ? r.st : &s;
            rb->node = r.el;
            rb->anonymous = r.el == nullptr;
            rb->border = { cx, r.y, cw, r.h };
            for (int ci : r.cells) {
                TCell &c = tb.cells[ci];
                LayoutBox &bx = *c.box;
                double H = tb.sp_v * (c.rs - 1);
                for (int k = 0; k < c.rs; k++) H += tb.rows[c.row + k].h;
                translate(bx, colx[c.col] - bx.border.x, r.y - bx.border.y);
                double extra = H - bx.border.h;
                if (extra > 0) {
                    const Value &va = c.st->get(P::VerticalAlign);
                    double off;
                    double dy = is_kw(va, V::Middle) ? extra / 2 : is_kw(va, V::Bottom) ? extra
                              : cell_baseline(c, off)  ? std::min(extra, row_base[c.row] - off)
                                                       : 0;
                    /* the cell box fills the row; its contents move down inside it */
                    if (dy > 0) { translate(bx, 0, dy); bx.border.y -= dy; }
                    bx.border.h = H;
                }
                rb->children.push_back(std::move(c.box));
            }
            if (group_box) {
                group_box->border.h = r.y + r.h - group_box->border.y;
                group_box->children.push_back(std::move(rb));
            } else {
                b.children.push_back(std::move(rb));
            }
        }
        close_group();
        flow.cursor = y;
        if (cap_bottom) caption();
        return !tb.rows.empty();
    }

    /* ---- grid (css-grid-1: explicit and implicit tracks, line/span/area placement, auto-placement with
       dense, track sizing without subgrid/masonry/baselines, content and self alignment) ---- */

    struct GTrack {
        enum K { Fixed, Pct, Fr, Auto, MinC, MaxC };
        K minK = Auto, maxK = Auto;
        double minV = 0, maxV = 0;
        bool fit = false;
        double fitV = 0;
        double base = 0, limit = 0, contrib = 0;
    };
    struct GAxis {
        std::vector<GTrack> tracks;
        std::vector<std::vector<std::string>> names; /* names of line i, i = 0..tracks */
        std::vector<GTrack> auto_tracks;
        size_t explicit_n = 0;
        double gap = 0;
        std::vector<double> size, pos; /* final track sizes and start offsets (relative to the content box) */
    };
    struct GArea { int r0, c0, r1, c1; };
    /* the parent's tracks a subgrid item takes over, per axis (0 rows, 1 columns) */
    struct SubCtx {
        bool on[2] = { false, false };
        std::vector<double> size[2];
        double gap[2] = { 0, 0 };
    };
    SubCtx sub_next;
    bool sub_pending = false;
    static bool is_subgrid_value(const Value &v)
    {
        return v.kind == ValueKind::List && !v.items.empty() && v.items[0].kind == ValueKind::Keyword && v.items[0].id == V::Subgrid;
    }
    struct GItem {
        ElementHandle el = nullptr;
        const ComputedStyle *st = nullptr;
        long order = 0;
        bool def[2] = { false, false };
        int start[2] = { 0, 0 }, span[2] = { 1, 1 };
        double minc[2] = { 0, 0 }, maxc[2] = { 0, 0 };
        std::unique_ptr<LayoutBox> box;
    };
    struct Grid {
        GAxis ax[2]; /* 0: rows, 1: columns */
        std::vector<GItem> items;
        std::unordered_map<std::string, GArea> areas;
        bool column_flow = false, dense = false;
    };

    static std::string ident_text(const Value &v)
    {
        if (v.kind == ValueKind::CustomIdent) return v.text;
        if (v.kind == ValueKind::Keyword) return std::string(value_name(v.id));
        return "";
    }

    bool one_sizing(const Value &x, GTrack::K &k, double &val, bool is_min)
    {
        if (x.kind == ValueKind::Keyword) {
            if (x.id == V::Auto) { k = GTrack::Auto; return true; }
            if (x.id == V::MinContent) { k = GTrack::MinC; return true; }
            if (x.id == V::MaxContent) { k = GTrack::MaxC; return true; }
            return false;
        }
        if (x.kind == ValueKind::Numeric) {
            if (x.unit == Unit::Fr) { if (is_min) return false; k = GTrack::Fr; val = x.number; return true; }
            if (x.unit == Unit::Percentage) { k = GTrack::Pct; val = x.number; return true; }
            k = GTrack::Fixed;
            return eval_math(x, 0, val);
        }
        if (x.kind == ValueKind::Math) {
            double v;
            if (eval_math(x, kNaN, v) && !std::isnan(v)) { k = GTrack::Fixed; val = v; return true; }
            k = GTrack::Auto;
            return true;
        }
        return false;
    }

    bool track_of(const Value &v, GTrack &t)
    {
        if (v.kind == ValueKind::Function && v.id == V::Minmax && v.items.size() == 2)
            return one_sizing(v.items[0], t.minK, t.minV, true) && one_sizing(v.items[1], t.maxK, t.maxV, false);
        if (v.kind == ValueKind::Function && v.id == V::FitContent && v.items.size() == 1) {
            t.minK = GTrack::Auto; t.maxK = GTrack::MaxC; t.fit = true;
            const Value &l = v.items[0];
            if (l.kind == ValueKind::Numeric && l.unit == Unit::Percentage) t.fitV = -l.number; /* negative: a percentage */
            else eval_math(l, kNaN, t.fitV);
            return true;
        }
        GTrack::K k;
        double val = 0;
        if (!one_sizing(v, k, val, false)) return false;
        if (k == GTrack::Fixed || k == GTrack::Pct) { t.minK = t.maxK = k; t.minV = t.maxV = val; }
        else if (k == GTrack::Fr) { t.minK = GTrack::Auto; t.maxK = GTrack::Fr; t.maxV = val; }
        else t.minK = t.maxK = k;
        return true;
    }

    void add_track_items(const std::vector<Value> &items, GAxis &ax, double avail)
    {
        auto names_at = [&](size_t line) -> std::vector<std::string> & {
            if (ax.names.size() <= line) ax.names.resize(line + 1);
            return ax.names[line];
        };
        for (const Value &it : items) {
            if (it.kind == ValueKind::LineNames) {
                for (const Value &n : it.items) names_at(ax.tracks.size()).push_back(ident_text(n));
            } else if (it.kind == ValueKind::Function && it.id == V::Repeat && it.items.size() == 2) {
                const Value &cnt = it.items[0];
                const std::vector<Value> &body = it.items[1].items;
                long n = 1;
                if (cnt.kind == ValueKind::Numeric) n = std::max(1L, static_cast<long>(cnt.number));
                else if (cnt.kind == ValueKind::Keyword) {
                    n = 1;
                    if (!std::isnan(avail) && avail < kInf) {
                        double each = 0;
                        long cntt = 0;
                        for (const Value &bv : body) {
                            if (bv.kind == ValueKind::LineNames) continue;
                            GTrack t;
                            track_of(bv, t);
                            double sz = t.minK == GTrack::Fixed ? t.minV : t.maxK == GTrack::Fixed ? t.maxV : 0;
                            each += sz; cntt++;
                        }
                        double step = each + ax.gap * cntt;
                        if (step > 0) n = std::max(1L, static_cast<long>(std::floor((avail + ax.gap) / step)));
                    }
                }
                for (long i = 0; i < n && ax.tracks.size() < 2000; i++) add_track_items(body, ax, avail);
            } else {
                GTrack t;
                if (track_of(it, t)) { ax.tracks.push_back(t); names_at(ax.tracks.size()); }
            }
        }
    }

    void parse_axis_template(const Value &v, GAxis &ax, double avail)
    {
        ax.names.assign(1, {});
        if (v.kind == ValueKind::List) add_track_items(v.items, ax, avail);
        else if (v.kind != ValueKind::Keyword) add_track_items({ v }, ax, avail);
        ax.explicit_n = ax.tracks.size();
        if (ax.names.size() < ax.tracks.size() + 1) ax.names.resize(ax.tracks.size() + 1);
    }

    void parse_auto_tracks(const Value &v, GAxis &ax)
    {
        auto one = [&](const Value &x) { GTrack t; if (track_of(x, t)) ax.auto_tracks.push_back(t); };
        if (v.kind == ValueKind::List) for (const Value &x : v.items) one(x);
        else one(v);
    }

    struct LineSpec { int kind = 0; long n = 1; std::string name; }; /* 0 auto, 1 line, 2 span, 3 name only */

    LineSpec line_spec(const Value &v)
    {
        LineSpec r;
        if (v.kind == ValueKind::Keyword && v.id == V::Auto) return r;
        if (v.kind == ValueKind::Numeric) { r.kind = 1; r.n = static_cast<long>(v.number); return r; }
        if (v.kind == ValueKind::List) {
            bool span = false, have_n = false;
            for (const Value &p : v.items) {
                if (p.kind == ValueKind::Keyword && p.id == V::Span) span = true;
                else if (p.kind == ValueKind::Numeric) { r.n = static_cast<long>(p.number); have_n = true; }
                else r.name = ident_text(p);
            }
            (void)have_n;
            r.kind = span ? 2 : 1;
            return r;
        }
        std::string t = ident_text(v);
        if (!t.empty()) { r.kind = 3; r.name = t; }
        return r;
    }

    /* the 0-based line index of a named line (nth occurrence), or -1 */
    int named_line(const Grid &g, int axis, const std::string &name, long nth, bool is_end)
    {
        const GAxis &ax = g.ax[axis];
        long seen = 0;
        for (size_t i = 0; i < ax.names.size(); i++)
            for (const std::string &n : ax.names[i])
                if (n == name && ++seen == nth) return int(i);
        auto a = g.areas.find(name);
        if (a != g.areas.end()) return axis == 0 ? (is_end ? a->second.r1 : a->second.r0) : (is_end ? a->second.c1 : a->second.c0);
        std::string suffixed = name + (is_end ? "-end" : "-start");
        seen = 0;
        for (size_t i = 0; i < ax.names.size(); i++)
            for (const std::string &n : ax.names[i])
                if (n == suffixed && ++seen == nth) return int(i);
        return -1;
    }

    void place_axis(const Grid &g, GItem &it, int axis, const Value &sv, const Value &ev)
    {
        LineSpec s = line_spec(sv), e = line_spec(ev);
        long explicit_lines = long(g.ax[axis].explicit_n) + 1;
        auto line_of = [&](const LineSpec &sp, bool is_end, int &out) {
            if (sp.kind == 3) { out = named_line(g, axis, sp.name, 1, is_end); return out >= 0; }
            if (sp.kind != 1) return false;
            if (!sp.name.empty()) { out = named_line(g, axis, sp.name, std::max(1L, sp.n), is_end); return out >= 0; }
            out = sp.n > 0 ? int(sp.n - 1) : int(explicit_lines + sp.n);
            return true;
        };
        int a = 0, b = 0;
        bool ha = line_of(s, false, a), hb = line_of(e, true, b);
        long span = 1;
        if (s.kind == 2) span = std::max(1L, s.n);
        if (e.kind == 2 && s.kind != 2) span = std::max(1L, e.n);
        it.def[axis] = false;
        if (ha && hb) {
            if (b < a) std::swap(a, b);
            if (b == a) b = a + 1;
            it.def[axis] = true; it.start[axis] = std::max(0, a); it.span[axis] = std::max(1, b - std::max(0, a));
        } else if (ha) {
            it.def[axis] = true; it.start[axis] = std::max(0, a); it.span[axis] = int(span);
        } else if (hb) {
            it.def[axis] = true; it.start[axis] = std::max(0, b - int(span)); it.span[axis] = int(span);
        } else {
            it.span[axis] = int(span);
        }
    }

    /* `baseline`, `first baseline` (and `last baseline`, treated as first) */
    static bool is_baseline_value(const Value &v)
    {
        if (is_kw(v, V::Baseline)) return true;
        return v.kind == ValueKind::List && !v.items.empty() && is_kw(v.items.back(), V::Baseline);
    }

    static V align_keyword(const Value &v, bool &is_normal)
    {
        is_normal = false;
        const Value *k = &v;
        if (v.kind == ValueKind::List && !v.items.empty()) k = &v.items.back();
        if (k->kind != ValueKind::Keyword) { is_normal = true; return V::Stretch; }
        switch (k->id) {
        case V::Start: case V::FlexStart: case V::SelfStart: case V::Left: case V::Baseline: return V::Start;
        case V::End: case V::FlexEnd: case V::SelfEnd: case V::Right: return V::End;
        case V::Center: return V::Center;
        case V::Stretch: return V::Stretch;
        default: is_normal = true; return V::Stretch;
        }
    }

    bool build_grid(ElementHandle el, const ComputedStyle &s, double avail_w, double avail_h, Grid &g,
                    std::vector<std::pair<ElementHandle, const ComputedStyle *>> *abs_out, const SubCtx *sub = nullptr)
    {
        px_gap(s.get(P::RowGap), g.ax[0].gap);
        px_gap(s.get(P::ColumnGap), g.ax[1].gap);
        g.ax[0].gap = std::max(0.0, g.ax[0].gap);
        g.ax[1].gap = std::max(0.0, g.ax[1].gap);
        parse_axis_template(s.get(P::GridTemplateRows), g.ax[0], avail_h);
        parse_axis_template(s.get(P::GridTemplateColumns), g.ax[1], avail_w);
        parse_auto_tracks(s.get(P::GridAutoRows), g.ax[0]);
        parse_auto_tracks(s.get(P::GridAutoColumns), g.ax[1]);
        for (int axis = 0; axis < 2; axis++) { /* subgrid: the parent's tracks, with this grid's own line names */
            const Value &tv = s.get(axis ? P::GridTemplateColumns : P::GridTemplateRows);
            if (!is_subgrid_value(tv)) continue;
            GAxis &ax = g.ax[axis];
            ax.tracks.clear();
            ax.names.assign(1, {});
            ax.explicit_n = 0;
            if (!sub || !sub->on[axis]) continue;
            for (double sz : sub->size[axis]) {
                GTrack t;
                t.minK = t.maxK = GTrack::Fixed;
                t.minV = t.maxV = sz;
                ax.tracks.push_back(t);
            }
            size_t n = ax.tracks.size();
            ax.names.assign(n + 1, {});
            size_t line = 0;
            auto add_names = [&](const Value &ln) { if (line <= n) for (const Value &nm : ln.items) ax.names[line].push_back(ident_text(nm)); line++; };
            for (size_t k = 1; k < tv.items.size(); k++) {
                const Value &it = tv.items[k];
                if (it.kind == ValueKind::LineNames) add_names(it);
                else if (it.kind == ValueKind::Function && it.items.size() == 2) {
                    long reps = it.items[0].kind == ValueKind::Numeric ? std::max(1L, static_cast<long>(it.items[0].number)) : 1;
                    for (long r = 0; r < reps && line <= n; r++) for (const Value &ln : it.items[1].items) add_names(ln);
                }
            }
            ax.explicit_n = n;
            if (is_kw(s.get(axis ? P::ColumnGap : P::RowGap), V::Normal)) ax.gap = sub->gap[axis];
        }

        const Value &areas = s.get(P::GridTemplateAreas);
        if (areas.kind == ValueKind::List) {
            int r = 0;
            for (const Value &row : areas.items) {
                int c = 0;
                size_t i = 0;
                const std::string &t = row.text;
                while (i < t.size()) {
                    while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\n')) i++;
                    size_t j = i;
                    while (j < t.size() && !(t[j] == ' ' || t[j] == '\t' || t[j] == '\n')) j++;
                    if (j > i) {
                        std::string name = t.substr(i, j - i);
                        if (name != ".") {
                            auto f = g.areas.find(name);
                            if (f == g.areas.end()) g.areas[name] = { r, c, r + 1, c + 1 };
                            else { f->second.r1 = std::max(f->second.r1, r + 1); f->second.c1 = std::max(f->second.c1, c + 1); }
                        }
                        c++;
                    }
                    i = j;
                }
                r++;
            }
            /* the areas also give the explicit grid its size */
            size_t rows = size_t(r), cols = 0;
            for (auto &a : g.areas) cols = std::max(cols, size_t(a.second.c1));
            while (g.ax[0].tracks.size() < rows) g.ax[0].tracks.push_back(GTrack());
            while (g.ax[1].tracks.size() < cols) g.ax[1].tracks.push_back(GTrack());
            g.ax[0].explicit_n = g.ax[0].tracks.size();
            g.ax[1].explicit_n = g.ax[1].tracks.size();
            g.ax[0].names.resize(g.ax[0].tracks.size() + 1);
            g.ax[1].names.resize(g.ax[1].tracks.size() + 1);
        }
        const Value &flow_v = s.get(P::GridAutoFlow);
        auto flag = [&](V id) {
            if (flow_v.kind == ValueKind::Keyword) return flow_v.id == id;
            if (flow_v.kind == ValueKind::List) for (const Value &x : flow_v.items) if (x.kind == ValueKind::Keyword && x.id == id) return true;
            return false;
        };
        g.column_flow = flag(V::Column);
        g.dense = flag(V::Dense);

        each_node(el, [&](ElementHandle n) {
            if (host.is_text(n)) return;
            const ComputedStyle *cs = style_of(n);
            if (!cs || display_of(*cs) == Disp::None) return;
            if (out_of_flow(*cs)) { if (abs_out) abs_out->push_back({ n, cs }); return; }
            GItem it;
            it.el = n; it.st = cs;
            const Value &o = cs->get(P::Order);
            it.order = o.kind == ValueKind::Numeric ? static_cast<long>(o.number) : 0;
            g.items.push_back(std::move(it));
        });
        std::stable_sort(g.items.begin(), g.items.end(), [](const GItem &a, const GItem &b) { return a.order < b.order; });
        for (GItem &it : g.items) {
            place_axis(g, it, 0, it.st->get(P::GridRowStart), it.st->get(P::GridRowEnd));
            place_axis(g, it, 1, it.st->get(P::GridColumnStart), it.st->get(P::GridColumnEnd));
        }

        /* auto-placement */
        std::vector<std::vector<char>> occ;
        auto is_free = [&](int r0, int r1, int c0, int c1) {
            for (int r = r0; r < r1 && r < int(occ.size()); r++)
                for (int c = c0; c < c1 && c < int(occ[r].size()); c++) if (occ[r][c]) return false;
            return true;
        };
        auto mark = [&](int r0, int r1, int c0, int c1) {
            if (int(occ.size()) < r1) occ.resize(r1);
            for (int r = r0; r < r1; r++) { if (int(occ[r].size()) < c1) occ[r].resize(c1, 0); for (int c = c0; c < c1; c++) occ[r][c] = 1; }
        };
        const int A = g.column_flow ? 1 : 0, B = 1 - A; /* A: the axis that wraps, B: the axis the cursor walks */
        auto at = [&](GItem &it, int a, int b) { it.start[A] = a; it.start[B] = b; };
        auto fits_range = [&](GItem &it, int a, int b) {
            int r0 = A == 0 ? a : b, c0 = A == 0 ? b : a;
            int r1 = r0 + it.span[0], c1 = c0 + it.span[1];
            return is_free(r0, r1, c0, c1);
        };
        for (GItem &it : g.items)
            if (it.def[0] && it.def[1]) mark(it.start[0], it.start[0] + it.span[0], it.start[1], it.start[1] + it.span[1]);
        int ca = 0, cb = 0;
        int nB = std::max<int>(1, int(g.ax[B].explicit_n));
        for (GItem &it : g.items) {
            if (it.def[0] && it.def[1]) continue;
            int sb = it.span[B];
            int limit_b = std::max(nB, sb);
            if (it.def[A]) {
                int a = it.start[A];
                if (g.dense) cb = 0; else if (a != ca) cb = 0;
                ca = a;
                int b = cb;
                for (;; b++) {
                    if (b + sb <= limit_b + 0 && fits_range(it, a, b)) break;
                    if (b > 100000) break;
                    if (b + sb > limit_b && fits_range(it, a, b)) break; /* past the explicit grid: grow it */
                }
                at(it, a, b);
                cb = b + sb;
            } else if (it.def[B]) {
                int b = it.start[B];
                int a = g.dense ? 0 : ca;
                if (!g.dense && b < cb) a = ca + 1;
                while (!fits_range(it, a, b) && a < 100000) a++;
                at(it, a, b);
                ca = a; cb = b + sb;
            } else {
                int a = g.dense ? 0 : ca, b = g.dense ? 0 : cb;
                for (;;) {
                    if (b + sb <= limit_b && fits_range(it, a, b)) break;
                    if (b + sb > limit_b) { a++; b = 0; if (a > 100000) break; continue; }
                    b++;
                }
                at(it, a, b);
                ca = a; cb = b + sb;
            }
            mark(it.start[0], it.start[0] + it.span[0], it.start[1], it.start[1] + it.span[1]);
        }
        /* implicit tracks */
        for (int axis = 0; axis < 2; axis++) {
            size_t need = g.ax[axis].explicit_n;
            for (GItem &it : g.items) need = std::max(need, size_t(it.start[axis] + it.span[axis]));
            GAxis &ax = g.ax[axis];
            size_t had = ax.tracks.size();
            ax.tracks.resize(need);
            for (size_t i = had; i < need; i++)
                if (!ax.auto_tracks.empty()) ax.tracks[i] = ax.auto_tracks[(i - ax.explicit_n) % ax.auto_tracks.size()];
            g.ax[axis].names.resize(need + 1);
        }
        return true;
    }

    /* css-grid 12.4-12.7 in a compact form; contributions are in GItem::minc/maxc. avail NaN: indefinite */
    void size_tracks(Grid &g, int axis, double avail, bool stretch_auto)
    {
        GAxis &ax = g.ax[axis];
        size_t n = ax.tracks.size();
        double gaps = ax.gap * (n > 0 ? n - 1 : 0);
        bool finite = !std::isnan(avail) && avail < kInf;
        for (GTrack &t : ax.tracks) {
            t.contrib = 0;
            t.base = t.minK == GTrack::Fixed ? t.minV : (t.minK == GTrack::Pct && finite) ? t.minV * avail / 100 : 0;
            if (t.maxK == GTrack::Fixed) t.limit = t.maxV;
            else if (t.maxK == GTrack::Pct && finite) t.limit = t.maxV * avail / 100;
            else t.limit = kInf;
            if (t.limit < t.base) t.limit = t.base;
        }
        auto intrinsic_min = [](const GTrack &t) { return t.minK == GTrack::Auto || t.minK == GTrack::MinC || t.minK == GTrack::MaxC; };
        auto intrinsic_max = [](const GTrack &t) { return t.maxK == GTrack::Auto || t.maxK == GTrack::MinC || t.maxK == GTrack::MaxC; };
        for (GItem &it : g.items) {
            if (it.span[axis] != 1) continue;
            GTrack &t = ax.tracks[it.start[axis]];
            if (t.minK == GTrack::Auto || t.minK == GTrack::MinC) t.base = std::max(t.base, it.minc[axis]);
            else if (t.minK == GTrack::MaxC) t.base = std::max(t.base, it.maxc[axis]);
            if (t.maxK == GTrack::MinC) t.contrib = std::max(t.contrib, it.minc[axis]);
            else if (t.maxK == GTrack::Auto || t.maxK == GTrack::MaxC || t.maxK == GTrack::Fr) t.contrib = std::max(t.contrib, it.maxc[axis]);
        }
        for (GTrack &t : ax.tracks) {
            if (intrinsic_max(t)) {
                t.limit = std::max(t.base, t.contrib);
                if (t.fit) {
                    double cap = t.fitV < 0 ? (finite ? -t.fitV * avail / 100 : kInf) : t.fitV;
                    t.limit = std::max(t.base, std::min(t.limit, cap));
                }
            }
        }
        std::vector<int> order;
        for (size_t i = 0; i < g.items.size(); i++) if (g.items[i].span[axis] > 1) order.push_back(int(i));
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return g.items[a].span[axis] < g.items[b].span[axis]; });
        for (int idx : order) {
            GItem &it = g.items[idx];
            int s0 = it.start[axis], sp = it.span[axis];
            double inner = ax.gap * (sp - 1);
            double sum_base = 0, sum_limit = 0;
            int cnt_min = 0, cnt_max = 0;
            for (int k = 0; k < sp; k++) {
                GTrack &t = ax.tracks[s0 + k];
                sum_base += t.base; sum_limit += std::max(t.limit == kInf ? t.base : t.limit, t.base);
                if (intrinsic_min(t)) cnt_min++;
                if (intrinsic_max(t) || t.maxK == GTrack::Fr) cnt_max++;
            }
            double extra = it.minc[axis] - inner - sum_base;
            if (extra > 0 && cnt_min > 0)
                for (int k = 0; k < sp; k++) { GTrack &t = ax.tracks[s0 + k]; if (intrinsic_min(t)) { t.base += extra / cnt_min; if (t.limit < t.base) t.limit = t.base; } }
            extra = it.maxc[axis] - inner - sum_limit;
            if (extra > 0 && cnt_max > 0)
                for (int k = 0; k < sp; k++) {
                    GTrack &t = ax.tracks[s0 + k];
                    if (intrinsic_max(t) || t.maxK == GTrack::Fr) { t.contrib = std::max(t.contrib, std::max(t.limit == kInf ? t.base : t.limit, t.base) + extra / cnt_max); if (t.maxK != GTrack::Fr) t.limit = std::max(t.limit, t.contrib); }
                }
        }
        double sum_base = 0;
        for (GTrack &t : ax.tracks) sum_base += t.base;
        bool has_fr = false;
        for (GTrack &t : ax.tracks) if (t.maxK == GTrack::Fr) has_fr = true;
        if (finite && !has_fr) {
            double free = avail - sum_base - gaps;
            for (int guard = 0; guard < 64 && free > 1e-9; guard++) {
                int growing = 0;
                for (GTrack &t : ax.tracks) if (t.base < t.limit - 1e-9) growing++;
                if (!growing) break;
                double share = free / growing, used = 0;
                for (GTrack &t : ax.tracks)
                    if (t.base < t.limit - 1e-9) { double d = std::min(share, t.limit - t.base); t.base += d; used += d; }
                free -= used;
                if (used < 1e-9) break;
            }
        }
        if (has_fr) {
            double fixed_sum = 0, factors = 0;
            for (GTrack &t : ax.tracks) { if (t.maxK == GTrack::Fr) factors += std::max(t.maxV, 0.0); else fixed_sum += t.base; }
            double fr = 0;
            if (finite) {
                std::vector<char> frozen(n, 0);
                double left = avail - gaps - fixed_sum, f = factors < 1 ? 1 : factors;
                double total = f;
                for (int guard = 0; guard < 64; guard++) {
                    fr = total > 0 ? std::max(0.0, left) / total : 0;
                    bool changed = false;
                    for (size_t i = 0; i < n; i++) {
                        GTrack &t = ax.tracks[i];
                        if (t.maxK != GTrack::Fr || frozen[i]) continue;
                        double fac = std::max(t.maxV, 0.0);
                        if (t.base > fr * fac + 1e-9) { frozen[i] = 1; left -= t.base; total -= fac; changed = true; }
                    }
                    if (!changed) break;
                    if (total <= 0) { fr = 0; break; }
                }
            } else {
                for (GTrack &t : ax.tracks)
                    if (t.maxK == GTrack::Fr && t.maxV > 0) fr = std::max(fr, std::max(t.base, t.contrib) / std::max(t.maxV, 1.0 * (t.maxV < 1 ? t.maxV : 1.0)));
                if (factors < 1 && factors > 0) { /* flex factor sum below 1 leaves the space unfilled */ }
            }
            for (GTrack &t : ax.tracks)
                if (t.maxK == GTrack::Fr) t.base = std::max(t.base, fr * std::max(t.maxV, 0.0));
        } else if (finite && stretch_auto) {
            double free = avail - gaps;
            for (GTrack &t : ax.tracks) free -= t.base;
            int autos = 0;
            for (GTrack &t : ax.tracks) if (t.maxK == GTrack::Auto) autos++;
            if (free > 1e-9 && autos > 0)
                for (GTrack &t : ax.tracks) if (t.maxK == GTrack::Auto) t.base += free / autos;
        }
        ax.size.resize(n);
        for (size_t i = 0; i < n; i++) ax.size[i] = ax.tracks[i].base;
    }

    double axis_total(const GAxis &ax) const
    {
        double t = 0;
        for (double v : ax.size) t += v;
        return t + ax.gap * (ax.size.empty() ? 0 : ax.size.size() - 1);
    }

    /* offsets of the tracks inside a content box of `avail` (NaN: no free space to distribute) */
    void position_tracks(GAxis &ax, double avail, const Value &content)
    {
        size_t n = ax.size.size();
        ax.pos.assign(n, 0);
        double total = axis_total(ax), free = std::isnan(avail) ? 0 : avail - total;
        double lead = 0, between = ax.gap;
        const Value *k = &content;
        if (content.kind == ValueKind::List && !content.items.empty()) k = &content.items.back();
        V id = k->kind == ValueKind::Keyword ? k->id : V::Normal;
        if (free > 0 && n > 0) {
            switch (id) {
            case V::Center: lead = free / 2; break;
            case V::End: case V::FlexEnd: lead = free; break;
            case V::SpaceBetween: if (n > 1) between += free / (n - 1); break;
            case V::SpaceAround: lead = free / n / 2; between += free / n; break;
            case V::SpaceEvenly: lead = free / (n + 1); between += free / (n + 1); break;
            default: break;
            }
        }
        double x = lead;
        for (size_t i = 0; i < n; i++) { ax.pos[i] = x; x += ax.size[i] + between; }
    }

    Intr grid_intrinsic(ElementHandle el, const ComputedStyle &st)
    {
        Grid g;
        build_grid(el, st, kNaN, kNaN, g, nullptr);
        for (GItem &it : g.items) {
            Intr in = outer_intrinsic(it.el, *it.st);
            it.minc[1] = in.min; it.maxc[1] = in.max;
        }
        Intr r;
        size_tracks(g, 1, 0, false);
        r.min = axis_total(g.ax[1]);
        size_tracks(g, 1, kNaN, false);
        r.max = axis_total(g.ax[1]);
        return { r.min, std::max(r.min, r.max) };
    }

    bool grid_children(LayoutBox &b, ElementHandle el, const ComputedStyle &s, double cx, double cw, double cbh, Flow &flow)
    {
        Grid g;
        std::vector<std::pair<ElementHandle, const ComputedStyle *>> abs_items;
        SubCtx mine;
        bool has_sub = sub_pending;
        if (has_sub) { mine = sub_next; sub_pending = false; }
        build_grid(el, s, cw, cbh, g, &abs_items, has_sub ? &mine : nullptr);
        flow.resolve();
        double top = flow.cursor;
        for (auto &a : abs_items) add_abs(a.first, *a.second, cx, top);
        if (g.items.empty() && g.ax[0].tracks.empty() && g.ax[1].tracks.empty()) return false;

        bool jc_normal;
        V jc = align_keyword(s.get(P::JustifyContent), jc_normal);
        (void)jc;
        const Value &jcv = s.get(P::JustifyContent), &acv = s.get(P::AlignContent);
        auto stretches = [&](const Value &v) {
            const Value *k = v.kind == ValueKind::List && !v.items.empty() ? &v.items.back() : &v;
            return k->kind != ValueKind::Keyword || k->id == V::Normal || k->id == V::Stretch;
        };

        /* columns */
        for (GItem &it : g.items) {
            Intr in = outer_intrinsic(it.el, *it.st);
            it.minc[1] = in.min; it.maxc[1] = in.max;
        }
        size_tracks(g, 1, cw, stretches(jcv));
        auto span_size = [&](const GAxis &ax, int start, int span) {
            double w = ax.gap * (span - 1);
            for (int k = 0; k < span; k++) w += ax.size[start + k];
            return w;
        };

        /* the item boxes laid out at the origin: stretch or shrink-to-fit in the inline axis */
        auto inline_mode = [&](GItem &it, bool &stretch) {
            bool normal;
            const Value &js = it.st->get(P::JustifySelf);
            V a = js.kind == ValueKind::Keyword && js.id == V::Auto ? align_keyword(s.get(P::JustifyItems), normal) : align_keyword(js, normal);
            double v;
            bool width_auto = !(eval_math(it.st->get(P::Width), cw, v) && !std::isnan(v));
            stretch = a == V::Stretch && width_auto && !is_replaced(it.el) &&
                      !is_kw(it.st->get(P::MarginLeft), V::Auto) && !is_kw(it.st->get(P::MarginRight), V::Auto);
            return a;
        };
        auto block_mode = [&](GItem &it, bool &stretch) {
            bool normal;
            const Value &as = it.st->get(P::AlignSelf);
            V a = as.kind == ValueKind::Keyword && as.id == V::Auto ? align_keyword(s.get(P::AlignItems), normal) : align_keyword(as, normal);
            double v;
            bool height_auto = !(eval_math(it.st->get(P::Height), cbh, v) && !std::isnan(v));
            stretch = a == V::Stretch && height_auto && !is_replaced(it.el) &&
                      !is_kw(it.st->get(P::MarginTop), V::Auto) && !is_kw(it.st->get(P::MarginBottom), V::Auto);
            return a;
        };
        auto layout_item = [&](GItem &it, double area_w, double area_h, bool force_h, bool final_rows) {
            if (is_grid(*it.st)) {  /* a subgrid item takes the tracks it spans */
                bool cs = is_subgrid_value(it.st->get(P::GridTemplateColumns)), rs = is_subgrid_value(it.st->get(P::GridTemplateRows));
                if (cs || (rs && final_rows)) {
                    sub_next = SubCtx();
                    for (int axis = 0; axis < 2; axis++) {
                        if (axis == 1 ? !cs : !(rs && final_rows)) continue;
                        sub_next.on[axis] = true;
                        sub_next.gap[axis] = g.ax[axis].gap;
                        for (int k = 0; k < it.span[axis] && size_t(it.start[axis] + k) < g.ax[axis].size.size(); k++)
                            sub_next.size[axis].push_back(g.ax[axis].size[size_t(it.start[axis] + k)]);
                    }
                    sub_pending = true;
                }
            }
            LayoutBox tmp;
            edges(*it.st, area_w, tmp);
            double ml = px(it.st->get(P::MarginLeft), area_w), mr = px(it.st->get(P::MarginRight), area_w);
            bool sw;
            inline_mode(it, sw);
            auto box = std::make_unique<LayoutBox>();
            box->margin.left = ml; box->margin.right = mr;
            Force f;
            if (sw) f.w = std::max(0.0, area_w - ml - mr);
            if (force_h) f.h = std::max(0.0, area_h - tmp.margin.top - tmp.margin.bottom);
            Flow fl;
            block(*box, it.el, *it.st, area_w, force_h ? area_h : kNaN, 0, fl, true, !sw, false, &f);
            sub_pending = false;
            it.box = std::move(box);
        };

        if (is_lanes(s) && is_kw(s.get(P::GridTemplateColumns), V::None) && !is_kw(s.get(P::GridTemplateRows), V::None)) {
            /* row lanes ("brick"): the rows are the lanes and items stack along them from the inline start,
               each in the lanes where it can sit furthest to the start (ties within fit-tolerance: the first) */
            GAxis &lanes = g.ax[0];
            size_t nl = lanes.explicit_n ? lanes.explicit_n : lanes.tracks.size();
            if (nl == 0) return false;
            lanes.tracks.resize(nl);
            lanes.names.resize(nl + 1);
            double tol = s.font_px();
            {
                const Value &ft = s.get(P::FitTolerance);
                double v;
                if (!is_kw(ft, V::Normal) && eval_math(ft, cw, v) && !std::isnan(v)) tol = std::max(0.0, v);
            }
            /* each item at its fit-content width; its height feeds every lane it could land in */
            std::vector<double> item_w(g.items.size());
            Grid sizing;
            sizing.ax[0] = lanes;
            for (size_t k = 0; k < g.items.size(); k++) {
                GItem &it = g.items[k];
                it.span[0] = std::max(1, std::min<int>(it.span[0], int(nl)));
                if (it.def[0]) it.start[0] = std::max(0, std::min<int>(it.start[0], int(nl) - it.span[0]));
                Intr in = outer_intrinsic(it.el, *it.st);
                item_w[k] = std::min(in.max, cw);
                layout_item(it, item_w[k], 0, false, false);
                double h = it.box->margin_box().h;
                for (size_t st = 0; st + size_t(it.span[0]) <= nl; st++) {
                    if (it.def[0] && st != size_t(it.start[0])) continue;
                    GItem c;
                    c.start[0] = int(st);
                    c.span[0] = it.span[0];
                    c.minc[0] = c.maxc[0] = h;
                    sizing.items.push_back(std::move(c));
                }
            }
            size_tracks(sizing, 0, cbh, stretches(acv));
            lanes.size = sizing.ax[0].size;
            position_tracks(lanes, cbh, acv);
            double cgap = g.ax[1].gap;
            std::vector<double> run(nl, 0.0); /* each lane's filled width, from the content start */
            for (size_t k = 0; k < g.items.size(); k++) {
                GItem &it = g.items[k];
                int span = it.span[0];
                auto start_of = [&](size_t st) {
                    double x = 0;
                    for (int j = 0; j < span; j++) x = std::max(x, run[st + size_t(j)]);
                    return x;
                };
                size_t start = 0;
                if (it.def[0]) {
                    start = size_t(it.start[0]);
                } else {
                    double best = kInf;
                    for (size_t st = 0; st + size_t(span) <= nl; st++) best = std::min(best, start_of(st));
                    for (size_t st = 0; st + size_t(span) <= nl; st++)
                        if (start_of(st) <= best + tol) { start = st; break; }
                }
                double ah = span_size(lanes, int(start), span);
                bool bs;
                V ba = block_mode(it, bs);
                layout_item(it, item_w[k], ah, bs, false);
                LayoutBox &bx = *it.box;
                Rect mb = bx.margin_box();
                double dy = ba == V::Center ? (ah - mb.h) / 2 : (ba == V::End || ba == V::FlexEnd) ? ah - mb.h : 0;
                double x = start_of(start);
                translate(bx, cx + x - mb.x, top + lanes.pos[start] + std::max(0.0, dy) - mb.y);
                for (int j = 0; j < span; j++) run[start + size_t(j)] = x + mb.w + cgap;
                b.children.push_back(std::move(it.box));
            }
            double end = 0;
            for (size_t k = 0; k < nl; k++) end = std::max(end, lanes.pos[k] + lanes.size[k]);
            flow.cursor = top + end;
            return true;
        }

        if (is_lanes(s)) {
            /* grid lanes: each item goes to the lanes where it can sit highest; lanes within fit-tolerance
               of the best count as tied, and the first of them wins (css-grid-3) */
            position_tracks(g.ax[1], cw, jcv);
            size_t nl = g.ax[1].size.size();
            if (nl == 0) return false;
            double tol = s.font_px(); /* normal: 1em */
            {
                const Value &ft = s.get(P::FitTolerance);
                double v;
                if (!is_kw(ft, V::Normal) && eval_math(ft, cbh, v) && !std::isnan(v)) tol = std::max(0.0, v);
            }
            double rgap = g.ax[0].gap;
            std::vector<double> run(nl, 0.0); /* each lane's filled height, from the content top */
            std::vector<bool> used(nl, false);
            for (GItem &it : g.items) {
                int span = std::max(1, std::min<int>(it.span[1], int(nl)));
                auto top_of = [&](size_t st) {
                    double t = 0;
                    for (int k = 0; k < span; k++) t = std::max(t, run[st + k]);
                    return t;
                };
                size_t start = 0;
                if (it.def[1]) {
                    start = size_t(std::max(0, std::min<int>(it.start[1], int(nl) - span)));
                } else {
                    double best = kInf;
                    for (size_t st = 0; st + span <= nl; st++) best = std::min(best, top_of(st));
                    for (size_t st = 0; st + span <= nl; st++)
                        if (top_of(st) <= best + tol) { start = st; break; }
                }
                double aw = span_size(g.ax[1], int(start), span);
                layout_item(it, aw, 0, false, false);
                LayoutBox &bx = *it.box;
                Rect mb = bx.margin_box();
                bool sw;
                V ja = inline_mode(it, sw);
                double dx = ja == V::Center ? (aw - mb.w) / 2 : ja == V::End ? aw - mb.w : 0;
                double y = top_of(start);
                translate(bx, cx + g.ax[1].pos[start] + std::max(0.0, dx) - mb.x, top + y - mb.y);
                for (int k = 0; k < span; k++) { run[start + k] = y + mb.h + rgap; used[start + k] = true; }
                b.children.push_back(std::move(it.box));
            }
            double h = 0;
            for (size_t k = 0; k < nl; k++) if (used[k]) h = std::max(h, run[k] - rgap);
            flow.cursor = top + h;
            return true;
        }

        /* rows: measure the items at their column widths; items baseline-aligned in a row need room above
           and below the row's shared baseline (css-align-3 9.3) */
        std::map<int, std::pair<double, double>> base_extent; /* row -> largest ascent, descent */
        std::vector<std::pair<double, double>> item_base(g.items.size(), { -1, 0 });
        for (size_t k = 0; k < g.items.size(); k++) {
            GItem &it = g.items[k];
            layout_item(it, span_size(g.ax[1], it.start[1], it.span[1]), 0, false, false);
            Rect mb = it.box->margin_box();
            it.minc[0] = it.maxc[0] = mb.h;
            const Value &as = it.st->get(P::AlignSelf);
            bool vm = is_kw(it.st->get(P::MarginTop), V::Auto) || is_kw(it.st->get(P::MarginBottom), V::Auto);
            if (it.span[0] != 1 || vm || vertical_mode(*it.st) ||
                !is_baseline_value(as.kind == ValueKind::Keyword && as.id == V::Auto ? s.get(P::AlignItems) : as))
                continue;
            double base;
            const ComputedStyle *bst;
            ElementHandle bn;
            double above = first_baseline(*it.box, base, bst, bn) ? base - mb.y : it.box->border.bottom() - mb.y;
            item_base[k] = { above, mb.h - above };
            auto &e = base_extent[it.start[0]];
            e.first = std::max(e.first, above);
            e.second = std::max(e.second, mb.h - above);
        }
        for (size_t k = 0; k < g.items.size(); k++)
            if (item_base[k].first >= 0) {
                auto &e = base_extent[g.items[k].start[0]];
                g.items[k].minc[0] = g.items[k].maxc[0] = e.first + e.second;
            }
        size_tracks(g, 0, cbh, stretches(acv));
        position_tracks(g.ax[1], cw, jcv);
        position_tracks(g.ax[0], cbh, acv);

        /* lay the items out in their areas; baseline-aligned ones in a row then share a baseline */
        struct Placing { double ax0, ay0, aw, ah, dx, dy; bool baseline; double base_off; };
        std::vector<Placing> pl(g.items.size());
        std::map<int, double> row_base; /* start row -> the largest baseline offset in it */
        for (size_t k = 0; k < g.items.size(); k++) {
            GItem &it = g.items[k];
            Placing &p = pl[k];
            p.aw = span_size(g.ax[1], it.start[1], it.span[1]);
            p.ah = span_size(g.ax[0], it.start[0], it.span[0]);
            p.ax0 = cx + g.ax[1].pos[it.start[1]];
            p.ay0 = top + g.ax[0].pos[it.start[0]];
            bool bs;
            V ba = block_mode(it, bs);
            layout_item(it, p.aw, p.ah, bs, true);
            LayoutBox &bx = *it.box;
            Rect mb = bx.margin_box();
            bool sw;
            V ja = inline_mode(it, sw);
            p.dx = ja == V::Center ? (p.aw - mb.w) / 2 : ja == V::End ? p.aw - mb.w : 0;
            p.dy = ba == V::Center ? (p.ah - mb.h) / 2 : ba == V::End ? p.ah - mb.h : 0;
            /* auto margins take the free space before any self-alignment (css-grid-1 11.2) */
            auto auto_margins = [&](P start, P end, double free, double &d) {
                bool a0 = is_kw(it.st->get(start), V::Auto), a1 = is_kw(it.st->get(end), V::Auto);
                if (!a0 && !a1) return false;
                free = std::max(0.0, free);
                d = a0 && a1 ? free / 2 : a0 ? free : 0;
                return true;
            };
            auto_margins(P::MarginLeft, P::MarginRight, p.aw - mb.w, p.dx);
            bool vm = auto_margins(P::MarginTop, P::MarginBottom, p.ah - mb.h, p.dy);
            const Value &as = it.st->get(P::AlignSelf);
            p.baseline = !vm && is_baseline_value(as.kind == ValueKind::Keyword && as.id == V::Auto ? s.get(P::AlignItems) : as);
            if (p.baseline) {
                double base;
                const ComputedStyle *bst;
                ElementHandle bn;
                p.base_off = first_baseline(bx, base, bst, bn) ? base - mb.y : bx.border.bottom() - mb.y; /* synthesized: the border-box bottom */
                auto [at, fresh] = row_base.emplace(it.start[0], p.base_off);
                if (!fresh) at->second = std::max(at->second, p.base_off);
            }
        }
        for (size_t k = 0; k < g.items.size(); k++) {
            GItem &it = g.items[k];
            Placing &p = pl[k];
            if (p.baseline) p.dy = row_base[it.start[0]] - p.base_off;
            LayoutBox &bx = *it.box;
            Rect mb = bx.margin_box();
            translate(bx, p.ax0 + std::max(0.0, p.dx) - mb.x, p.ay0 + std::max(0.0, p.dy) - mb.y);
            b.children.push_back(std::move(it.box));
        }
        flow.cursor = top + axis_total(g.ax[0]);
        return true;
    }

    /* ---- flexbox (css-flexbox-1 9), without baseline alignment and fragmentation ---- */

    struct FItem {
        ElementHandle el = nullptr;
        const ComputedStyle *st = nullptr;
        std::vector<ElementHandle> nodes; /* an anonymous item: its text */
        bool anon = false;
        double m[4] = { 0, 0, 0, 0 };     /* physical margins: top, right, bottom, left */
        bool ma[4] = { false, false, false, false };
        double pb_main = 0, pb_cross = 0;
        double base = 0, minv = 0, maxv = kInf, hyp = 0, main = 0; /* content-box main sizes */
        double grow = 0, shrink = 1;
        long order = 0;
        bool frozen = false, violated = false;
        std::unique_ptr<LayoutBox> box;
        double bm = 0, bc = 0;            /* border-box main and cross size */
        double ms = 0, me = 0, cs = 0, ce = 0; /* margins on the main/cross start and end (auto as 0) */
        bool msa = false, mea = false, csa = false, cea = false;
        double m_off = 0, c_off = 0;      /* border-box offsets, in flow-relative axes */
        double asc = 0;                   /* row, align-self: baseline: margin-box top to first baseline */
        bool base_aligned = false;
    };

    struct FLine {
        std::vector<size_t> items;
        double main_extent = 0; /* outer sizes plus gaps */
        double base = 0;        /* the line's shared baseline, from the line's cross start */
        double cross = 0;
        double cross_off = 0;
    };

    bool flex_children(LayoutBox &b, ElementHandle el, const ComputedStyle &s, double cx, double cw, double cbh, Flow &flow)
    {
        const Value &dirv = s.get(P::FlexDirection);
        bool row = !(is_kw(dirv, V::Column) || is_kw(dirv, V::ColumnReverse));
        bool rev = is_kw(dirv, V::RowReverse) || is_kw(dirv, V::ColumnReverse);
        if (row && is_kw(s.get(P::Direction), V::Rtl)) rev = !rev;
        const Value &wrapv = s.get(P::FlexWrap);
        bool wrap = !is_kw(wrapv, V::Nowrap);
        bool wrap_rev = is_kw(wrapv, V::WrapReverse);
        double inner_main = row ? cw : cbh;
        double inner_cross = row ? cbh : cw;
        double main_gap = 0, cross_gap = 0;
        px_gap(s.get(row ? P::ColumnGap : P::RowGap), main_gap);
        px_gap(s.get(row ? P::RowGap : P::ColumnGap), cross_gap);
        if (s.get(row ? P::ColumnGap : P::RowGap).kind == ValueKind::Numeric && s.get(row ? P::ColumnGap : P::RowGap).unit == Unit::Percentage)
            main_gap = std::isnan(inner_main) ? 0 : inner_main * s.get(row ? P::ColumnGap : P::RowGap).number / 100;
        if (s.get(row ? P::RowGap : P::ColumnGap).kind == ValueKind::Numeric && s.get(row ? P::RowGap : P::ColumnGap).unit == Unit::Percentage)
            cross_gap = std::isnan(inner_cross) ? 0 : inner_cross * s.get(row ? P::RowGap : P::ColumnGap).number / 100;
        double content_top = flow.cursor;

        /* the items: element children, and runs of text as anonymous items */
        std::vector<FItem> items;
        std::vector<ElementHandle> text;
        auto flush_text = [&] {
            bool any = false;
            for (ElementHandle t : text) any |= !all_space(host.text(t));
            if (any) {
                FItem it;
                it.anon = true; it.st = &s; it.el = el; it.nodes = text;
                items.push_back(std::move(it));
            }
            text.clear();
        };
        each_node(el, [&](ElementHandle n) {
            if (host.is_text(n)) { text.push_back(n); return; }
            const ComputedStyle *cs = style_of(n);
            if (cs && display_of(*cs) != Disp::None && out_of_flow(*cs)) { add_abs(n, *cs, cx, content_top); return; }
            if (!cs || display_of(*cs) == Disp::None) return;
            flush_text();
            FItem it;
            it.el = n; it.st = cs;
            const Value &o = cs->get(P::Order);
            it.order = o.kind == ValueKind::Numeric ? static_cast<long>(o.number) : 0;
            items.push_back(std::move(it));
        });
        flush_text();
        if (items.empty()) return false;
        std::stable_sort(items.begin(), items.end(), [](const FItem &a, const FItem &c) { return a.order < c.order; });

        /* physical margin index of the main/cross start side */
        int main_start = row ? (rev ? 1 : 3) : (rev ? 2 : 0);
        int cross_start = row ? (wrap_rev ? 2 : 0) : (wrap_rev ? 1 : 3);
        auto opposite = [](int i) { return (i + 2) & 3; };

        auto align_of = [&](const FItem &it) -> V {
            V a = V::Auto;
            const Value &sv = it.anon ? s.get(P::AlignItems) : it.st->get(P::AlignSelf);
            if (sv.kind == ValueKind::Keyword) a = sv.id;
            if (a == V::Auto) {
                const Value &iv = s.get(P::AlignItems);
                a = iv.kind == ValueKind::Keyword ? iv.id : V::Normal;
            }
            return a == V::Normal ? V::Stretch : a;
        };

        auto lay = [&](FItem &it, double force_w, double force_h) {
            it.box = std::make_unique<LayoutBox>();
            it.box->margin.left = it.ma[3] ? 0 : it.m[3];
            it.box->margin.right = it.ma[1] ? 0 : it.m[1];
            Force f;
            f.w = force_w; f.h = force_h;
            Flow fl;
            block(*it.box, it.el, *it.st, cw, cbh, 0, fl, true, false, it.anon, &f, it.anon ? &it.nodes : nullptr);
        };

        /* 1. each item's flex base size and hypothetical main size */
        for (FItem &it : items) {
            const ComputedStyle &st = *it.st;
            LayoutBox tmp;
            if (!it.anon) {
                edges(st, cw, tmp);
                P ms_[4] = { P::MarginTop, P::MarginRight, P::MarginBottom, P::MarginLeft };
                for (int i = 0; i < 4; i++) {
                    it.ma[i] = is_kw(st.get(ms_[i]), V::Auto);
                    it.m[i] = it.ma[i] ? 0 : px(st.get(ms_[i]), cw);
                }
            }
            double pb_w = tmp.padding.horizontal() + tmp.border_width.horizontal();
            double pb_h = tmp.padding.vertical() + tmp.border_width.vertical();
            it.pb_main = row ? pb_w : pb_h;
            it.pb_cross = row ? pb_h : pb_w;
            it.ms = it.m[main_start]; it.me = it.m[opposite(main_start)];
            it.cs = it.m[cross_start]; it.ce = it.m[opposite(cross_start)];
            it.msa = it.ma[main_start]; it.mea = it.ma[opposite(main_start)];
            it.csa = it.ma[cross_start]; it.cea = it.ma[opposite(cross_start)];
            if (!it.anon) {
                const Value &g = st.get(P::FlexGrow), &sh = st.get(P::FlexShrink);
                it.grow = g.kind == ValueKind::Numeric ? std::max(0.0, g.number) : 0;
                it.shrink = sh.kind == ValueKind::Numeric ? std::max(0.0, sh.number) : 1;
            }
            bool border_box = !it.anon && is_kw(st.get(P::BoxSizing), V::BorderBox);
            auto to_content = [&](double v, double pb) { return std::max(0.0, border_box ? v - pb : v); };
            Intr in = it.anon ? nodes_intrinsic(it.nodes, el, s) : intrinsic(it.el, st);

            double content_main; /* the content size on the main axis */
            double spec_main = kNaN;
            bool has_spec = false;
            if (!it.anon) {
                double v;
                if (eval_math(st.get(row ? P::Width : P::Height), inner_main, v) && !std::isnan(v)) { spec_main = to_content(v, it.pb_main); has_spec = true; }
                else if (is_kw(st.get(row ? P::Width : P::Height), V::MinContent)) { spec_main = in.min; has_spec = row; }
                else if (is_kw(st.get(row ? P::Width : P::Height), V::MaxContent) || is_kw(st.get(row ? P::Width : P::Height), V::FitContent)) { spec_main = in.max; has_spec = row; }
            }
            double cross_w = kNaN; /* column: the item's border-box width, needed to measure its height */
            double content_h = kNaN;
            if (!row) {
                double avail = std::isnan(inner_cross) ? cw : inner_cross;
                double v, w_content;
                V al = align_of(it);
                if (!it.anon && eval_math(st.get(P::Width), cw, v) && !std::isnan(v)) w_content = to_content(v, it.pb_cross);
                else if (al == V::Stretch && !it.csa && !it.cea && !wrap) w_content = std::max(0.0, avail - it.cs - it.ce - it.pb_cross);
                else w_content = std::min(std::max(in.min, std::max(0.0, avail - it.cs - it.ce - it.pb_cross)), in.max);
                if (!it.anon) {
                    double mx, mn;
                    if (eval_math(st.get(P::MaxWidth), cw, mx) && !std::isnan(mx)) w_content = std::min(w_content, to_content(mx, it.pb_cross));
                    if (eval_math(st.get(P::MinWidth), cw, mn) && !std::isnan(mn)) w_content = std::max(w_content, to_content(mn, it.pb_cross));
                }
                cross_w = w_content + it.pb_cross;
                lay(it, cross_w, kNaN);
                content_h = std::max(0.0, it.box->border.h - it.pb_main);
                content_main = content_h;
            } else {
                content_main = in.max;
            }
            const Value &fb = it.anon ? Value() : st.get(P::FlexBasis);
            double v;
            if (!it.anon && fb.kind == ValueKind::Keyword && fb.id != V::Auto && fb.id != V::Content) it.base = content_main;
            else if (!it.anon && is_kw(fb, V::Auto) && has_spec) it.base = spec_main;
            else if (!it.anon && fb.kind != ValueKind::Keyword && eval_math(fb, inner_main, v) && !std::isnan(v)) it.base = to_content(v, it.pb_main);
            else if (!it.anon && has_spec && !is_kw(fb, V::Content)) it.base = spec_main;
            else it.base = content_main;

            /* min and max */
            if (it.anon) { it.minv = row ? in.min : content_h; it.maxv = kInf; }
            else {
                const Value &mn = st.get(row ? P::MinWidth : P::MinHeight), &mx = st.get(row ? P::MaxWidth : P::MaxHeight);
                double x;
                if (is_kw(mn, V::Auto)) {
                    bool clip = false;
                    for (P op : { P::OverflowX, P::OverflowY }) {
                        const Value &o = st.get(op);
                        if (o.kind == ValueKind::Keyword && o.id != V::Visible && o.id != V::Clip) clip = true;
                    }
                    double content_min = row ? in.min : content_h;
                    if (clip) it.minv = 0;
                    else it.minv = has_spec ? std::min(content_min, spec_main) : content_min;
                } else if (eval_math(mn, inner_main, x) && !std::isnan(x)) it.minv = to_content(x, it.pb_main);
                if (eval_math(mx, inner_main, x) && !std::isnan(x)) it.maxv = to_content(x, it.pb_main);
            }
            it.hyp = std::max(it.minv, std::min(it.base, it.maxv));
        }
        auto outer_main = [&](const FItem &it, double content) { return content + it.pb_main + it.ms + it.me; };

        /* 2. lines */
        std::vector<FLine> lines(1);
        {
            double used = 0;
            for (size_t i = 0; i < items.size(); i++) {
                double o = outer_main(items[i], items[i].hyp);
                FLine &l = lines.back();
                if (wrap && !std::isnan(inner_main) && !l.items.empty() && used + main_gap + o > inner_main + 0.001) {
                    lines.emplace_back();
                    used = 0;
                }
                FLine &cur = lines.back();
                used += (cur.items.empty() ? 0 : main_gap) + o;
                cur.items.push_back(i);
            }
        }

        /* 3. resolve flexible lengths */
        for (FLine &l : lines) {
            for (size_t i : l.items) items[i].main = items[i].hyp;
            if (std::isnan(inner_main)) continue;
            double gaps = main_gap * double(l.items.size() - 1);
            double sum_hyp = gaps;
            for (size_t i : l.items) sum_hyp += outer_main(items[i], items[i].hyp);
            bool growing = sum_hyp < inner_main;
            for (size_t i : l.items) {
                FItem &it = items[i];
                it.frozen = growing ? (it.grow == 0 || it.base > it.hyp) : (it.shrink == 0 || it.base < it.hyp);
                it.main = it.frozen ? it.hyp : it.base;
            }
            for (int guard = 0; guard < 64; guard++) {
                double used = gaps;
                int unfrozen = 0;
                double factors = 0;
                for (size_t i : l.items) {
                    FItem &it = items[i];
                    used += outer_main(it, it.frozen ? it.main : it.base);
                    if (!it.frozen) { unfrozen++; factors += growing ? it.grow : it.shrink * it.base; }
                }
                if (!unfrozen) break;
                double free = inner_main - used;
                if (growing && factors < 1) { double scaled = free * factors; if (std::fabs(scaled) < std::fabs(free)) free = scaled; }
                double total_violation = 0;
                for (size_t i : l.items) {
                    FItem &it = items[i];
                    if (it.frozen) continue;
                    double target = it.base;
                    if (factors > 0) target += growing ? free * it.grow / factors : free * (it.shrink * it.base) / factors;
                    double clamped = std::max(it.minv, std::min(target, it.maxv));
                    it.violated = clamped != target;
                    total_violation += clamped - target;
                    it.main = clamped;
                }
                for (size_t i : l.items) {
                    FItem &it = items[i];
                    if (it.frozen) continue;
                    if (total_violation == 0 || (total_violation > 0 && it.violated && it.main == it.minv) ||
                        (total_violation < 0 && it.violated && it.main == it.maxv))
                        it.frozen = true;
                }
                if (total_violation == 0) break;
            }
        }

        /* 4. lay the items out at their main sizes; their cross sizes follow */
        for (FItem &it : items) {
            double main_border = it.main + it.pb_main;
            if (row) {
                lay(it, main_border, kNaN);
                it.bm = it.box->border.w;
                it.bc = it.box->border.h;
            } else {
                it.box->border.h = main_border;
                it.bm = main_border;
                it.bc = it.box->border.w;
            }
        }

        /* 5. line cross sizes, align-content */
        double cross_total = 0;
        for (FLine &l : lines) {
            double m = 0, asc = 0, below = 0;
            bool any_base = false;
            for (size_t i : l.items) {
                FItem &it = items[i];
                if (row && !it.csa && !it.cea && align_of(it) == V::Baseline) {
                    double bl;
                    const ComputedStyle *fs = nullptr;
                    ElementHandle fn = nullptr;
                    it.asc = it.cs + (first_baseline(*it.box, bl, fs, fn) ? bl - it.box->border.y : it.bc);
                    it.base_aligned = true;
                    asc = std::max(asc, it.asc);
                    below = std::max(below, it.bc + it.cs + it.ce - it.asc);
                    any_base = true;
                } else {
                    m = std::max(m, it.bc + it.cs + it.ce);
                }
            }
            if (any_base) { l.base = asc; m = std::max(m, asc + below); }
            l.cross = m;
        }
        if (lines.size() == 1 && !wrap && !std::isnan(inner_cross)) lines[0].cross = inner_cross;
        else if (lines.size() == 1 && !std::isnan(inner_cross) && wrap) lines[0].cross = std::max(lines[0].cross, inner_cross);
        for (FLine &l : lines) cross_total += l.cross;
        cross_total += cross_gap * double(lines.size() - 1);
        double lead = 0, between = 0;
        if (!std::isnan(inner_cross) && lines.size() > 1) {
            double free = inner_cross - cross_total;
            const Value &acv = s.get(P::AlignContent);
            V ac = acv.kind == ValueKind::Keyword ? acv.id : V::Normal;
            if (ac == V::Normal || ac == V::Stretch) { if (free > 0) for (FLine &l : lines) l.cross += free / double(lines.size()); }
            else if (ac == V::FlexEnd || ac == V::End) lead = std::max(0.0, free);
            else if (ac == V::Center) lead = std::max(0.0, free) / 2;
            else if (ac == V::SpaceBetween && free > 0) between = free / double(lines.size() - 1);
            else if (ac == V::SpaceAround && free > 0) { between = free / double(lines.size()); lead = between / 2; }
            else if (ac == V::SpaceEvenly && free > 0) { between = free / double(lines.size() + 1); lead = between; }
            cross_total = inner_cross;
        } else if (!std::isnan(inner_cross)) {
            cross_total = inner_cross;
        }
        {
            double off = lead;
            for (FLine &l : lines) { l.cross_off = off; off += l.cross + cross_gap + between; }
        }

        /* 6. main-axis positions: auto margins, then justify-content */
        double main_total = std::isnan(inner_main) ? 0 : inner_main;
        for (FLine &l : lines) {
            double sum = main_gap * double(l.items.size() - 1);
            for (size_t i : l.items) {
                const FItem &it = items[i];
                sum += it.bm + it.ms + it.me;
            }
            l.main_extent = sum;
            if (std::isnan(inner_main)) main_total = std::max(main_total, sum);
        }
        for (FLine &l : lines) {
            double free = std::max(0.0, main_total - l.main_extent);
            double auto_share = 0;
            int autos = 0;
            for (size_t i : l.items) autos += int(items[i].msa) + int(items[i].mea);
            if (autos) { auto_share = free / autos; free = 0; }
            const Value &jv = s.get(P::JustifyContent);
            V jc = jv.kind == ValueKind::Keyword ? jv.id : V::Normal;
            double lead_m = 0, gap_extra = 0;
            size_t n = l.items.size();
            if (jc == V::FlexEnd || jc == V::End || jc == V::Right) lead_m = free;
            else if (jc == V::Center) lead_m = free / 2;
            else if (jc == V::SpaceBetween && n > 1) gap_extra = free / double(n - 1);
            else if (jc == V::SpaceAround) { gap_extra = free / double(n); lead_m = gap_extra / 2; }
            else if (jc == V::SpaceEvenly) { gap_extra = free / double(n + 1); lead_m = gap_extra; }
            double pos = lead_m;
            for (size_t i : l.items) {
                FItem &it = items[i];
                if (it.msa) it.ms = auto_share;
                if (it.mea) it.me = auto_share;
                it.m_off = pos + it.ms;
                pos += it.ms + it.bm + it.me + main_gap + gap_extra;
            }
            /* cross: align-self, auto margins */
            for (size_t i : l.items) {
                FItem &it = items[i];
                double room = l.cross - it.bc - it.cs - it.ce;
                double off = it.cs;
                if (it.csa || it.cea) {
                    double r = std::max(0.0, room);
                    if (it.csa && it.cea) { it.cs = r / 2; it.ce = r / 2; }
                    else if (it.csa) it.cs = r;
                    else it.ce = r;
                    off = it.cs;
                } else if (it.base_aligned) {
                    off = l.base - it.asc + it.cs;
                } else {
                    switch (align_of(it)) {
                    case V::FlexEnd: case V::End: case V::SelfEnd: off = it.cs + room; break;
                    case V::Center: off = it.cs + room / 2; break;
                    case V::Stretch: {
                        bool auto_cross = it.anon || is_kw(it.st->get(row ? P::Height : P::Width), V::Auto);
                        if (auto_cross && row) { double target = l.cross - it.cs - it.ce; if (target > it.bc) { it.box->border.h = target; it.bc = target; } }
                        break;
                    }
                    default: break;
                    }
                }
                it.c_off = l.cross_off + off;
            }
        }

        /* 7. to physical coordinates, and into the box tree */
        double content_h_total = row ? cross_total : main_total;
        double main_len = main_total, cross_len = cross_total;
        for (FItem &it : items) {
            double mo = it.m_off, co = it.c_off;
            double fx, fy;
            if (row) {
                fx = rev ? main_len - mo - it.bm : mo;
                fy = wrap_rev ? cross_len - co - it.bc : co;
            } else {
                fy = rev ? main_len - mo - it.bm : mo;
                fx = wrap_rev ? cross_len - co - it.bc : co;
            }
            /* physical margins as resolved (auto ones took their share) */
            int ms_i = main_start, me_i = opposite(main_start), cs_i = cross_start, ce_i = opposite(cross_start);
            double *phys[4] = { &it.box->margin.top, &it.box->margin.right, &it.box->margin.bottom, &it.box->margin.left };
            *phys[ms_i] = it.ms; *phys[me_i] = it.me; *phys[cs_i] = it.cs; *phys[ce_i] = it.ce;
            translate(*it.box, cx + fx - it.box->border.x, content_top + fy - it.box->border.y);
            b.children.push_back(std::move(it.box));
        }
        flow.cursor = content_top + content_h_total;
        return true;
    }

    /* ---- inline formatting ---- */

    struct Placed { Item item; double x; };

    /* UAX #9 on one line: resolve each item's level and put the items in visual order (L2) */
    /* unicode-bidi of an inline box as the explicit bidi classes its start and end stand for */
    static void bidi_controls(const ComputedStyle &st, bool open, std::vector<BidiClass> &out)
    {
        const Value &ub = st.get(P::UnicodeBidi);
        if (ub.kind != ValueKind::Keyword) return;
        bool rtl = is_kw(st.get(P::Direction), V::Rtl);
        switch (ub.id) {
        case V::Isolate: out.push_back(open ? (rtl ? BidiClass::RLI : BidiClass::LRI) : BidiClass::PDI); break;
        case V::Embed: out.push_back(open ? (rtl ? BidiClass::RLE : BidiClass::LRE) : BidiClass::PDF); break;
        case V::BidiOverride: out.push_back(open ? (rtl ? BidiClass::RLO : BidiClass::LRO) : BidiClass::PDF); break;
        case V::IsolateOverride:
            if (open) { out.push_back(rtl ? BidiClass::RLI : BidiClass::LRI); out.push_back(rtl ? BidiClass::RLO : BidiClass::LRO); }
            else { out.push_back(BidiClass::PDF); out.push_back(BidiClass::PDI); }
            break;
        case V::Plaintext: out.push_back(open ? BidiClass::FSI : BidiClass::PDI); break;
        default: break;
        }
    }

    /* `carried`: inline boxes open since an earlier line (their start's controls lead this line) */
    void reorder_bidi(std::vector<Placed> &line, bool para_rtl, const std::vector<Item> &carried)
    {
        bool any = para_rtl;
        for (const Item &o : carried) if (o.style && !is_kw(o.style->get(P::UnicodeBidi), V::Normal)) any = true;
        for (const Placed &p : line) {
            if (p.item.kind == Item::Open && p.item.style && !is_kw(p.item.style->get(P::UnicodeBidi), V::Normal)) any = true;
            if (p.item.kind != Item::Word) continue;
            std::vector<std::pair<size_t, uint32_t>> cps;
            code_points(p.item.text, cps);
            for (auto &c : cps) if (bidi_is_rtl_char(c.second) || (c.second >= 0x202A && c.second <= 0x202E) || (c.second >= 0x2066 && c.second <= 0x2069)) { any = true; break; }
            if (any) break;
        }
        if (!any || line.empty()) return;
        std::vector<BidiClass> classes;
        std::vector<uint32_t> chars; /* the code point of each class, 0 for item boundaries */
        std::vector<size_t> first(line.size()), count(line.size());
        std::vector<std::vector<std::pair<size_t, uint32_t>>> word_cps(line.size());
        bool plaintext = false;
        BidiClass seen = BidiClass::ON;
        for (const Item &o : carried) if (o.style) bidi_controls(*o.style, true, classes);
        for (size_t k = 0; k < line.size(); k++) {
            const Item &it = line[k].item;
            first[k] = classes.size();
            if (it.kind == Item::Word) {
                code_points(it.text, word_cps[k]);
                for (auto &c : word_cps[k]) {
                    BidiClass bc = bidi_class(c.second);
                    if (seen == BidiClass::ON && (bc == BidiClass::L || bc == BidiClass::R || bc == BidiClass::AL)) seen = bc;
                    chars.resize(classes.size(), 0);
                    chars.push_back(c.second);
                    classes.push_back(bc);
                }
                if (it.style && is_kw(it.style->get(P::UnicodeBidi), V::Plaintext)) plaintext = true;
            } else if (it.kind == Item::Space) classes.push_back(BidiClass::WS);
            else if ((it.kind == Item::Open || it.kind == Item::Close) && it.style) {
                bidi_controls(*it.style, it.kind == Item::Open, classes);
                if (classes.size() == first[k]) classes.push_back(BidiClass::BN);
            } else classes.push_back(BidiClass::ON);
            count[k] = classes.size() - first[k];
        }
        uint8_t base = para_rtl ? 1 : 0;
        if (plaintext && seen != BidiClass::ON) base = seen == BidiClass::L ? 0 : 1;
        chars.resize(classes.size(), 0);
        std::vector<uint8_t> lv = bidi_levels(classes, base, &chars);
        /* a word whose characters resolve to different levels splits there (an isolate or a direction change
           inside a word) */
        std::vector<Placed> split;
        std::vector<uint8_t> item_level;
        split.reserve(line.size());
        for (size_t k = 0; k < line.size(); k++) {
            Placed &p = line[k];
            if (count[k] == 0) { split.push_back(p); item_level.push_back(base); continue; }
            if (p.item.kind != Item::Word) {
                split.push_back(p);
                item_level.push_back(lv[first[k]]);
                split.back().item.level = item_level.back();
                continue;
            }
            const auto &cps = word_cps[k];
            size_t piece = 0;
            for (size_t j = 1; j <= cps.size(); j++) {
                if (j < cps.size() && lv[first[k] + j] == lv[first[k] + piece]) continue;
                size_t b0 = cps[piece].first, b1 = j < cps.size() ? cps[j].first : p.item.text.size();
                Placed q = p;
                if (piece != 0 || j != cps.size()) {
                    q.item.text = p.item.text.substr(b0, b1 - b0);
                    q.item.width = host.measure_text(q.item.text, *p.item.style);
                    if (piece) q.item.glue = true;
                }
                q.item.level = lv[first[k] + piece];
                split.push_back(std::move(q));
                item_level.push_back(lv[first[k] + piece]);
                piece = j;
            }
        }
        line = std::move(split);
        std::vector<size_t> order = bidi_visual_order(item_level);
        std::vector<Placed> out;
        out.reserve(line.size());
        double x0 = line.front().x, x = x0;
        for (size_t idx : order) {
            Placed p = line[idx];
            p.x = x;
            x += p.item.width;
            out.push_back(std::move(p));
        }
        line = std::move(out);
    }

    bool inline_content(LayoutBox &b, ElementHandle el, const ComputedStyle &s, double cx, double cw, Flow &flow,
                        const std::vector<ElementHandle> *nodes)
    {
        Collect c;
        c.atom_avail = cw;
        static_x = cx; static_y = flow.cursor + flow.acc.value();
        /* taken before collecting: atoms laid out while collecting must not see them */
        const std::string *fill = pseudo_fill;
        ElementHandle before = run_before, after = run_after;
        pseudo_fill = nullptr;
        run_before = run_after = nullptr;
        if (fill) {
            if (!fill->empty()) add_text(c, *fill, s, el);
        } else if (nodes) {
            if (before) generated(c, before, StyledPseudo::Before);
            for (ElementHandle n : *nodes) collect_node(c, n, el, s);
            if (after) generated(c, after, StyledPseudo::After);
        } else {
            if (el && !b.anonymous && is_kw(s.get(P::Display), V::ListItem) && is_kw(s.get(P::ListStylePosition), V::Inside)) {
                const ComputedStyle *mst = &s;
                std::string mt = marker_for(el, s, mst);
                if (!mt.empty()) add_text(c, mt, *mst, el);
            }
            generated(c, el, StyledPseudo::Before);
            each_node(el, [&](ElementHandle n) { collect_node(c, n, el, s); });
            generated(c, el, StyledPseudo::After);
        }
        for (auto &a : atom_store) b.atoms.push_back(std::move(a));
        atom_store.clear();
        if (c.items.empty()) return false;

        FontMetrics sm = metrics(s);
        double sl = line_height_px(s, sm);
        double strut_above = sm.ascent + (sl - (sm.ascent + sm.descent)) / 2;
        double strut_below = sm.descent + (sl - (sm.ascent + sm.descent)) / 2;
        bool rtl = is_kw(s.get(P::Direction), V::Rtl);
        const Value &ta = s.get(P::TextAlign);
        /* 0 start/left, 1 center, 2 end/right, 3 justify (spread over the spaces) */
        auto align_of_kw = [&](V id, double dflt) -> double {
            switch (id) {
            case V::Center: return 1;
            case V::Right: return 2;
            case V::Left: return 0;
            case V::End: return rtl ? 0 : 2;
            case V::Start: return rtl ? 2 : 0;
            case V::Justify: return 3;
            default: return dflt;
            }
        };
        double align = ta.kind == ValueKind::Keyword ? align_of_kw(ta.id, 0) : 0;
        /* the last line, and a line before a forced break: text-align-last (auto: like text-align, but start for justify) */
        double align_last = align == 3 ? 0 : align;
        {
            const Value &tl = s.get(P::TextAlignLast);
            if (tl.kind == ValueKind::Keyword && tl.id != V::Auto) align_last = align_of_kw(tl.id, align_last);
        }
        if (is_kw(s.get(P::TextJustify), V::None)) { if (align == 3) align = 0; if (align_last == 3) align_last = 0; }
        bool soft_break = false; /* the line being finished ends where it wrapped */
        double indent = 0;
        eval_math(s.get(P::TextIndent), cw, indent);

        std::vector<Placed> line;
        double x = 0;
        bool first_line = true, line_has_content = false;
        double line_start = first_line ? indent : 0;
        double lx = 0, lw = cw; /* the current line's inset and width, narrowed by floats */
        auto line_top = [&] { return flow.cursor + flow.acc.value(); };
        auto refit = [&] {
            lx = 0; lw = cw;
            if (floats.empty()) return;
            double L, R;
            fit(line_top(), strut_above + strut_below, cx, cx + cw, L, R, true);
            lx = L - cx; lw = std::max(0.0, R - L);
        };
        std::vector<std::pair<ElementHandle, const ComputedStyle *>> deferred; /* floats met on a line that has content */
        auto place_deferred = [&] {
            for (auto &d : deferred) place_float(b, d.first, *d.second, cx, cw, line_top());
            deferred.clear();
            refit();
        };
        refit();

        std::vector<Item> open_inlines; /* inline boxes still open at the end of the last line */
        auto finish = [&](bool force_empty) {
            while (!line.empty() && line.back().item.kind == Item::Space) { x -= line.back().item.width; line.pop_back(); }
            if (line.empty() && !force_empty) return;
            /* per alignment group: extent above and below its baseline; group 0 is the line's own */
            struct GE { uint32_t g; double a, b, base; };
            std::vector<GE> ge{ { 0, strut_above, strut_below, 0 } };
            auto group_of = [&](uint32_t g) -> GE & {
                for (GE &e : ge) if (e.g == g) return e;
                ge.push_back({ g, -kInf, -kInf, 0 });
                return ge.back();
            };
            for (Placed &p : line) {
                const Item &i = p.item;
                if (i.kind == Item::Word || i.kind == Item::Space) {
                    FontMetrics m = metrics(*i.style);
                    double l = line_height_px(*i.style, m);
                    double half = (l - (m.ascent + m.descent)) / 2;
                    GE &e = group_of(i.group);
                    e.a = std::max(e.a, m.ascent + half + i.shift);
                    e.b = std::max(e.b, m.descent + half - i.shift);
                } else if (i.kind == Item::Atom) {
                    GE &e = group_of(i.group);
                    e.a = std::max(e.a, i.box->margin_box().h + i.shift);
                    e.b = std::max(e.b, -i.shift);
                }
            }
            double above = ge[0].a, below = ge[0].b;
            /* the line box grows to hold top/bottom subtrees taller than the baseline group (css2 10.8) */
            for (int pass = 1; pass <= 2; pass++)
                for (size_t k = 1; k < ge.size(); k++) {
                    if (va_modes[ge[k].g] != pass) continue;
                    double need = ge[k].a + ge[k].b;
                    if (need > above + below) { if (pass == 1) below = need - above; else above = need - below; }
                }
            reorder_bidi(line, rtl, open_inlines);
            flow.resolve();
            double used = x;
            double a = soft_break ? align : align_last;
            soft_break = false;
            bool justified = false;
            if (a == 3) {
                /* justify: the free space goes to the spaces between words */
                size_t gaps = 0;
                bool seen = false;
                for (const Placed &p : line) {
                    if (p.item.kind == Item::Space && seen) gaps++;
                    if (p.item.kind == Item::Word || p.item.kind == Item::Atom) seen = true;
                }
                double free = lw - used;
                if (gaps > 0 && free > 0) {
                    double extra = free / double(gaps), shift = 0;
                    seen = false;
                    for (Placed &p : line) {
                        p.x += shift;
                        if (p.item.kind == Item::Space && seen) { p.item.width += extra; shift += extra; }
                        if (p.item.kind == Item::Word || p.item.kind == Item::Atom) seen = true;
                    }
                    used = lw;
                    justified = true;
                }
                a = 0;
            }
            double off = a == 1 ? (lw - used) / 2 : a == 2 ? lw - used : 0;
            if (off < 0 || (a != 0 && used > lw)) off = 0;
            if (rtl && a == 0) off = 0;
            LineBox lb;
            lb.rect = { cx + lx, flow.cursor, lw, above + below };
            lb.baseline = flow.cursor + above;
            for (GE &e : ge)
                e.base = e.g == 0 ? lb.baseline : va_modes[e.g] == 1 ? flow.cursor + e.a : flow.cursor + above + below - e.b;
            auto base_of = [&](const Item &i) {
                for (GE &e : ge) if (e.g == i.group) return e.base - i.shift;
                return lb.baseline - i.shift;
            };
            /* inline boxes: a fragment per box on this line, from its Open (or the line start) to its Close (or the
               line end); the border box sits around its font's ascent and descent at its baseline */
            bool has_inline = false;
            for (const Item &o : open_inlines) has_inline = has_inline || o.paints;
            for (size_t k = 0; k < line.size() && !has_inline; k++) has_inline = line[k].item.kind == Item::Open && line[k].item.paints;
            if (!has_inline) {
                /* nothing to paint here: just keep track of which boxes stay open */
                for (Placed &p : line) {
                    if (p.item.kind == Item::Open) open_inlines.push_back(p.item);
                    else if (p.item.kind == Item::Close && !open_inlines.empty()) open_inlines.pop_back();
                }
            } else {
                auto fragment = [&](const Item &o, double x0, double x1, bool first, bool last) {
                    const ComputedStyle &st = *o.style;
                    FontMetrics m = metrics(st);
                    auto len = [&](P p) { double v = px(st.get(p), 0); return std::max(0.0, v); };
                    double top = base_of(o) - m.ascent - len(P::PaddingTop) - len(P::BorderTopWidth);
                    double h = m.ascent + m.descent + len(P::PaddingTop) + len(P::PaddingBottom) + len(P::BorderTopWidth) + len(P::BorderBottomWidth);
                    InlineFragment f;
                    f.rect = { x0, top, std::max(0.0, x1 - x0), h };
                    f.style = &st; f.node = o.node; f.first = first; f.last = last;
                    if (is_kw(st.get(P::BoxDecorationBreak), V::Clone) || is_kw(st.get(P::WebkitBoxDecorationBreak), V::Clone))
                        f.first = f.last = true; /* every fragment drawn whole */
                    return f;
                };
                double line_x0 = cx + lx + off, line_x1 = cx + lx + off + used;
                constexpr size_t kNone = SIZE_MAX; /* a box that paints nothing has no fragment */
                std::vector<std::pair<Item, size_t>> stack; /* open boxes and their fragment's slot */
                for (const Item &o : open_inlines) {
                    stack.push_back({ o, o.paints ? lb.inlines.size() : kNone });
                    if (o.paints) lb.inlines.push_back(fragment(o, line_x0, line_x0, false, false));
                }
                for (Placed &p : line) {
                    const Item &i = p.item;
                    double px_ = cx + lx + off + p.x;
                    if (i.kind == Item::Open) {
                        stack.push_back({ i, i.paints ? lb.inlines.size() : kNone });
                        if (i.paints) {
                            double ml = px(i.style->get(P::MarginLeft), 0);
                            lb.inlines.push_back(fragment(i, px_ + ml, px_ + ml, true, false));
                        }
                    } else if (i.kind == Item::Close && !stack.empty()) {
                        if (stack.back().second != kNone) {
                            double mr = px(i.style->get(P::MarginRight), 0);
                            InlineFragment &f = lb.inlines[stack.back().second];
                            f.rect.w = std::max(0.0, px_ + i.width - mr - f.rect.x);
                            f.last = true;
                        }
                        stack.pop_back();
                    }
                }
                open_inlines.clear();
                for (auto &[o, slot] : stack) { /* continues on the next line */
                    if (slot != kNone) {
                        InlineFragment &f = lb.inlines[slot];
                        f.rect.w = std::max(0.0, line_x1 - f.rect.x);
                    }
                    open_inlines.push_back(o);
                }
            }
            TextRun *cur = nullptr;
            for (Placed &p : line) {
                const Item &i = p.item;
                double px_ = cx + lx + off + p.x;
                if (justified && i.kind == Item::Space) { cur = nullptr; continue; } /* each word placed on its own */
                if (i.kind == Item::Word || i.kind == Item::Space) {
                    bool odd = i.level % 2 == 1;
                    if (!cur || odd || cur->rtl || cur->style != i.style || cur->node != i.node || cur->deco != i.deco || cur->deco_style != i.deco_style ||
                        std::fabs(cur->baseline - base_of(i)) > 1e-9 || cur->upright != i.upright || cur->combine || i.combine) {
                        TextRun r;
                        r.x = px_; r.style = i.style; r.node = i.node; r.baseline = base_of(i);
                        r.upright = i.upright; r.combine = i.combine;
                        r.deco = i.deco; r.deco_style = i.deco_style; r.rtl = odd;
                        FontMetrics m = metrics(*i.style);
                        r.ascent = m.ascent; r.descent = m.descent;
                        lb.runs.push_back(std::move(r));
                        cur = &lb.runs.back();
                    }
                    cur->text += i.kind == Item::Space ? std::string(" ") : i.text;
                    cur->width += i.width;
                } else {
                    cur = nullptr;
                    if (i.kind == Item::Atom) {
                        LayoutBox *a = i.box;
                        Rect mb = a->margin_box();
                        translate(*a, px_ - mb.x, base_of(i) - mb.bottom());
                        lb.atoms.push_back(a);
                    }
                }
            }
            b.lines.push_back(std::move(lb));
            flow.cursor += above + below;
            line.clear();
            x = 0;
            first_line = false;
            line_has_content = false;
            line_start = 0;
            refit();
            place_deferred();
        };

        x = line_start;
        for (Item &it : c.items) {
            switch (it.kind) {
            case Item::Break:
                finish(true);
                x = line_start;
                break;
            case Item::Space:
                if (!line_has_content && it.collapsible) break;
                line.push_back({ it, x });
                x += it.width;
                break;
            case Item::Open: case Item::Close:
                line.push_back({ it, x });
                x += it.width;
                break;
            case Item::Float:
                if (line_has_content) deferred.push_back({ it.node, it.style });
                else { place_float(b, it.node, *it.style, cx, cw, line_top()); refit(); }
                break;
            case Item::Word: case Item::Atom: {
                bool wrap = it.kind == Item::Atom || it.can_wrap;
                Item cur = it; /* may be split below */
                if (!line_has_content && !floats.empty() && lw < cw) {
                    /* no room for it beside the floats: go down to where there is */
                    for (int guard = 0; guard < 64 && x + cur.width > lw + 0.001; guard++) {
                        double top = line_top(), nb = next_float_bottom(top);
                        if (nb <= top) break;
                        flow.resolve();
                        flow.cursor = nb;
                        refit();
                    }
                }
                /* the break goes before the item when it may, else before the unbreakable run it ends */
                if (wrap && line_has_content && x + cur.width > lw + 0.001) {
                    size_t at = line.size();
                    if (cur.kind == Item::Word && cur.glue) {
                        size_t k = line.size();
                        while (k > 0) {
                            const Item &li = line[k - 1].item;
                            if (li.kind == Item::Space || li.kind == Item::Break) break;
                            k--;
                            if ((li.kind == Item::Word && !li.glue) || li.kind == Item::Atom) break;
                        }
                        at = k;
                        bool before = false;
                        for (size_t j = 0; j < at; j++) if (line[j].item.kind == Item::Word || line[j].item.kind == Item::Atom) before = true;
                        if (!before) at = line.size(); /* the run is the whole line: nothing earlier to break at */
                    }
                    if (at > 0 && at <= line.size() && (at < line.size() || !(cur.kind == Item::Word && cur.glue))) {
                        while (at > 0 && line[at - 1].item.kind == Item::Open) at--;
                        std::vector<Placed> carry(line.begin() + long(at), line.end());
                        line.resize(at);
                        for (Placed &p : carry) x -= p.item.width;
                        while (!line.empty() && line.back().item.kind == Item::Space) { x -= line.back().item.width; line.pop_back(); }
                        if (!line.empty() && line.back().item.kind == Item::Word && line.back().item.hyphen) {
                            Item &h = line.back().item; /* broken at a soft hyphen: show it */
                            h.text += "-";
                            h.width = host.measure_text(h.text, *h.style);
                        }
                        soft_break = true;
                        finish(false);
                        x = line_start;
                        for (Placed &p : carry) { p.x = x; x += p.item.width; line.push_back(p); }
                    }
                }
                /* a word wider than the line, where it may be broken anywhere (overflow-wrap) */
                while (cur.kind == Item::Word && cur.brk && wrap && x + cur.width > lw + 0.001 && cur.text.size() > 1) {
                    std::vector<std::pair<size_t, uint32_t>> cps;
                    code_points(cur.text, cps);
                    if (cps.size() < 2) break;
                    size_t fit = 0;
                    double fitw = 0;
                    for (size_t k = 1; k < cps.size(); k++) {
                        std::string piece = cur.text.substr(0, cps[k].first);
                        double w = host.measure_text(piece, *cur.style);
                        if (x + w > lw + 0.001) break;
                        fit = k; fitw = w;
                    }
                    if (fit == 0) {
                        if (!line.empty() && line_has_content) { /* nothing fits here: start a fresh line first */
                            while (!line.empty() && line.back().item.kind == Item::Space) { x -= line.back().item.width; line.pop_back(); }
                            soft_break = true;
                            finish(false);
                            x = line_start;
                            continue;
                        }
                        fit = 1;
                        fitw = host.measure_text(cur.text.substr(0, cps[1].first), *cur.style);
                    }
                    Item head = cur;
                    head.text = cur.text.substr(0, cps[fit].first);
                    head.width = fitw;
                    cur.text = cur.text.substr(cps[fit].first);
                    cur.width = host.measure_text(cur.text, *cur.style);
                    cur.glue = false;
                    line.push_back({ head, x });
                    x += head.width;
                    line_has_content = true;
                    soft_break = true;
                    finish(false);
                    x = line_start;
                }
                line.push_back({ cur, x });
                x += cur.width;
                line_has_content = true;
                break;
            }
            }
        }
        if (!line.empty() || line_has_content) finish(false);
        place_deferred();

        /* line-clamp (max-lines) / -webkit-line-clamp: only the first lines, the last of them ending in an ellipsis */
        int clamp = 0;
        {
            const Value &ml = s.get(P::MaxLines), &wl = s.get(P::WebkitLineClamp);
            if (ml.kind == ValueKind::Numeric && ml.number >= 1) clamp = int(ml.number);
            else if (wl.kind == ValueKind::Numeric && wl.number >= 1) clamp = int(wl.number);
        }
        if (clamp > 0 && b.lines.size() > size_t(clamp)) {
            b.lines.resize(size_t(clamp));
            flow.cursor = b.lines.back().rect.bottom();
            ellipsize(b.lines.back(), cx + cw, "\xE2\x80\xA6", s, true);
        }
        /* text-overflow: a line running past the end of a box that clips its overflow ends in an ellipsis (or the
           given string) at the edge */
        {
            const Value &to = s.get(P::TextOverflow);
            const Value &end = to.kind == ValueKind::List && to.items.size() == 2 ? to.items[1] : to;
            std::string mark = is_kw(end, V::Ellipsis) ? "\xE2\x80\xA6" : end.kind == ValueKind::String ? end.text : "";
            const Value &ox = s.get(P::OverflowX);
            if (!mark.empty() && !(ox.kind == ValueKind::Keyword && ox.id == V::Visible))
                for (LineBox &l : b.lines) ellipsize(l, cx + cw, mark, s, false);
        }
        return !b.lines.empty();
    }

    /* cuts a line's content to end before `limit` followed by `mark` (always, with `force`; else only when the
       content runs past the limit). Left-to-right lines. */
    void ellipsize(LineBox &l, double limit, const std::string &mark, const ComputedStyle &s, bool force)
    {
        double end = l.rect.x;
        for (const TextRun &r : l.runs) end = std::max(end, r.x + r.width);
        for (const LayoutBox *a : l.atoms) end = std::max(end, a->margin_box().right());
        if (!force && end <= limit + 0.01) return;
        const ComputedStyle &ms = l.runs.empty() ? s : *l.runs.back().style;
        double mw = host.measure_text(mark, ms);
        double room = force && end + mw <= limit ? end : limit - mw;
        std::vector<TextRun> kept;
        double x_end = l.rect.x;
        for (TextRun &r : l.runs) {
            if (r.x >= room - 0.01) break;
            if (r.x + r.width > room + 0.01) {
                std::vector<std::pair<size_t, uint32_t>> cps;
                code_points(r.text, cps);
                size_t keep = 0;
                double w = 0;
                for (size_t k = 1; k <= cps.size(); k++) {
                    size_t e = k < cps.size() ? cps[k].first : r.text.size();
                    double pw = host.measure_text(std::string_view(r.text).substr(0, e), *r.style);
                    if (r.x + pw > room + 0.01) break;
                    keep = e; w = pw;
                }
                if (keep == 0) break;
                r.text.resize(keep);
                r.width = w;
            }
            x_end = r.x + r.width;
            kept.push_back(r);
        }
        l.runs = std::move(kept);
        std::vector<LayoutBox *> atoms;
        for (LayoutBox *a : l.atoms)
            if (a->margin_box().right() <= room + 0.01) { atoms.push_back(a); x_end = std::max(x_end, a->margin_box().right()); }
        l.atoms = std::move(atoms);
        TextRun m;
        m.text = mark;
        m.x = x_end;
        m.width = mw;
        m.baseline = l.baseline;
        m.style = &ms;
        m.node = l.runs.empty() ? nullptr : l.runs.back().node;
        FontMetrics fm = metrics(ms);
        m.ascent = fm.ascent; m.descent = fm.descent;
        l.runs.push_back(std::move(m));
    }
};

} // namespace

bool resolve_length(const Value &v, double base, double &out) { return eval_math(v, base, out); }

namespace {
void stick(LayoutBox &b, const LayoutBox *parent, const Rect &port)
{
    if (b.sticky.on) {
        if (b.sticky.dx != 0 || b.sticky.dy != 0) translate(b, -b.sticky.dx, -b.sticky.dy);
        b.sticky.dx = b.sticky.dy = 0;
        Rect r = b.border;
        double dx = 0, dy = 0;
        const LayoutBox::Sticky &st = b.sticky;
        if (!std::isnan(st.top) && port.y + st.top > r.y) dy = port.y + st.top - r.y;
        if (!std::isnan(st.bottom) && r.bottom() > port.bottom() - st.bottom && std::isnan(st.top)) dy = port.bottom() - st.bottom - r.bottom();
        if (!std::isnan(st.left) && port.x + st.left > r.x) dx = port.x + st.left - r.x;
        if (!std::isnan(st.right) && r.right() > port.right() - st.right && std::isnan(st.left)) dx = port.right() - st.right - r.right();
        if (parent) {
            Rect cb = parent->content();
            dy = std::min(dy, cb.bottom() - r.bottom() - b.margin.bottom);
            dy = std::max(dy, std::min(0.0, cb.y - r.y + b.margin.top));
            dx = std::min(dx, cb.right() - r.right() - b.margin.right);
            dx = std::max(dx, std::min(0.0, cb.x - r.x + b.margin.left));
            if (dy < 0 && st.top >= 0 && !std::isnan(st.top)) dy = 0; /* never moves up past its place for a top inset */
        }
        if (dx != 0 || dy != 0) {
            translate(b, dx, dy);
            b.sticky.dx = dx; b.sticky.dy = dy;
        }
    }
    for (auto &c : b.children) stick(*c, &b, port);
    for (auto &a : b.atoms) stick(*a, &b, port);
}
} // namespace

void apply_sticky(LayoutBox &root, const Rect &scrollport) { stick(root, nullptr, scrollport); }

namespace {
void gather_sizes(const LayoutBox &b, const StyleEngine &styles, StyleEngine::ContainerSizes &out)
{
    if (b.node && b.style && !b.anonymous) {
        const Value &t = b.style->get(P::ContainerType);
        auto has = [&](V id) {
            if (is_kw(t, id)) return true;
            for (const Value &i : t.items) if (is_kw(i, id)) return true;
            return false;
        };
        bool size = has(V::Size), inl = has(V::InlineSize);
        if (size || inl) {
            Rect c = b.content();
            out[b.node] = { c.w, size ? c.h : -1 };
        }
    }
    (void)styles;
    for (const auto &c : b.children) gather_sizes(*c, styles, out);
    for (const auto &a : b.atoms) gather_sizes(*a, styles, out);
}
} // namespace

bool collect_container_sizes(const LayoutBox &root, StyleEngine &styles)
{
    StyleEngine::ContainerSizes now;
    gather_sizes(root, styles, now);
    bool same = now.size() == styles.container_sizes().size();
    if (same)
        for (const auto &[el, sz] : now) {
            auto it = styles.container_sizes().find(el);
            if (it == styles.container_sizes().end() || std::fabs(it->second.first - sz.first) > 0.01 ||
                std::fabs(it->second.second - sz.second) > 0.01) { same = false; break; }
        }
    if (!same) styles.set_container_sizes(std::move(now));
    return !same;
}

std::unique_ptr<LayoutBox> layout_document(const LayoutHost &host, const StyleEngine &styles, ElementHandle root,
                                           double viewport_width, double viewport_height)
{
    const ComputedStyle *rs = styles.style(root);
    if (!rs || display_of(*rs) == Disp::None)
        return nullptr;
    Layouter L(host, styles, viewport_width, viewport_height);
    L.doc_root = root;
    auto box = std::make_unique<LayoutBox>();
    Flow flow;
    std::vector<Layouter::AbsPending> icb;
    L.abs_stack.push_back(&icb);
    L.block(*box, root, *rs, viewport_width, viewport_height > 0 ? viewport_height : kNaN, 0, flow, true, false, false);
    flow.resolve();
    L.abs_stack.pop_back();
    Rect initial { 0, 0, viewport_width, viewport_height > 0 ? viewport_height : box->border.h };
    L.flush_abs(*box, icb, initial);
    L.flush_abs(*box, L.fixed_list, initial);
    return box;
}

namespace {

/* a deep copy of a laid-out box tree (its inline-blocks and floats remapped to the copies) */
std::unique_ptr<LayoutBox> clone_box(const LayoutBox &b)
{
    auto c = std::make_unique<LayoutBox>();
    c->node = b.node; c->style = b.style; c->anonymous = b.anonymous; c->inline_block = b.inline_block;
    c->has_marker = b.has_marker; c->marker = b.marker; c->sticky = b.sticky; c->column_rules = b.column_rules;
    c->replaced = b.replaced; c->image = b.image; c->border = b.border;
    c->natural_w = b.natural_w; c->natural_h = b.natural_h; c->margin = b.margin; c->border_width = b.border_width;
    c->padding = b.padding;
    for (int i = 0; i < 4; i++) { c->border_src_side[i] = b.border_src_side[i]; c->border_src[i] = b.border_src[i]; }
    std::unordered_map<const LayoutBox *, LayoutBox *> map;
    for (const auto &a : b.atoms) {
        auto ca = clone_box(*a);
        map[a.get()] = ca.get();
        c->atoms.push_back(std::move(ca));
    }
    for (const auto &ch : b.children) c->children.push_back(clone_box(*ch));
    auto remap = [&](LayoutBox *x) { auto it = map.find(x); return it == map.end() ? x : it->second; };
    c->lines = b.lines;
    for (LineBox &l : c->lines)
        for (LayoutBox *&a : l.atoms) a = remap(a);
    for (LayoutBox *f : b.floats) c->floats.push_back(remap(f));
    return c;
}

/* a margin box's content as text: strings, counter(page), counter(pages) (other counters read 0) */
std::string margin_text(Layouter &L, const ComputedStyle &s, int page, int pages)
{
    const Value &cv = s.get(P::Content);
    L.counter_stack = { { "page", page }, { "pages", pages } };
    if (cv.kind == ValueKind::List) return L.eval_content(L.doc_root, cv);
    Value list = Value::list(ValueKind::List, { cv });
    return L.eval_content(L.doc_root, list);
}

bool generates(const ComputedStyle &s)
{
    const Value &c = s.get(P::Content);
    return !(c.kind == ValueKind::Keyword && (c.id == V::None || c.id == V::Normal));
}

struct MarginContent {
    MarginBox kind;
    const ComputedStyle *style = nullptr;
    std::string text;
    Edges pad, bord;
    double line_h = 0;
    FontMetrics fm;
};

/* greedy lines of words at width w (each line at least one word) */
std::vector<std::string> wrap_words(const LayoutHost &host, const ComputedStyle &s, const std::string &text, double w)
{
    std::vector<std::string> words, lines;
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && text[i] == ' ') i++;
        size_t st = i;
        while (i < text.size() && text[i] != ' ') i++;
        if (i > st) words.push_back(text.substr(st, i - st));
    }
    std::string cur;
    for (const std::string &word : words) {
        std::string trial = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && host.measure_text(trial, s) > w + 1e-6) { lines.push_back(cur); cur = word; }
        else cur = trial;
    }
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}

double edge_px(const ComputedStyle &s, P p)
{
    double v = 0;
    return resolve_length(s.get(p), 0, v) ? v : 0;
}

/* lays a generated margin box out in rect r (its outer box) */
std::unique_ptr<LayoutBox> margin_box(const LayoutHost &host, const MarginContent &m, const Rect &r)
{
    auto b = std::make_unique<LayoutBox>();
    b->style = m.style;
    b->anonymous = true;
    b->border = r;
    b->padding = m.pad;
    b->border_width = m.bord;
    Rect c = b->content();
    std::vector<std::string> lines = wrap_words(host, *m.style, m.text, c.w);
    double total = m.line_h * double(lines.size());
    const Value &va = m.style->get(P::VerticalAlign);
    double y = c.y;
    if (is_kw(va, V::Middle)) y = c.y + (c.h - total) / 2;
    else if (is_kw(va, V::Bottom)) y = c.bottom() - total;
    const Value &ta = m.style->get(P::TextAlign);
    bool rtl = is_kw(m.style->get(P::Direction), V::Rtl);
    for (const std::string &text : lines) {
        double w = host.measure_text(text, *m.style);
        double x = c.x;
        if (is_kw(ta, V::Center)) x = c.x + (c.w - w) / 2;
        else if (is_kw(ta, V::Right) || (is_kw(ta, V::End) && !rtl) || ((is_kw(ta, V::Start) && rtl))) x = c.right() - w;
        LineBox l;
        l.rect = { c.x, y, c.w, m.line_h };
        double half = (m.line_h - (m.fm.ascent + m.fm.descent)) / 2;
        l.baseline = y + half + m.fm.ascent;
        TextRun run;
        run.text = text;
        run.x = x;
        run.width = w;
        run.baseline = l.baseline;
        run.ascent = m.fm.ascent;
        run.descent = m.fm.descent;
        run.style = m.style;
        run.rtl = rtl;
        run.deco = decoration_mask(*m.style);
        if (run.deco) run.deco_style = m.style;
        l.runs.push_back(std::move(run));
        b->lines.push_back(std::move(l));
        y += m.line_h;
    }
    return b;
}

/* the page box and its margin boxes (css-page-3 5.3) */
void build_page_box(Layouter &L, Page &page, const PageContext &pc, int pages)
{
    const LayoutHost &host = L.host;
    auto box = std::make_unique<LayoutBox>();
    box->style = page.style.get();
    box->anonymous = true;
    box->border = page.rect;
    page.margin_boxes.fill(nullptr);
    std::array<MarginContent, kMarginBoxCount> content;
    std::array<bool, kMarginBoxCount> gen {};
    for (size_t i = 0; i < kMarginBoxCount; i++) {
        const ComputedStyle *s = page.margin_styles[i].get();
        if (!s || !generates(*s)) continue;
        MarginContent &m = content[i];
        m.kind = MarginBox(i);
        m.style = s;
        m.text = margin_text(L, *s, int(page.counter), pages);
        m.pad = { edge_px(*s, P::PaddingTop), edge_px(*s, P::PaddingRight), edge_px(*s, P::PaddingBottom), edge_px(*s, P::PaddingLeft) };
        auto bw = [&](P style, P width) {
            const Value &st = s->get(style);
            return st.kind == ValueKind::Keyword && (st.id == V::None || st.id == V::Hidden) ? 0.0 : edge_px(*s, width);
        };
        m.bord = { bw(P::BorderTopStyle, P::BorderTopWidth), bw(P::BorderRightStyle, P::BorderRightWidth),
                   bw(P::BorderBottomStyle, P::BorderBottomWidth), bw(P::BorderLeftStyle, P::BorderLeftWidth) };
        m.fm = host.metrics(*s);
        m.line_h = line_height_px(*s, m.fm);
        gen[i] = true;
    }
    const double W = pc.width, H = pc.height, mt = pc.margin_top, mr = pc.margin_right, mb = pc.margin_bottom, ml = pc.margin_left;
    const double px0 = page.rect.x, py0 = page.rect.y;
    auto place = [&](MarginBox k, Rect r) {
        if (!gen[size_t(k)]) return;
        r.x += px0;
        r.y += py0;
        auto mbox = margin_box(host, content[size_t(k)], r);
        page.margin_boxes[size_t(k)] = mbox.get();
        box->children.push_back(std::move(mbox));
    };
    place(MarginBox::TopLeftCorner, { 0, 0, ml, mt });
    place(MarginBox::TopRightCorner, { W - mr, 0, mr, mt });
    place(MarginBox::BottomRightCorner, { W - mr, H - mb, mr, mb });
    place(MarginBox::BottomLeftCorner, { 0, H - mb, ml, mb });
    /* one side: its three boxes, start to end */
    auto side = [&](MarginBox a, MarginBox b, MarginBox c, bool horizontal, double depth, double fixed_pos) {
        const MarginBox ks[3] = { a, b, c };
        double avail = horizontal ? W - ml - mr : H - mt - mb;
        MarginBoxExtent ext[3];
        for (int i = 0; i < 3; i++) {
            size_t k = size_t(ks[i]);
            if (!gen[k]) continue;
            const MarginContent &m = content[k];
            ext[i].generated = true;
            const Value &sz = m.style->get(horizontal ? P::Width : P::Height);
            double v = 0;
            double pb = horizontal ? m.pad.horizontal() + m.bord.horizontal() : m.pad.vertical() + m.bord.vertical();
            if (resolve_length(sz, avail, v)) { ext[i].auto_size = false; ext[i].size = v + pb; }
            if (horizontal) {
                double widest = 0;
                for (const std::string &word : wrap_words(host, *m.style, m.text, 0)) widest = std::max(widest, host.measure_text(word, *m.style));
                ext[i].min_content = widest + pb;
                ext[i].max_content = host.measure_text(m.text, *m.style) + pb;
            } else {
                double inner = std::max(0.0, depth - m.pad.horizontal() - m.bord.horizontal());
                double hgt = m.line_h * double(wrap_words(host, *m.style, m.text, inner).size()) + pb;
                ext[i].min_content = ext[i].max_content = hgt;
            }
        }
        double off[3], size[3];
        place_margin_boxes(ext, avail, off, size);
        for (int i = 0; i < 3; i++) {
            if (horizontal) place(ks[i], { ml + off[i], fixed_pos, size[i], depth });
            else place(ks[i], { fixed_pos, mt + off[i], depth, size[i] });
        }
    };
    side(MarginBox::TopLeft, MarginBox::TopCenter, MarginBox::TopRight, true, mt, 0);
    side(MarginBox::BottomLeft, MarginBox::BottomCenter, MarginBox::BottomRight, true, mb, H - mb);
    side(MarginBox::LeftTop, MarginBox::LeftMiddle, MarginBox::LeftBottom, false, ml, 0);
    side(MarginBox::RightTop, MarginBox::RightMiddle, MarginBox::RightBottom, false, mr, W - mr);
    page.box = std::move(box);
}

} // namespace

PagedLayout layout_pages(const LayoutHost &host, const StyleEngine &styles, ElementHandle root, const PageOptions &options)
{
    PagedLayout out;
    const ElementStyle *es = styles.get(root);
    const ComputedStyle *rs = es ? es->style.get() : nullptr;
    if (!rs || display_of(*rs) == Disp::None) return out;
    PageRules rules;
    rules.build(styles.sheets(), rule_conditions(styles.config().media));
    const ComputeContext &cx = styles.config().compute;
    const bool rtl = is_kw(rs->get(P::Direction), V::Rtl);
    /* the first page is a right page in a left-to-right document (css-page-3 4.2.2) */
    auto is_left = [&](size_t idx) { return rtl ? idx % 2 == 0 : idx % 2 == 1; };
    auto context = [&](std::string_view name, size_t idx, bool blank) {
        PageMatch m;
        m.name = name;
        m.first = idx == 0;
        m.left = is_left(idx);
        m.blank = blank;
        return rules.resolve(m, es->style, cx, options.width, options.height);
    };

    /* lay the document out once at the first page's area width; pages with another width take it as is */
    const Value &root_page = rs->get(P::Page);
    std::string_view first_name = root_page.kind == ValueKind::CustomIdent ? std::string_view(root_page.text) : std::string_view();
    PageContext first = context(first_name, 0, false);
    std::unique_ptr<LayoutBox> box;
    std::vector<Layouter::ColUnit> units;
    std::vector<LayoutBox *> fixed; /* position: fixed boxes, laid out against the first page's area */
    std::map<std::string, double, std::less<>> widths; /* named pages' area widths */
    auto run = [&](double cw, double ch) {
        Layouter L(host, styles, cw, ch);
        L.doc_root = root;
        L.page_w_cur = cw;
        L.page_width = [&, cw](std::string_view name) {
            if (name == first_name) return cw;
            auto it = widths.find(name);
            if (it == widths.end()) it = widths.emplace(std::string(name), std::max(0.0, context(name, 1, false).area_width())).first;
            return it->second;
        };
        box = std::make_unique<LayoutBox>();
        Flow flow;
        std::vector<Layouter::AbsPending> icb;
        L.abs_stack.push_back(&icb);
        L.block(*box, root, *rs, cw, ch, 0, flow, true, false, false);
        flow.resolve();
        L.abs_stack.pop_back();
        Rect initial { 0, 0, cw, ch };
        L.flush_abs(*box, icb, initial);
        size_t fixed_from = box->children.size();
        L.flush_abs(*box, L.fixed_list, initial);
        fixed.clear();
        for (size_t k = fixed_from; k < box->children.size(); k++) fixed.push_back(box->children[k].get());
        units.clear();
        L.paging = true;
        L.split_lines_taller_than = ch;
        bool pending = false;
        L.col_units(*box, units, pending);
    };
    run(std::max(0.0, first.area_width()), std::max(0.0, first.area_height()));
    for (const auto &u : units)
        if (!u.attached) {
            if (u.page != first_name) {
                PageContext again = context(u.page, 0, false);
                first_name = u.page;
                if (std::fabs(again.area_width() - first.area_width()) > 1e-9)
                    run(std::max(0.0, again.area_width()), std::max(0.0, again.area_height()));
            }
            break;
        }

    /* fragment: greedy at unit boundaries, as columns are, page by page */
    struct Plan {
        size_t begin = 0, end = 0; /* units */
        bool blank = false;
        std::string_view name;
        PageContext pc;
        double start = 0;         /* the first unit's top before moving */
    };
    std::vector<Plan> plans;
    auto new_page = [&](std::string_view name, bool blank) -> Plan & {
        Plan p;
        p.blank = blank;
        p.name = name;
        p.pc = context(name, plans.size(), blank);
        plans.push_back(std::move(p));
        return plans.back();
    };
    size_t n = units.size(), k = 0;
    while (k < n && units[k].attached) k++;
    if (k == n) new_page(first_name, false);
    while (k < n) {
        const Layouter::ColUnit &u0 = units[k];
        if (u0.side) {
            bool want_left = u0.side == 1 || (u0.side == 3 && rtl) || (u0.side == 4 && !rtl);
            if (is_left(plans.size()) != want_left) new_page(u0.page, true);
        }
        Plan &p = new_page(u0.page, false);
        p.begin = k;
        p.start = u0.top;
        double h = p.pc.area_height();
        size_t e = k + 1;
        for (; e < n; e++) {
            const Layouter::ColUnit &u = units[e];
            if (u.attached) continue;
            if (u.force || u.page != u0.page) break;
            if (u.top > p.start + 1e-9 && u.bottom - p.start > h + 1e-6) {
                /* orphans / widows: move the break back to an allowed one on this page, if any */
                if (u.keep)
                    for (size_t j = e - 1; j > k; j--)
                        if (!units[j].attached && !units[j].keep && units[j].top > p.start + 1e-9) { e = j; break; }
                break;
            }
        }
        p.end = e;
        k = e;
    }

    /* stack the pages downwards */
    double y = 0;
    out.pages.resize(plans.size());
    for (size_t i = 0; i < plans.size(); i++) {
        Plan &p = plans[i];
        Page &pg = out.pages[i];
        pg.number = int(i) + 1;
        pg.name = std::string(p.name);
        pg.first = i == 0;
        pg.left = is_left(i);
        pg.blank = p.blank;
        pg.rect = { 0, y, p.pc.width, p.pc.height };
        pg.area = { p.pc.margin_left, y + p.pc.margin_top, std::max(0.0, p.pc.area_width()), std::max(0.0, p.pc.area_height()) };
        pg.style = p.pc.style;
        pg.margin_styles = p.pc.margin_boxes;
        y += p.pc.height + options.gap;
    }

    /* move the units onto their pages; out-of-flow boxes go with the page their static position fell on */
    struct Moved { size_t first = SIZE_MAX, last = 0; double dx = 0, dy = 0; };
    std::unordered_map<const LayoutBox *, Moved> moved;       /* boxes split into line units, by page */
    std::unordered_map<const LayoutBox *, Moved> whole;       /* boxes that moved as one unit */
    std::vector<size_t> content_pages;
    for (size_t i = 0; i < plans.size(); i++)
        if (!plans[i].blank && plans[i].end > plans[i].begin) content_pages.push_back(i);
    for (size_t ci = 0; ci < content_pages.size(); ci++) {
        size_t pi = content_pages[ci];
        const Plan &p = plans[pi];
        double dx = out.pages[pi].area.x, dy = out.pages[pi].area.y - p.start;
        for (size_t j = p.begin; j < p.end; j++) {
            Layouter::ColUnit &u = units[j];
            if (u.attached) continue;
            Layouter::move_unit_at(units, j, dx, dy);
            Moved &m = u.line < 0 ? whole[u.box] : moved[u.box];
            if (m.first == SIZE_MAX) { m.first = pi; m.dx = dx; m.dy = dy; }
            m.last = pi;
        }
    }
    auto is_fixed_box = [&](const LayoutBox *b) { return std::find(fixed.begin(), fixed.end(), b) != fixed.end(); };
    for (Layouter::ColUnit &u : units) {
        if (!u.attached || content_pages.empty() || is_fixed_box(u.box)) continue;
        size_t pi = content_pages.front();
        for (size_t c : content_pages)
            if (plans[c].start <= u.top + 1e-9) pi = c;
        double dx = out.pages[pi].area.x, dy = out.pages[pi].area.y - plans[pi].start;
        Layouter::move_unit(u, dx, dy);
        whole[u.box] = { SIZE_MAX, 0, 0, 0 }; /* moved, but no part of the flow */
    }
    /* position: fixed repeats on every page, against each page's area */
    for (LayoutBox *f : fixed) {
        whole[f] = { SIZE_MAX, 0, 0, 0 };
        for (size_t i = 1; i < out.pages.size(); i++) {
            auto copy = clone_box(*f);
            translate(*copy, out.pages[i].area.x, out.pages[i].area.y);
            whole[copy.get()] = { SIZE_MAX, 0, 0, 0 };
            box->children.push_back(std::move(copy));
        }
        if (!out.pages.empty()) translate(*f, out.pages[0].area.x, out.pages[0].area.y);
    }
    /* containers follow their first fragment, and a box that runs onto later pages ends at its first page's area */
    std::function<Moved(LayoutBox &)> fit = [&](LayoutBox &b) -> Moved {
        if (auto it = whole.find(&b); it != whole.end()) return it->second;
        Moved m;
        if (auto it = moved.find(&b); it != moved.end()) {
            m = it->second; /* the border moved with the first line */
        } else {
            for (auto &c : b.children) {
                Moved cm = fit(*c);
                if (cm.first == SIZE_MAX) continue;
                if (m.first == SIZE_MAX) { m.first = cm.first; m.dx = cm.dx; m.dy = cm.dy; }
                m.last = std::max(m.last, cm.last);
            }
            if (m.first == SIZE_MAX) return m;
            b.border.x += m.dx;
            b.border.y += m.dy;
        }
        if (m.last != m.first) b.border.h = std::max(0.0, out.pages[m.first].area.bottom() - b.border.y);
        return m;
    };
    fit(*box);

    /* counter(page): one more each page, unless the page context resets, increments or sets `page` */
    long page_counter = 0;
    for (size_t i = 0; i < plans.size(); i++) {
        const ComputedStyle &ps = *plans[i].pc.style;
        bool given = false, stepped = false;
        Layouter::each_counter_op(ps.get(P::CounterReset), [&](const std::string &n, bool, long v) {
            if (n == "page") { page_counter = v; given = true; }
        }, 0);
        Layouter::each_counter_op(ps.get(P::CounterIncrement), [&](const std::string &n, bool, long v) {
            if (n == "page" && !given) { page_counter += v; stepped = true; }
        }, 1);
        if (!given && !stepped) page_counter++;
        Layouter::each_counter_op(ps.get(P::CounterSet), [&](const std::string &n, bool, long v) {
            if (n == "page") page_counter = v;
        }, 0);
        out.pages[i].counter = page_counter;
    }
    Layouter text(host, styles, options.width, options.height);
    text.doc_root = root;
    for (size_t i = 0; i < plans.size(); i++)
        build_page_box(text, out.pages[i], plans[i].pc, int(plans.size()));
    out.root = std::move(box);
    return out;
}

} // namespace veyra::css
