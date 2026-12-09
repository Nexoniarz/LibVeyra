/* Parsing colors: see color.h. The grammar follows css-color-4 (hex, rgb(), hsl(), hwb(),
 * lab(), lch(), oklab(), oklch(), color()) and css-color-5 (relative colors, color-mix(),
 * light-dark(), contrast-color(), alpha()); Blink's ColorFunctionParser is the model. */
#include "color.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace veyra::css {

namespace {

using V = ValueId;
constexpr double kPi = 3.14159265358979323846;

bool is_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
int hex_value(char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; }

/* #rgb #rgba #rrggbb #rrggbbaa */
std::optional<uint32_t> parse_hex(std::string_view h)
{
    if (h.size() != 3 && h.size() != 4 && h.size() != 6 && h.size() != 8)
        return std::nullopt;
    for (char c : h)
        if (!is_hex(c))
            return std::nullopt;
    uint32_t r, g, b, a = 255;
    if (h.size() <= 4) {
        r = static_cast<uint32_t>(hex_value(h[0])) * 17;
        g = static_cast<uint32_t>(hex_value(h[1])) * 17;
        b = static_cast<uint32_t>(hex_value(h[2])) * 17;
        if (h.size() == 4)
            a = static_cast<uint32_t>(hex_value(h[3])) * 17;
    } else {
        auto byte = [&](size_t i) { return static_cast<uint32_t>(hex_value(h[i]) * 16 + hex_value(h[i + 1])); };
        r = byte(0);
        g = byte(2);
        b = byte(4);
        if (h.size() == 8)
            a = byte(6);
    }
    return (r << 24) | (g << 16) | (b << 8) | a;
}

/* what a channel is, for its grammar and what 100% means */
enum class Kind { Rgb, Hue, SatLight, WhiteBlack, Lab_L, Lab_AB, Lch_C, Oklab_L, Oklab_AB, Oklch_C, Unit /* color() */ };

Kind channel_kind(V space, int i)
{
    switch (space) {
    case V::Rgb: return Kind::Rgb;
    case V::Hsl: return i == 0 ? Kind::Hue : Kind::SatLight;
    case V::Hwb: return i == 0 ? Kind::Hue : Kind::WhiteBlack;
    case V::Lab: return i == 0 ? Kind::Lab_L : Kind::Lab_AB;
    case V::Lch: return i == 0 ? Kind::Lab_L : i == 1 ? Kind::Lch_C : Kind::Hue;
    case V::Oklab: return i == 0 ? Kind::Oklab_L : Kind::Oklab_AB;
    case V::Oklch: return i == 0 ? Kind::Oklab_L : i == 1 ? Kind::Oklch_C : Kind::Hue;
    default: return Kind::Unit;
    }
}

double degrees(const Value &v)
{
    switch (v.unit) {
    case Unit::Rad: return v.number * 180 / kPi;
    case Unit::Grad: return v.number * 0.9;
    case Unit::Turn: return v.number * 360;
    default: return v.number;
    }
}

/* a percentage of a channel in the parser's units */
double percent_to_parser(Kind k, double p)
{
    switch (k) {
    case Kind::Rgb: return p * 255 / 100;
    case Kind::SatLight:
    case Kind::WhiteBlack: return p / 100;
    case Kind::Lab_L: return p;
    case Kind::Lab_AB: return p * 1.25;
    case Kind::Lch_C: return p * 1.5;
    case Kind::Oklab_L: return p / 100;
    case Kind::Oklab_AB:
    case Kind::Oklch_C: return p * 0.4 / 100;
    case Kind::Unit: return p / 100;
    case Kind::Hue: return p; /* not allowed */
    }
    return p;
}

/* a plain number in the parser's units (hsl and hwb take 0..100 where a fraction is kept) */
double number_to_parser(Kind k, double n)
{
    return k == Kind::SatLight || k == Kind::WhiteBlack ? n / 100 : n;
}

/* the value reduced to a parser-unit number when it's a number, a percentage, an angle
   or math that simplifies to one of them */
std::optional<double> reduce(Value v, Kind k)
{
    if (v.kind == ValueKind::Math || v.kind == ValueKind::MathOp) {
        v = math::simplify(std::move(v));
        if (v.kind == ValueKind::Math && v.id == V::Calc && v.items.size() == 1)
            v = v.items[0];
    }
    if (v.kind != ValueKind::Numeric)
        return std::nullopt;
    if (v.unit == Unit::Percentage)
        return k == Kind::Hue ? std::nullopt : std::optional<double>(percent_to_parser(k, v.number));
    if (unit_category(v.unit) == Category::Angle)
        return k == Kind::Hue ? std::optional<double>(degrees(v)) : std::nullopt;
    if (v.unit == Unit::Number || v.unit == Unit::Integer)
        return number_to_parser(k, v.number);
    return std::nullopt;
}

struct Parser {
    Stream &s;
    const Context &ctx;

    bool none(Value &out)
    {
        if (s.peek().type == TokenType::Ident && s.peek_id() == V::None) {
            s.consume_including_ws();
            out = Value::keyword(V::None);
            return true;
        }
        return false;
    }

    /* one channel as written: none, a channel keyword (relative colors), a number,
       percentage, angle (hue), or math */
    std::optional<Value> channel(Kind k, std::span<const V> keywords, bool allow_none)
    {
        Value v;
        if (allow_none && none(v))
            return v;
        const Token &t = s.peek();
        if (t.type == TokenType::Ident && !keywords.empty()) {
            V id = s.peek_id();
            if (std::find(keywords.begin(), keywords.end(), id) != keywords.end()) {
                s.consume_including_ws();
                return Value::keyword(id);
            }
            return std::nullopt;
        }
        if (t.type == TokenType::Number) {
            Value n = Value::numeric(t.number, t.numeric_type == NumericType::Integer ? Unit::Integer : Unit::Number);
            s.consume_including_ws();
            return n;
        }
        if (t.type == TokenType::Percentage) {
            if (k == Kind::Hue)
                return std::nullopt;
            Value n = Value::numeric(t.number, Unit::Percentage);
            s.consume_including_ws();
            return n;
        }
        if (t.type == TokenType::Dimension) {
            if (k != Kind::Hue)
                return std::nullopt;
            return consume_angle(s, ctx);
        }
        if (t.type == TokenType::Function) {
            Value out;
            CalcCategory cat = CalcCategory::Invalid;
            size_t at = s.save();
            uint8_t flags = k == Kind::Hue ? 0 : math::AllowPercent;
            if (!consume_math_function(s, ctx, flags, out, cat, keywords))
                return std::nullopt;
            bool ok = cat == CalcCategory::Number || (k == Kind::Hue ? cat == CalcCategory::Angle : cat == CalcCategory::Percent);
            if (!ok) {
                s.restore(at);
                return std::nullopt;
            }
            return out;
        }
        return std::nullopt;
    }

    std::optional<Value> alpha(std::span<const V> keywords, bool allow_none)
    {
        Value v;
        if (allow_none && none(v))
            return v;
        const Token &t = s.peek();
        if (t.type == TokenType::Ident && !keywords.empty()) {
            V id = s.peek_id();
            if (std::find(keywords.begin(), keywords.end(), id) != keywords.end()) {
                s.consume_including_ws();
                return Value::keyword(id);
            }
            return std::nullopt;
        }
        return channel(Kind::Unit, keywords, false);
    }
};

/* the channel keywords of a space in a relative color (colors.cc's channel_keyword) */
std::array<V, 3> channel_keywords(V space)
{
    switch (space) {
    case V::Hsl: return { V::H, V::S, V::L };
    case V::Hwb: return { V::H, V::W, V::B };
    case V::Lab:
    case V::Oklab: return { V::L, V::A, V::B };
    case V::Lch:
    case V::Oklch: return { V::L, V::C, V::H };
    case V::XyzD50:
    case V::XyzD65:
    case V::Xyz: return { V::X, V::Y, V::Z };
    default: return { V::R, V::G, V::B };
    }
}

bool predefined_space(V id)
{
    return id == V::Srgb || id == V::SrgbLinear || id == V::DisplayP3 || id == V::A98Rgb || id == V::ProphotoRgb ||
           id == V::Rec2020 || id == V::Xyz || id == V::XyzD50 || id == V::XyzD65;
}

/* the contents of one color function: s is positioned after the '(' and whitespace */
std::optional<Value> color_function(Stream &s, const Context &ctx, V fn)
{
    Parser p { s, ctx };
    V space = fn == V::Rgba ? V::Rgb : fn == V::Hsla ? V::Hsl : fn;
    bool is_color_fn = fn == V::Color;

    /* relative: from <color> */
    bool relative = false;
    Value origin;
    if (s.peek().type == TokenType::Ident && s.peek_id() == V::From) {
        s.consume_including_ws();
        Maybe o = consume_color(s, ctx);
        if (!o)
            return std::nullopt;
        origin = std::move(*o);
        relative = true;
    }

    if (is_color_fn) {
        V id = s.peek_id();
        if (s.peek().type != TokenType::Ident || !predefined_space(id))
            return std::nullopt;
        s.consume_including_ws();
        space = id == V::Xyz ? V::XyzD65 : id;
    }

    std::array<V, 3> ck = channel_keywords(space);
    std::array<V, 4> keywords { ck[0], ck[1], ck[2], V::Alpha };
    std::span<const V> rel_keywords = relative ? std::span<const V>(keywords) : std::span<const V>();

    std::array<Value, 3> ch;
    Value a;
    bool legacy = false, have_alpha = false;
    Kind first_kind = channel_kind(is_color_fn ? V::Srgb : space, 0);

    for (int i = 0; i < 3; i++) {
        Kind k = channel_kind(is_color_fn ? V::Srgb : space, i);
        if (is_color_fn)
            k = Kind::Unit;
        std::optional<Value> v = p.channel(k, rel_keywords, true);
        if (!v)
            return std::nullopt;
        ch[static_cast<size_t>(i)] = std::move(*v);
        if (i == 0 && !relative && (space == V::Rgb || space == V::Hsl) && !is_color_fn && s.peek().type == TokenType::Comma)
            legacy = true;
        if (legacy && i < 2) {
            if (!consume_comma(s))
                return std::nullopt;
        }
    }
    (void)first_kind;

    if (legacy) {
        if (consume_comma(s)) {
            std::optional<Value> v = p.alpha({}, false);
            if (!v)
                return std::nullopt;
            a = std::move(*v);
            have_alpha = true;
        }
    } else if (consume_slash(s)) {
        std::optional<Value> v = p.alpha(rel_keywords, true);
        if (!v)
            return std::nullopt;
        a = std::move(*v);
        have_alpha = true;
    }
    if (!s.at_end())
        return std::nullopt;

    if (relative) {
        Value out;
        out.kind = ValueKind::RelativeColor;
        out.id = space;
        out.items.push_back(std::move(origin));
        for (Value &c : ch)
            out.items.push_back(std::move(c));
        out.items.push_back(have_alpha ? std::move(a) : Value::keyword(V::Invalid));
        return out;
    }

    /* legacy syntax: no `none`, and numbers or percentages throughout (not mixed) */
    if (legacy) {
        for (Value &c : ch)
            if (c.is(V::None))
                return std::nullopt;
        if (space == V::Rgb) {
            bool pct = ch[0].kind == ValueKind::Numeric && ch[0].unit == Unit::Percentage;
            for (Value &c : ch) {
                bool is_pct = c.kind == ValueKind::Numeric && c.unit == Unit::Percentage;
                if (is_pct != pct)
                    return std::nullopt;
            }
        } else { /* hsl: saturation and lightness are percentages */
            for (int i = 1; i < 3; i++) {
                const Value &c = ch[static_cast<size_t>(i)];
                if (!(c.kind == ValueKind::Numeric && c.unit == Unit::Percentage))
                    return std::nullopt;
            }
        }
    }

    Value out;
    out.kind = ValueKind::Color;
    out.id = space;
    bool reducible = true;
    std::array<Value, 4> reduced;
    for (int i = 0; i < 3; i++) {
        const Value &c = ch[static_cast<size_t>(i)];
        if (c.is(V::None)) {
            reduced[static_cast<size_t>(i)] = c;
            continue;
        }
        Kind k = is_color_fn ? Kind::Unit : channel_kind(space, i);
        std::optional<double> n = reduce(c, k);
        if (!n) {
            reducible = false;
            break;
        }
        double x = *n;
        if (space == V::Rgb)
            x = std::isnan(x) ? 0 : std::clamp(x, 0.0, 255.0);
        reduced[static_cast<size_t>(i)] = Value::numeric(x, Unit::Number);
    }
    if (reducible) {
        if (!have_alpha) {
            reduced[3] = Value::numeric(1, Unit::Number);
        } else if (a.is(V::None)) {
            reduced[3] = a;
        } else {
            std::optional<double> n = reduce(a, Kind::Unit);
            if (!n)
                reducible = false;
            else
                reduced[3] = Value::numeric(std::isnan(*n) ? 0 : std::clamp(*n, 0.0, 1.0), Unit::Number);
        }
    }
    if (reducible) {
        for (Value &r : reduced)
            out.items.push_back(std::move(r));
    } else {
        out.keep_pair = true;
        for (Value &c : ch)
            out.items.push_back(std::move(c));
        out.items.push_back(have_alpha ? std::move(a) : Value::numeric(1, Unit::Number));
    }
    return out;
}

/* alpha(from <color> / <alpha>) */
std::optional<Value> alpha_function(Stream &s, const Context &ctx)
{
    if (!(s.peek().type == TokenType::Ident && s.peek_id() == V::From))
        return std::nullopt;
    s.consume_including_ws();
    Maybe origin = consume_color(s, ctx);
    if (!origin)
        return std::nullopt;
    Value alpha_v = Value::keyword(V::Alpha);
    if (consume_slash(s)) {
        Parser p { s, ctx };
        const V kw[] = { V::Alpha };
        std::optional<Value> a = p.alpha(kw, true);
        if (!a)
            return std::nullopt;
        alpha_v = std::move(*a);
    }
    if (!s.at_end())
        return std::nullopt;
    Value out;
    out.kind = ValueKind::RelativeColor;
    out.id = V::Alpha;
    out.items.push_back(std::move(*origin));
    out.items.push_back(std::move(alpha_v));
    return out;
}

bool rect_space(V id)
{
    return predefined_space(id) || id == V::Lab || id == V::Oklab;
}
bool polar_space(V id) { return id == V::Hsl || id == V::Hwb || id == V::Lch || id == V::Oklch; }

/* color-mix( in <space> [<hue> hue]?, [<color> && <percentage>?]# ) */
std::optional<Value> color_mix(Stream &s, const Context &ctx)
{
    if (!(s.peek().type == TokenType::Ident && s.peek_id() == V::In))
        return std::nullopt;
    s.consume_including_ws();
    V space = s.peek_id();
    if (s.peek().type != TokenType::Ident || !(rect_space(space) || polar_space(space)))
        return std::nullopt;
    s.consume_including_ws();
    Value hue = Value::keyword(V::Invalid);
    if (polar_space(space)) {
        V h = s.peek_id();
        if (s.peek().type == TokenType::Ident &&
            (h == V::Shorter || h == V::Longer || h == V::Increasing || h == V::Decreasing)) {
            s.consume_including_ws();
            if (!(s.peek().type == TokenType::Ident && s.peek_id() == V::Hue))
                return std::nullopt;
            s.consume_including_ws();
            hue = Value::keyword(h);
        }
    }
    if (!consume_comma(s))
        return std::nullopt;
    Value out;
    out.kind = ValueKind::ColorMix;
    out.items.push_back(Value::keyword(space));
    out.items.push_back(std::move(hue));
    do {
        Maybe color, pct;
        for (int pass = 0; pass < 2; pass++) {
            if (!pct && (pct = consume_percent(s, ctx, ValueRange::NonNegative)))
                continue;
            if (!color && (color = consume_color(s, ctx)))
                continue;
            break;
        }
        if (!color)
            return std::nullopt;
        if (pct && pct->kind == ValueKind::Numeric && pct->unit == Unit::Percentage && pct->number > 100)
            return std::nullopt;
        out.items.push_back(std::move(*color));
        out.items.push_back(pct ? std::move(*pct) : Value::keyword(V::Invalid));
    } while (consume_comma(s));
    if (!s.at_end())
        return std::nullopt;
    return out;
}

} // namespace

Maybe consume_color(Stream &s, const Context &ctx)
{
    const Token &t = s.peek();
    if (t.type == TokenType::Hash) {
        std::optional<uint32_t> rgba = parse_hex(t.value);
        if (!rgba)
            return std::nullopt;
        s.consume_including_ws();
        return Value::color(*rgba);
    }
    if (t.type == TokenType::Ident) {
        V id = value_by_name(t.value);
        if (id == V::Invalid || !(is_color_keyword(id) || id == V::Grey) || !value_allowed_in_mode(id, ctx.mode))
            return std::nullopt;
        s.consume_including_ws();
        return Value::keyword(id);
    }
    if (t.type != TokenType::Function)
        return std::nullopt;

    V fn = t.id;
    size_t at = s.save();
    Stream inner = s.block();
    inner.consume_ws();
    std::optional<Value> out;
    switch (fn) {
    case V::Rgb: case V::Rgba: case V::Hsl: case V::Hsla: case V::Hwb: case V::Lab: case V::Lch: case V::Oklab:
    case V::Oklch: case V::Color: out = color_function(inner, ctx, fn); break;
    case V::Alpha: out = alpha_function(inner, ctx); break;
    case V::ColorMix: out = color_mix(inner, ctx); break;
    case V::LightDark: {
        Maybe a = consume_color(inner, ctx);
        if (!a || !consume_comma(inner))
            break;
        Maybe b = consume_color(inner, ctx);
        if (!b || !inner.at_end())
            break;
        Value v;
        v.kind = ValueKind::Function;
        v.id = V::LightDark;
        v.items.push_back(std::move(*a));
        v.items.push_back(std::move(*b));
        out = std::move(v);
        break;
    }
    case V::ContrastColor: {
        Maybe a = consume_color(inner, ctx);
        if (!a || !inner.at_end())
            break;
        Value v;
        v.kind = ValueKind::Function;
        v.id = V::ContrastColor;
        v.items.push_back(std::move(*a));
        out = std::move(v);
        break;
    }
    default: break;
    }
    if (!out) {
        s.restore(at);
        return std::nullopt;
    }
    s.consume_ws();
    return out;
}

} // namespace veyra::css
