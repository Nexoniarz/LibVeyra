/* Presentational hints: see hints.h */
#include "hints.h"

#include "../parser/token.h"
#include "../values/keywords.gen.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace aperture::css {

bool is_color_keyword(ValueId id); /* values/color.cc */

namespace {

bool ws(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r'; }

std::string_view trim(std::string_view s)
{
    while (!s.empty() && ws(s.front()))
        s.remove_prefix(1);
    while (!s.empty() && ws(s.back()))
        s.remove_suffix(1);
    return s;
}

bool ieq(std::string_view a, std::string_view b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z')
            x = char(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z')
            y = char(y - 'A' + 'a');
        if (x != y)
            return false;
    }
    return true;
}

bool tag_is(const ap_node *el, std::initializer_list<const char *> tags)
{
    if (!el->name)
        return false;
    for (const char *t : tags)
        if (std::strcmp(el->name, t) == 0)
            return true;
    return false;
}

const char *attr(const ap_node *el, const char *name) { return ap_node_attr(el, name); }

int hex(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* HTML's "rules for parsing non-negative integers", the digits only */
std::optional<long> non_negative_integer(std::string_view s)
{
    s = trim(s);
    if (!s.empty() && s[0] == '+')
        s.remove_prefix(1);
    long n = 0;
    size_t i = 0;
    for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; i++)
        n = std::min(n * 10 + (s[i] - '0'), 1L << 30);
    if (i == 0)
        return std::nullopt;
    return n;
}

std::string px(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%gpx", v);
    return buf;
}

/* a CSS string of s */
std::string css_string(std::string_view s)
{
    std::string out;
    serialize_string(out, s);
    return out;
}

class Hints {
  public:
    explicit Hints(const ap_node *el) : el_(el) {}

    void add(std::string_view property, const std::string &value)
    {
        if (!out_.empty())
            out_ += "; ";
        out_ += property;
        out_ += ": ";
        out_ += value;
    }
    void color(std::string_view property, const char *name)
    {
        if (const char *v = attr(el_, name))
            if (std::optional<std::string> c = legacy_color(v))
                add(property, *c);
    }
    void dimension(std::string_view property, const char *name, bool nonzero = false)
    {
        if (const char *v = attr(el_, name))
            if (std::optional<std::string> d = legacy_dimension(v, nonzero))
                add(property, *d);
    }
    /* the hspace/vspace and margin-attribute pairs */
    void margins(const char *name, std::initializer_list<const char *> sides)
    {
        if (const char *v = attr(el_, name))
            if (std::optional<std::string> d = legacy_dimension(v))
                for (const char *side : sides)
                    add(side, *d);
    }
    std::string take() { return std::move(out_); }

  private:
    const ap_node *el_;
    std::string out_;
};

/* the table a cell, row or section is in (not past another table) */
const ap_node *table_of(const ap_node *el)
{
    for (const ap_node *p = el->parent; p && p->type == AP_NODE_ELEMENT; p = p->parent) {
        if (tag_is(p, { "table" }))
            return p;
        if (!tag_is(p, { "tr", "tbody", "thead", "tfoot" }))
            return nullptr;
    }
    return nullptr;
}

/* 15.3.8: align on tables' parts, divs, paragraphs, headings... */
void text_align(Hints &h, const ap_node *el)
{
    const char *v = attr(el, "align");
    if (!v)
        return;
    bool cells = tag_is(el, { "thead", "tbody", "tfoot", "tr", "td", "th" });
    if (ieq(v, "center") || ieq(v, "middle"))
        h.add("text-align", cells || tag_is(el, { "div" }) ? "-webkit-center" : "center");
    else if (ieq(v, "left"))
        h.add("text-align", cells || tag_is(el, { "div" }) ? "-webkit-left" : "left");
    else if (ieq(v, "right"))
        h.add("text-align", cells || tag_is(el, { "div" }) ? "-webkit-right" : "right");
    else if (ieq(v, "justify"))
        h.add("text-align", "justify");
}

/* 15.4.3: align on images, objects, embeds, iframes, image inputs */
void replaced_align(Hints &h, const char *v)
{
    if (!v)
        return;
    if (ieq(v, "left") || ieq(v, "right"))
        h.add("float", ieq(v, "left") ? "left" : "right");
    else if (ieq(v, "top"))
        h.add("vertical-align", "top");
    else if (ieq(v, "middle") || ieq(v, "absmiddle") || ieq(v, "abscenter"))
        h.add("vertical-align", "middle");
    else if (ieq(v, "bottom") || ieq(v, "baseline"))
        h.add("vertical-align", "baseline");
    else if (ieq(v, "texttop"))
        h.add("vertical-align", "text-top");
    else if (ieq(v, "absbottom"))
        h.add("vertical-align", "bottom");
}

/* 4.3.2 (the font element): a legacy font size, 1-7 or relative to 3 */
std::optional<std::string> legacy_font_size(std::string_view s)
{
    s = trim(s);
    if (s.empty())
        return std::nullopt;
    int mode = 0; /* 0 absolute, 1 plus, -1 minus */
    if (s[0] == '+' || s[0] == '-') {
        mode = s[0] == '+' ? 1 : -1;
        s.remove_prefix(1);
    }
    std::optional<long> n = non_negative_integer(s);
    if (!n)
        return std::nullopt;
    long v = mode == 1 ? 3 + *n : mode == -1 ? 3 - *n : *n;
    v = std::max(1L, std::min(v, 7L));
    static const char *const kSizes[] = { "x-small", "small", "medium", "large", "x-large", "xx-large", "xxx-large" };
    return std::string(kSizes[v - 1]);
}

} // namespace

std::optional<std::string> legacy_color(std::string_view value)
{
    /* 2.3.6 "rules for parsing a legacy colour value" */
    std::string_view v = trim(value);
    if (v.empty() || ieq(v, "transparent"))
        return std::nullopt;
    /* a CSS named color */
    ValueId id = value_by_name(v);
    if (id != ValueId::Invalid && is_color_keyword(id) && !(v.size() >= 1 && v[0] == '-'))
        return std::string(v);
    if (v.size() == 4 && v[0] == '#' && hex(v[1]) >= 0 && hex(v[2]) >= 0 && hex(v[3]) >= 0) {
        std::string out = "#";
        for (int i = 1; i < 4; i++)
            out += { v[i], v[i] };
        return out;
    }
    /* code points above U+FFFF become "00" (in UTF-8: a 4-byte sequence) */
    std::string s;
    for (size_t i = 0; i < v.size(); i++) {
        unsigned char c = static_cast<unsigned char>(v[i]);
        if (c >= 0xF0) {
            s += "00";
            i += 3;
        } else if (c >= 0x80) { /* any other non-ASCII code point: one character, not hex */
            s += '0';
            i += c >= 0xE0 ? 2 : 1;
        } else {
            s += char(c);
        }
    }
    if (s.size() > 128)
        s.resize(128);
    if (!s.empty() && s[0] == '#')
        s.erase(0, 1);
    for (char &c : s)
        if (hex(c) < 0)
            c = '0';
    while (s.empty() || s.size() % 3)
        s += '0';
    size_t len = s.size() / 3;
    std::string part[3] = { s.substr(0, len), s.substr(len, len), s.substr(2 * len, len) };
    if (len > 8) {
        for (std::string &p : part)
            p = p.substr(len - 8);
        len = 8;
    }
    while (len > 2 && part[0][0] == '0' && part[1][0] == '0' && part[2][0] == '0') {
        for (std::string &p : part)
            p.erase(0, 1);
        len--;
    }
    if (len > 2)
        for (std::string &p : part)
            p.resize(2);
    std::string out = "#";
    for (std::string &p : part)
        out += p.size() == 1 ? "0" + p : p;
    return out;
}

std::optional<std::string> legacy_dimension(std::string_view value, bool nonzero)
{
    /* 2.3.4.4 "rules for parsing dimension values" */
    std::string_view s = value;
    while (!s.empty() && ws(s.front()))
        s.remove_prefix(1);
    if (s.empty() || !(s[0] >= '0' && s[0] <= '9'))
        return std::nullopt;
    double n = 0;
    size_t i = 0;
    for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; i++)
        n = n * 10 + (s[i] - '0');
    if (i < s.size() && s[i] == '.') {
        double scale = 0.1;
        for (i++; i < s.size() && s[i] >= '0' && s[i] <= '9'; i++, scale /= 10)
            n += (s[i] - '0') * scale;
    }
    if (!std::isfinite(n) || (nonzero && n == 0))
        return std::nullopt;
    char buf[32];
    if (i < s.size() && s[i] == '%')
        std::snprintf(buf, sizeof buf, "%g%%", n);
    else
        std::snprintf(buf, sizeof buf, "%gpx", n);
    return std::string(buf);
}

std::string presentational_hints(const ap_node *el)
{
    if (!el || el->type != AP_NODE_ELEMENT || !el->name)
        return {};
    Hints h(el);
    /* 15.3.3: the body's margins and colors */
    if (tag_is(el, { "body" })) {
        h.margins("marginheight", { "margin-top", "margin-bottom" });
        h.margins("topmargin", { "margin-top" });
        h.margins("bottommargin", { "margin-bottom" });
        h.margins("marginwidth", { "margin-left", "margin-right" });
        h.margins("leftmargin", { "margin-left" });
        h.margins("rightmargin", { "margin-right" });
        h.color("color", "text");
        if (const char *bg = attr(el, "background"); bg && *trim(bg).data())
            h.add("background-image", "url(" + css_string(trim(bg)) + ")");
    }
    /* bgcolor: body, table, its parts, marquee */
    if (tag_is(el, { "body", "table", "thead", "tbody", "tfoot", "tr", "td", "th", "marquee" }))
        h.color("background-color", "bgcolor");
    if (tag_is(el, { "table", "thead", "tbody", "tfoot", "tr", "td", "th" }))
        if (const char *bg = attr(el, "background"); bg && *trim(bg).data())
            h.add("background-image", "url(" + css_string(trim(bg)) + ")");
    /* <font> */
    if (tag_is(el, { "font" })) {
        h.color("color", "color");
        if (const char *face = attr(el, "face"))
            h.add("font-family", css_string(trim(face)) == "\"\"" ? std::string("inherit") : std::string(trim(face)));
        if (const char *size = attr(el, "size"))
            if (std::optional<std::string> s = legacy_font_size(size))
                h.add("font-size", *s);
    }
    /* align as text-align */
    if (tag_is(el, { "div", "p", "h1", "h2", "h3", "h4", "h5", "h6", "caption", "legend", "thead", "tbody", "tfoot",
                     "tr", "td", "th" }))
        text_align(h, el);
    /* valign */
    if (tag_is(el, { "col", "thead", "tbody", "tfoot", "tr", "td", "th" }))
        if (const char *v = attr(el, "valign")) {
            for (const char *k : { "top", "middle", "bottom", "baseline" })
                if (ieq(v, k))
                    h.add("vertical-align", k);
        }
    /* 15.3.8 tables */
    if (tag_is(el, { "table" })) {
        h.dimension("width", "width", true);
        h.dimension("height", "height");
        if (const char *v = attr(el, "cellspacing"))
            if (std::optional<std::string> d = legacy_dimension(v); d && d->back() != '%')
                h.add("border-spacing", *d);
        if (const char *v = attr(el, "align")) {
            if (ieq(v, "left") || ieq(v, "right"))
                h.add("float", ieq(v, "left") ? "left" : "right");
            else if (ieq(v, "center")) {
                h.add("margin-inline-start", "auto");
                h.add("margin-inline-end", "auto");
            }
        }
        if (const char *v = attr(el, "border")) {
            std::optional<long> b = non_negative_integer(v);
            long width = b ? *b : 1; /* a value that isn't a number still means a border */
            if (width > 0) {
                h.add("border-width", px(double(width)));
                h.add("border-style", "outset");
            }
        }
        h.color("border-color", "bordercolor");
    }
    if (tag_is(el, { "td", "th" })) {
        h.dimension("width", "width", true);
        h.dimension("height", "height", true);
        if (attr(el, "nowrap"))
            h.add("white-space", "nowrap");
        if (const ap_node *table = table_of(el)) {
            if (const char *v = attr(table, "cellpadding"))
                if (std::optional<std::string> d = legacy_dimension(v); d && d->back() != '%')
                    h.add("padding", *d);
            if (const char *v = attr(table, "border")) {
                std::optional<long> b = non_negative_integer(v);
                if (!b || *b > 0) {
                    h.add("border-width", "1px");
                    h.add("border-style", "inset");
                }
            }
        }
    }
    if (tag_is(el, { "tr" }))
        h.dimension("height", "height");
    if (tag_is(el, { "col", "colgroup" }))
        h.dimension("width", "width");
    /* 15.3.10: <hr> */
    if (tag_is(el, { "hr" })) {
        h.dimension("width", "width");
        if (const char *v = attr(el, "size"))
            if (std::optional<long> n = non_negative_integer(v); n && *n > 0)
                h.add("height", px(double(std::max(*n - 2, 0L))));
        if (const char *v = attr(el, "align")) {
            if (ieq(v, "left"))
                h.add("margin-left", "0"), h.add("margin-right", "auto");
            else if (ieq(v, "right"))
                h.add("margin-left", "auto"), h.add("margin-right", "0");
            else if (ieq(v, "center"))
                h.add("margin-left", "auto"), h.add("margin-right", "auto");
        }
        if (attr(el, "color") || attr(el, "noshade")) {
            h.add("border-style", "solid");
            if (const char *c = attr(el, "color"); c && legacy_color(c)) {
                h.add("border-color", *legacy_color(c));
                h.add("background-color", *legacy_color(c));
            } else {
                h.add("border-color", "gray");
                h.add("background-color", "gray");
            }
        }
    }
    /* 15.3.7: lists' type */
    if (tag_is(el, { "ol", "ul", "li" }))
        if (const char *v = attr(el, "type")) {
            std::string_view t = v;
            const char *style = t == "1"   ? "decimal"
                                : t == "a" ? "lower-alpha"
                                : t == "A" ? "upper-alpha"
                                : t == "i" ? "lower-roman"
                                : t == "I" ? "upper-roman"
                                : ieq(t, "none")   ? "none"
                                : ieq(t, "disc")   ? "disc"
                                : ieq(t, "circle") ? "circle"
                                : ieq(t, "square") ? "square"
                                                   : nullptr;
            if (style)
                h.add("list-style-type", style);
        }
    /* 15.3.6: <pre wrap> */
    if (tag_is(el, { "pre", "listing", "xmp" }) && attr(el, "wrap"))
        h.add("white-space", "pre-wrap");
    /* 15.4.3: images and other embedded content */
    bool image_input = tag_is(el, { "input" }) && attr(el, "type") && ieq(attr(el, "type"), "image");
    if (tag_is(el, { "img", "object", "embed", "iframe", "video", "canvas" }) || image_input) {
        h.dimension("width", "width");
        h.dimension("height", "height");
        h.margins("hspace", { "margin-left", "margin-right" });
        h.margins("vspace", { "margin-top", "margin-bottom" });
        if (!tag_is(el, { "video", "canvas" }))
            replaced_align(h, attr(el, "align"));
    }
    if (tag_is(el, { "img", "object" }) || image_input)
        if (const char *v = attr(el, "border"))
            if (std::optional<long> b = non_negative_integer(v)) {
                h.add("border-width", px(double(*b)));
                h.add("border-style", "solid");
            }
    if (tag_is(el, { "iframe" }) && attr(el, "frameborder"))
        if (std::optional<long> b = non_negative_integer(attr(el, "frameborder")); b && *b == 0)
            h.add("border", "none");
    return h.take();
}

} // namespace aperture::css
