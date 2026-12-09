/* Value construction, comparison, units and serialization: see value.h */
#include "value.h"

#include "strings.h"

#include <cmath>
#include <cstdio>

namespace veyra::css {

namespace {

struct UnitInfo {
    const char *name;
    Unit unit;
    Category category;
};

const UnitInfo kUnits[] = {
    { "", Unit::Number, Category::Number },       { "", Unit::Integer, Category::Number },
    { "%", Unit::Percentage, Category::Percent },
    { "px", Unit::Px, Category::Length },         { "cm", Unit::Cm, Category::Length },
    { "mm", Unit::Mm, Category::Length },         { "q", Unit::Q, Category::Length },
    { "in", Unit::In, Category::Length },         { "pt", Unit::Pt, Category::Length },
    { "pc", Unit::Pc, Category::Length },         { "em", Unit::Em, Category::Length },
    { "em", Unit::QuirkyEm, Category::Length },   { "rem", Unit::Rem, Category::Length },
    { "ex", Unit::Ex, Category::Length },         { "rex", Unit::Rex, Category::Length },
    { "ch", Unit::Ch, Category::Length },         { "rch", Unit::Rch, Category::Length },
    { "cap", Unit::Cap, Category::Length },       { "rcap", Unit::Rcap, Category::Length },
    { "ic", Unit::Ic, Category::Length },         { "ric", Unit::Ric, Category::Length },
    { "lh", Unit::Lh, Category::Length },         { "rlh", Unit::Rlh, Category::Length },
    { "vw", Unit::Vw, Category::Length },         { "vh", Unit::Vh, Category::Length },
    { "vi", Unit::Vi, Category::Length },         { "vb", Unit::Vb, Category::Length },
    { "vmin", Unit::Vmin, Category::Length },     { "vmax", Unit::Vmax, Category::Length },
    { "svw", Unit::Svw, Category::Length },       { "svh", Unit::Svh, Category::Length },
    { "svi", Unit::Svi, Category::Length },       { "svb", Unit::Svb, Category::Length },
    { "svmin", Unit::Svmin, Category::Length },   { "svmax", Unit::Svmax, Category::Length },
    { "lvw", Unit::Lvw, Category::Length },       { "lvh", Unit::Lvh, Category::Length },
    { "lvi", Unit::Lvi, Category::Length },       { "lvb", Unit::Lvb, Category::Length },
    { "lvmin", Unit::Lvmin, Category::Length },   { "lvmax", Unit::Lvmax, Category::Length },
    { "dvw", Unit::Dvw, Category::Length },       { "dvh", Unit::Dvh, Category::Length },
    { "dvi", Unit::Dvi, Category::Length },       { "dvb", Unit::Dvb, Category::Length },
    { "dvmin", Unit::Dvmin, Category::Length },   { "dvmax", Unit::Dvmax, Category::Length },
    { "cqw", Unit::Cqw, Category::Length },       { "cqh", Unit::Cqh, Category::Length },
    { "cqi", Unit::Cqi, Category::Length },       { "cqb", Unit::Cqb, Category::Length },
    { "cqmin", Unit::Cqmin, Category::Length },   { "cqmax", Unit::Cqmax, Category::Length },
    { "px", Unit::UserUnits, Category::Length },
    { "deg", Unit::Deg, Category::Angle },        { "grad", Unit::Grad, Category::Angle },
    { "rad", Unit::Rad, Category::Angle },        { "turn", Unit::Turn, Category::Angle },
    { "s", Unit::S, Category::Time },             { "ms", Unit::Ms, Category::Time },
    { "hz", Unit::Hz, Category::Frequency },      { "khz", Unit::Khz, Category::Frequency },
    { "dppx", Unit::Dppx, Category::Resolution }, { "x", Unit::X, Category::Resolution },
    { "dpi", Unit::Dpi, Category::Resolution },   { "dpcm", Unit::Dpcm, Category::Resolution },
    { "fr", Unit::Fr, Category::Flex },
    { "", Unit::Unknown, Category::Other },
};

static_assert(sizeof(kUnits) / sizeof(kUnits[0]) == static_cast<size_t>(Unit::Unknown) + 1,
              "kUnits is indexed by Unit");

} // namespace

Unit unit_by_name(std::string_view name)
{
    if (name.empty())
        return Unit::Unknown;
    if (equal_ignoring_ascii_case(name, "__qem")) /* UA sheets' quirky em */
        return Unit::QuirkyEm;
    for (const UnitInfo &u : kUnits) {
        /* these aren't named by a dimension token: the parser picks them */
        if (u.unit == Unit::QuirkyEm || u.unit == Unit::UserUnits || u.unit == Unit::Number ||
            u.unit == Unit::Integer || u.unit == Unit::Percentage || u.unit == Unit::Unknown)
            continue;
        if (equal_ignoring_ascii_case(name, u.name))
            return u.unit;
    }
    return Unit::Unknown;
}

std::string_view unit_name(Unit unit) { return kUnits[static_cast<size_t>(unit)].name; }
Category unit_category(Unit unit) { return kUnits[static_cast<size_t>(unit)].category; }

Value Value::keyword(ValueId id)
{
    Value v;
    v.kind = ValueKind::Keyword;
    v.id = id;
    return v;
}

Value Value::wide(ValueId id)
{
    Value v;
    v.kind = ValueKind::Wide;
    v.id = id;
    return v;
}

Value Value::implicit_initial()
{
    Value v = wide(ValueId::Initial);
    v.implicit = true;
    return v;
}

Value Value::numeric(double number, Unit unit)
{
    Value v;
    v.kind = ValueKind::Numeric;
    v.number = number;
    v.unit = unit;
    return v;
}

static Value text_value(ValueKind kind, std::string_view s)
{
    Value v;
    v.kind = kind;
    v.text = std::string(s);
    return v;
}

Value Value::string(std::string_view s) { return text_value(ValueKind::String, s); }
Value Value::url(std::string_view s) { return text_value(ValueKind::Url, s); }
Value Value::custom_ident(std::string_view s) { return text_value(ValueKind::CustomIdent, s); }

Value Value::list(ValueKind kind, std::vector<Value> items)
{
    Value v;
    v.kind = kind;
    v.items = std::move(items);
    return v;
}

Value Value::pair(Value a, Value b, bool keep)
{
    Value v;
    v.kind = ValueKind::Pair;
    v.keep_pair = keep;
    v.items.push_back(std::move(a));
    v.items.push_back(std::move(b));
    return v;
}

Value Value::color(uint32_t rgba)
{
    Value v;
    v.kind = ValueKind::Color;
    v.rgba = rgba;
    return v;
}

bool Value::operator==(const Value &o) const
{
    if (kind != o.kind || id != o.id || unit != o.unit || keep_pair != o.keep_pair || rgba != o.rgba ||
        text != o.text || items.size() != o.items.size())
        return false;
    if (!(number == o.number || (std::isnan(number) && std::isnan(o.number))))
        return false;
    for (size_t i = 0; i < items.size(); i++)
        if (!(items[i] == o.items[i]))
            return false;
    return true;
}

void serialize_number(double n, std::string &out)
{
    if (std::isnan(n)) {
        out += "NaN";
        return;
    }
    if (std::isinf(n)) {
        out += n < 0 ? "-infinity" : "infinity";
        return;
    }
    if (n == 0) {
        out += "0"; /* also -0 */
        return;
    }
    /* six significant digits, written out in full (no exponent), trailing zeros cut */
    double a = std::fabs(n);
    int magnitude = static_cast<int>(std::floor(std::log10(a))) + 1; /* digits before the point */
    int decimals = 6 - magnitude;
    if (decimals < 0)
        decimals = 0;
    if (decimals > 340)
        decimals = 340;
    std::string buf(static_cast<size_t>(magnitude > 0 ? magnitude : 1) + static_cast<size_t>(decimals) + 8, '\0');
    int len = std::snprintf(buf.data(), buf.size(), "%.*f", decimals, n);
    buf.resize(static_cast<size_t>(len));
    if (buf.find('.') != std::string::npos) {
        while (buf.back() == '0')
            buf.pop_back();
        if (buf.back() == '.')
            buf.pop_back();
    }
    if (buf == "-0")
        buf = "0";
    out += buf;
}

namespace {

void join(const std::vector<Value> &items, const char *sep, std::string &out)
{
    for (size_t i = 0; i < items.size(); i++) {
        if (i)
            out += sep;
        serialize(items[i], out);
    }
}

/* an alpha the way Chrome writes a legacy color's: of 255 steps, two digits when they read
   back as the same step, else three */
void legacy_alpha(double a, std::string &out)
{
    a = std::fmax(0, std::fmin(1, a));
    long step = std::lround(a * 255);
    for (int digits = 2; digits <= 3; digits++) {
        double scale = digits == 2 ? 100 : 1000;
        double rounded = std::round(step / 255.0 * scale) / scale;
        if (std::lround(rounded * 255) == step || digits == 3) {
            serialize_number(rounded, out);
            return;
        }
    }
}

void channel_text(const Value &c, std::string &out)
{
    if (c.kind == ValueKind::Numeric)
        serialize_number(c.number, out);
    else
        serialize(c, out); /* none */
}

void serialize_color(const Value &v, std::string &out)
{
    if (v.items.size() != 4) { /* from hex: 0xRRGGBBAA */
        unsigned r = (v.rgba >> 24) & 0xff, g = (v.rgba >> 16) & 0xff, b = (v.rgba >> 8) & 0xff, a = v.rgba & 0xff;
        out += a == 255 ? "rgb(" : "rgba(";
        out += std::to_string(r) + ", " + std::to_string(g) + ", " + std::to_string(b);
        if (a != 255) {
            out += ", ";
            legacy_alpha(a / 255.0, out);
        }
        out.push_back(')');
        return;
    }
    const Value &alpha = v.items[3];
    bool has_alpha = !(alpha.kind == ValueKind::Numeric && alpha.number >= 1);
    if (v.id == ValueId::Rgb && alpha.kind != ValueKind::Numeric)
        has_alpha = true; /* none is 0 in the legacy syntax */
    if (v.id == ValueId::Rgb) { /* legacy: integers, commas */
        bool opaque = !has_alpha;
        out += opaque ? "rgb(" : "rgba(";
        for (int i = 0; i < 3; i++) {
            if (i)
                out += ", ";
            const Value &c = v.items[static_cast<size_t>(i)];
            /* a missing (none) channel is 0 in the legacy syntax */
            out += std::to_string(c.kind == ValueKind::Numeric ? std::lround(std::fmax(0, std::fmin(255, c.number))) : 0L);
        }
        if (!opaque) {
            out += ", ";
            legacy_alpha(alpha.kind == ValueKind::Numeric ? alpha.number : 0, out);
        }
        out.push_back(')');
        return;
    }
    bool predefined = v.id != ValueId::Lab && v.id != ValueId::Lch && v.id != ValueId::Oklab &&
                      v.id != ValueId::Oklch && v.id != ValueId::Hsl && v.id != ValueId::Hwb;
    if (predefined) {
        out += "color(";
        out += value_name(v.id);
        out.push_back(' ');
    } else {
        out += value_name(v.id);
        out.push_back('(');
    }
    for (int i = 0; i < 3; i++) {
        if (i)
            out.push_back(' ');
        channel_text(v.items[static_cast<size_t>(i)], out);
    }
    if (has_alpha) {
        out += " / ";
        channel_text(alpha, out);
    }
    out.push_back(')');
}

void quote(std::string_view s, std::string &out)
{
    out.push_back('"');
    for (char c : s) {
        if (c == '"' || c == '\\') {
            out.push_back('\\');
            out.push_back(c);
        } else if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\%x ", static_cast<unsigned>(static_cast<unsigned char>(c)));
            out += buf;
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
}

} // namespace

void serialize(const Value &v, std::string &out)
{
    switch (v.kind) {
    case ValueKind::Keyword:
    case ValueKind::Wide: out += value_name(v.id); break;
    case ValueKind::Numeric:
        serialize_number(v.number, out);
        if (v.unit != Unit::Number && v.unit != Unit::Integer)
            out += unit_name(v.unit);
        break;
    case ValueKind::Math: serialize_math(v, out); break;
    case ValueKind::MathOp: {
        for (size_t i = 0; i < v.items.size(); i++) {
            if (i) {
                out.push_back(' ');
                out.push_back(static_cast<char>(static_cast<int>(v.number)));
                out.push_back(' ');
            }
            serialize(v.items[i], out);
        }
        break;
    }
    case ValueKind::Color: serialize_color(v, out); break;
    case ValueKind::String: quote(v.text, out); break;
    case ValueKind::Url:
        out += "url(";
        quote(v.text, out);
        out.push_back(')');
        break;
    case ValueKind::FamilyName:
        if (v.keep_pair) /* written as a string */
            quote(v.text, out);
        else
            out += v.text;
        break;
    case ValueKind::CustomIdent:
    case ValueKind::Unparsed: out += v.text; break;
    case ValueKind::Function:
        out += v.id != ValueId::Invalid ? std::string(value_name(v.id)) : v.text;
        out.push_back('(');
        join(v.items, ", ", out);
        out.push_back(')');
        break;
    case ValueKind::LineNames:
        out.push_back('[');
        join(v.items, " ", out);
        out.push_back(']');
        break;
    case ValueKind::List: join(v.items, " ", out); break;
    case ValueKind::CommaList: join(v.items, ", ", out); break;
    case ValueKind::SlashList: join(v.items, " / ", out); break;
    case ValueKind::Pair:
        serialize(v.items[0], out);
        if (v.keep_pair || !(v.items[0] == v.items[1])) {
            out.push_back(' ');
            serialize(v.items[1], out);
        }
        break;
    case ValueKind::RelativeColor:
    case ValueKind::ColorMix:
    case ValueKind::Gradient:
        if (!v.text.empty()) { out += v.text; break; } /* the source, as written */
        [[fallthrough]];
    case ValueKind::Shape:
        if (!v.text.empty()) { out += v.text; break; } /* rect(), xywh(), shape(), ray(): the source */
        /* serialized by their own stages (color.cc, images.cc, shapes.cc); until those exist: as a function */
        out += v.id != ValueId::Invalid ? std::string(value_name(v.id)) : v.text;
        out.push_back('(');
        join(v.items, " ", out);
        out.push_back(')');
        break;
    case ValueKind::Pending:
    case ValueKind::PendingSystemFont: break;
    }
}

std::string serialize(const Value &v)
{
    std::string out;
    serialize(v, out);
    return out;
}

} // namespace veyra::css
