/* What each longhand accepts. The keyword parts come from Blink's property table (the
 * `keywords` of each entry in properties.json); the rest of each grammar is written here
 * from the specs, in the order the properties are used by a GUI first. A property with no
 * grammar yet takes nothing (longhand_supported says which); docs/css-engine.md has the list. */
#include "longhands.h"
#include "gradient.h"
#include "shapes.h"

#include "color.h"
#include "spec_only.h"
#include "strings.h"

#include <algorithm>
#include <array>
#include <mutex>
#include <string>

namespace veyra::css {

using P = PropertyId;
using V = ValueId;

/* ---- property info ---- */

const PropertyInfo &property_info(PropertyId id)
{
    static const std::vector<PropertyInfo> table = [] {
        std::vector<PropertyInfo> t(kPropertyCount);
        for (unsigned i = 1; i < kPropertyCount; i++) {
            PropertyId pid = static_cast<PropertyId>(i);
            PropertyList l = property_longhands(pid);
            t[i] = PropertyInfo { pid, property_inherited(pid), l.size != 0, l.data, l.size };
        }
        return t;
    }();
    unsigned i = static_cast<unsigned>(id);
    return table[i < kPropertyCount ? i : 0];
}

void add_longhand(std::vector<Longhand> &out, PropertyId id, PropertyId shorthand, Value value)
{
    out.push_back(Longhand { id, shorthand, std::move(value) });
}

bool extra_supported(PropertyId id);
Maybe more_longhand(PropertyId id, Stream &s, const Context &c, bool &handled);

namespace {

/* the keywords Blink's table lists for a longhand, as ids */
const std::vector<ValueId> &keywords_of(PropertyId id)
{
    static std::vector<std::vector<ValueId>> cache(kPropertyCount);
    static std::vector<bool> built(kPropertyCount);
    static std::mutex mu;
    std::lock_guard<std::mutex> lock(mu);
    size_t i = static_cast<size_t>(id);
    if (!built[i]) {
        for (const char *k : property_keywords(id)) {
            ValueId v = value_by_name(k);
            if (v != ValueId::Invalid)
                cache[i].push_back(v);
        }
        built[i] = true;
    }
    return cache[i];
}

Maybe keyword_of(PropertyId id, Stream &s)
{
    const std::vector<ValueId> &kw = keywords_of(id);
    if (kw.empty())
        return std::nullopt;
    return consume_ident_of_list(s, kw);
}

/* CSS-wide keywords and `default` are not allowed as a <custom-ident> */
bool reserved_ident(std::string_view w)
{
    static const char *const names[] = { "initial", "inherit", "unset", "default", "revert", "revert-layer" };
    std::string l;
    for (char ch : w) l.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    for (const char *n : names)
        if (l == n) return true;
    return false;
}

/* a <custom-ident> that is not reserved; the keyword ids of other words are fine */
Maybe consume_custom_ident(Stream &s)
{
    const Token &t = s.peek();
    if (t.type != TokenType::Ident || reserved_ident(t.value))
        return std::nullopt;
    return consume_ident(s);
}

constexpr ValueRange kAll = ValueRange::All, kNonNeg = ValueRange::NonNegative;
const UnitlessQuirk kQuirk = UnitlessQuirk::Allow;

Maybe lp(Stream &s, const Context &c, ValueRange r = kNonNeg, UnitlessQuirk q = UnitlessQuirk::Forbid)
{
    return consume_length_or_percent(s, c, r, q, AllowCalcSize::Forbid);
}

template <typename F> Maybe comma_list(Stream &s, F item)
{
    std::vector<Value> items;
    do {
        Maybe v = item(s);
        if (!v)
            return std::nullopt;
        items.push_back(std::move(*v));
    } while (consume_comma(s));
    return Value::list(ValueKind::CommaList, std::move(items));
}

/* a run of values of one grammar, space-separated, 1 to max of them */
template <typename F> Maybe space_list(Stream &s, size_t max, F item)
{
    std::vector<Value> items;
    while (items.size() < max) {
        Maybe v = item(s);
        if (!v)
            break;
        items.push_back(std::move(*v));
    }
    if (items.empty())
        return std::nullopt;
    if (items.size() == 1)
        return std::move(items[0]);
    return Value::list(ValueKind::List, std::move(items));
}

/* ---- families, shadows, transforms, easing ---- */

bool generic_family(std::string_view n)
{
    for (const char *g : { "serif", "sans-serif", "monospace", "cursive", "fantasy", "system-ui", "ui-serif",
                           "ui-sans-serif", "ui-monospace", "ui-rounded", "math", "emoji", "fangsong" })
        if (equal_ignoring_ascii_case(n, g))
            return true;
    return false;
}

/* <string> | <custom-ident>+ (joined by single spaces), or a generic family keyword */
Maybe family_name(Stream &s)
{
    if (Maybe str = consume_string(s)) {
        Value v;
        v.kind = ValueKind::FamilyName;
        v.text = str->text;
        v.keep_pair = true; /* quoted as written */
        return v;
    }
    if (s.peek().type != TokenType::Ident)
        return std::nullopt;
    std::string_view first = s.peek().value;
    if (generic_family(first)) {
        Maybe k = consume_ident(s);
        return k;
    }
    std::string name;
    while (s.peek().type == TokenType::Ident) {
        std::string_view w = s.peek().value;
        if (equal_ignoring_ascii_case(w, "inherit") || equal_ignoring_ascii_case(w, "initial") ||
            equal_ignoring_ascii_case(w, "unset") || equal_ignoring_ascii_case(w, "default"))
            return std::nullopt;
        if (!name.empty())
            name.push_back(' ');
        name += w;
        s.consume_including_ws();
    }
    Value v;
    v.kind = ValueKind::FamilyName;
    v.text = std::move(name);
    return v;
}

/* [ <color> && <length>{2,4} && inset? ]: color, then the lengths, then inset */
Maybe shadow(Stream &s, const Context &c, bool text_shadow)
{
    Maybe color, inset;
    std::vector<Value> lengths;
    for (;;) {
        if (!inset && !text_shadow && (inset = consume_ident_of(s, V::Inset)))
            continue;
        if (!color && (color = consume_color(s, c)))
            continue;
        if (lengths.empty()) {
            for (int i = 0; i < 4; i++) {
                Maybe l = consume_length(s, c, i == 2 && false ? kNonNeg : kAll);
                if (!l)
                    break;
                lengths.push_back(std::move(*l));
            }
            if (!lengths.empty())
                continue;
        }
        break;
    }
    size_t n = lengths.size();
    if (n < 2 || (text_shadow && n > 3))
        return std::nullopt;
    if (n >= 3 && lengths[2].number < 0)
        return std::nullopt; /* blur is non-negative */
    std::vector<Value> items;
    if (color)
        items.push_back(std::move(*color));
    for (Value &l : lengths)
        items.push_back(std::move(l));
    if (inset)
        items.push_back(std::move(*inset));
    return Value::list(ValueKind::List, std::move(items));
}

/* the arguments of a transform function: one letter each; ? makes the rest optional
   L length-percentage, l length, n number, p number or percentage, a angle */
Maybe transform_function(Stream &s, const Context &c)
{
    static const struct { const char *name; const char *args; } kFns[] = {
        { "matrix", "nnnnnn" }, { "matrix3d", "nnnnnnnnnnnnnnnn" }, { "translate", "LL?" }, { "translatex", "L" },
        { "translatey", "L" }, { "translatez", "l" }, { "translate3d", "LLl" }, { "scale", "pp?" },
        { "scalex", "p" }, { "scaley", "p" }, { "scalez", "p" }, { "scale3d", "ppp" }, { "rotate", "a" },
        { "rotatex", "a" }, { "rotatey", "a" }, { "rotatez", "a" }, { "rotate3d", "nnna" }, { "skew", "aa?" },
        { "skewx", "a" }, { "skewy", "a" }, { "perspective", "l" },
    };
    const Token &t = s.peek();
    if (t.type != TokenType::Function)
        return std::nullopt;
    const char *spec = nullptr;
    for (const auto &f : kFns)
        if (equal_ignoring_ascii_case(t.value, f.name))
            spec = f.args;
    if (!spec)
        return std::nullopt;
    V fn = t.id;
    std::string name(t.value);
    Stream inner = s.block();
    inner.consume_ws();
    std::vector<Value> args;
    bool optional = false;
    for (const char *a = spec; *a; a++) {
        if (*a == '?')
            continue;
        optional = a[1] == '?';
        if (!args.empty()) {
            if (!consume_comma(inner)) {
                if (optional)
                    break;
                return std::nullopt;
            }
        }
        Maybe v;
        switch (*a) {
        case 'L': v = lp(inner, c, kAll); break;
        case 'l': v = consume_length(inner, c, kAll); break;
        case 'n': v = consume_number(inner, c, kAll); break;
        case 'p': v = consume_number(inner, c, kAll); if (!v) v = consume_percent(inner, c, kAll); break;
        case 'a': v = consume_angle(inner, c, kQuirk); break;
        }
        if (!v) {
            if (optional && !args.empty())
                break;
            return std::nullopt;
        }
        args.push_back(std::move(*v));
    }
    if (!inner.at_end())
        return std::nullopt;
    Value v;
    v.kind = ValueKind::Function;
    v.id = fn;
    v.text = name;
    v.items = std::move(args);
    s.consume_ws();
    return v;
}

Maybe transform_origin(Stream &s, const Context &c, bool allow_z = true);

/* <basic-shape>: inset() circle() ellipse() polygon() path(), as Function(text = name, items per shape):
   inset: [lengths List] [radii List]?   circle: radius, position   ellipse: rx, ry, position
   polygon: fill-rule keyword, then one Pair per point   path: fill-rule keyword, the path String */
Maybe basic_shape(Stream &s, const Context &c)
{
    const Token &t = s.peek();
    if (t.type != TokenType::Function)
        return std::nullopt;
    std::string name;
    for (char ch : t.value) name.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    if (name == "rect" || name == "xywh" || name == "shape") {
        size_t at = s.save();
        Stream probe = s;
        Stream inner = probe.block();
        s.block();
        std::string src = s.text_since(at);
        s.consume_ws();
        return shape_function(name, inner, c, src);
    }
    if (name != "inset" && name != "circle" && name != "ellipse" && name != "polygon" && name != "path")
        return std::nullopt;
    Stream in = s.block();
    in.consume_ws();
    Value v;
    v.kind = ValueKind::Function;
    v.text = name;
    auto radius = [&]() -> Maybe {
        if (Maybe k = consume_ident_of(in, V::ClosestSide, V::FarthestSide))
            return k;
        return lp(in, c, kNonNeg);
    };
    auto position = [&]() -> bool {
        if (Maybe at = consume_ident_of(in, V::At)) {
            Maybe pos = transform_origin(in, c, false);
            if (!pos) return false;
            v.items.push_back(std::move(*pos));
        } else {
            v.items.push_back(Value::keyword(V::None));
        }
        return true;
    };
    auto fill_rule = [&]() -> bool {
        Maybe r = consume_ident_of(in, V::Nonzero, V::Evenodd);
        if (r) { if (!consume_comma(in)) return false; v.items.push_back(std::move(*r)); }
        else v.items.push_back(Value::keyword(V::Nonzero));
        return true;
    };
    if (name == "inset") {
        std::vector<Value> sides;
        while (sides.size() < 4) { Maybe l = lp(in, c, kAll); if (!l) break; sides.push_back(std::move(*l)); }
        if (sides.empty()) return std::nullopt;
        v.items.push_back(Value::list(ValueKind::List, std::move(sides)));
        if (consume_ident_of(in, V::Round)) {
            std::vector<Value> radii;
            while (radii.size() < 4) { Maybe l = lp(in, c, kNonNeg); if (!l) break; radii.push_back(std::move(*l)); }
            if (radii.empty()) return std::nullopt;
            v.items.push_back(Value::list(ValueKind::List, std::move(radii)));
        }
    } else if (name == "circle") {
        Maybe r = radius();
        v.items.push_back(r ? std::move(*r) : Value::keyword(V::FarthestSide));
        if (!position()) return std::nullopt;
    } else if (name == "ellipse") {
        Maybe a = radius();
        Maybe b = a ? radius() : std::nullopt;
        if (a && !b) b = a; /* one radius serves both */
        v.items.push_back(a ? std::move(*a) : Value::keyword(V::FarthestSide));
        v.items.push_back(b ? std::move(*b) : Value::keyword(V::FarthestSide));
        if (!position()) return std::nullopt;
    } else if (name == "polygon") {
        if (!fill_rule()) return std::nullopt;
        for (;;) {
            Maybe x = lp(in, c, kAll), y = x ? lp(in, c, kAll) : std::nullopt;
            if (!x || !y) return std::nullopt;
            v.items.push_back(Value::pair(std::move(*x), std::move(*y), true));
            if (!consume_comma(in)) break;
        }
    } else {
        if (!fill_rule()) return std::nullopt;
        Maybe str = consume_string(in);
        if (!str || !valid_path_data(str->text)) return std::nullopt;
        v.items.push_back(std::move(*str));
    }
    in.consume_ws();
    if (!in.at_end())
        return std::nullopt;
    s.consume_ws();
    return v;
}

/* clip-path: none | <url> | <basic-shape> || <geometry-box> */
Maybe clip_path(Stream &s, const Context &c)
{
    if (Maybe k = consume_ident_of(s, V::None))
        return k;
    if (Maybe u = consume_url(s))
        return u;
    Maybe shape = basic_shape(s, c);
    const V hbb = value_by_name("half-border-box");
    Maybe box = consume_ident_of(s, V::MarginBox, V::BorderBox, V::PaddingBox, V::ContentBox, V::FillBox, V::StrokeBox, V::ViewBox, hbb);
    if (!shape && !box) {
        return std::nullopt;
    }
    if (!shape) { shape = basic_shape(s, c); if (!shape) return box; }
    if (!box) {
        box = consume_ident_of(s, V::MarginBox, V::BorderBox, V::PaddingBox, V::ContentBox, V::FillBox, V::StrokeBox, V::ViewBox, hbb);
    }
    if (!box) return shape;
    return Value::list(ValueKind::List, { std::move(*shape), std::move(*box) });
}

/* none | [ <filter-function> | <url> ]+ ; a function is Function(text = lowercase name, items = its arguments) */
Maybe filter_list(Stream &s, const Context &c)
{
    if (Maybe k = consume_ident_of(s, V::None))
        return k;
    std::vector<Value> fns;
    for (;;) {
        if (Maybe u = consume_url(s)) { fns.push_back(std::move(*u)); continue; }
        const Token &t = s.peek();
        if (t.type != TokenType::Function)
            break;
        std::string name;
        for (char ch : t.value) name.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        V fn = t.id;
        Maybe arg;
        std::vector<Value> args;
        enum { Length, Amount, Angle, Shadow } kind;
        if (name == "blur") kind = Length;
        else if (name == "hue-rotate") kind = Angle;
        else if (name == "drop-shadow") kind = Shadow;
        else if (name == "brightness" || name == "contrast" || name == "grayscale" || name == "invert" ||
                 name == "opacity" || name == "saturate" || name == "sepia") kind = Amount;
        else
            return std::nullopt;
        Stream inner = s.block();
        inner.consume_ws();
        switch (kind) {
        case Length: arg = inner.at_end() ? Maybe(Value::numeric(0, Unit::Px)) : consume_length(inner, c, kNonNeg); break;
        case Angle: arg = inner.at_end() ? Maybe(Value::numeric(0, Unit::Deg)) : consume_angle(inner, c, UnitlessQuirk::Allow); break;
        case Shadow: arg = inner.at_end() ? std::nullopt : shadow(inner, c, true); break;
        case Amount:
            if (inner.at_end()) { arg = Value::numeric(1, Unit::Number); break; }
            arg = consume_number(inner, c, kNonNeg);
            if (!arg) arg = consume_percent(inner, c, kNonNeg);
            break;
        }
        inner.consume_ws();
        if (!arg || !inner.at_end())
            return std::nullopt;
        args.push_back(std::move(*arg));
        Value v;
        v.kind = ValueKind::Function;
        v.id = fn;
        v.text = name;
        v.items = std::move(args);
        s.consume_ws();
        fns.push_back(std::move(v));
    }
    if (fns.empty())
        return std::nullopt;
    return Value::list(ValueKind::List, std::move(fns));
}

Maybe easing(Stream &s, const Context &c)
{
    if (Maybe k = consume_ident_of(s, V::Linear, V::Ease, V::EaseIn, V::EaseOut, V::EaseInOut, V::StepStart,
                                   V::StepEnd))
        return k;
    const Token &t = s.peek();
    if (t.is_function("cubic-bezier")) {
        Stream inner = s.block();
        inner.consume_ws();
        std::vector<Value> a;
        for (int i = 0; i < 4; i++) {
            if (i && !consume_comma(inner))
                return std::nullopt;
            Maybe n = consume_number(inner, c, kAll);
            if (!n || ((i == 0 || i == 2) && (n->number < 0 || n->number > 1)))
                return std::nullopt;
            a.push_back(std::move(*n));
        }
        if (!inner.at_end())
            return std::nullopt;
        s.consume_ws();
        Value v;
        v.kind = ValueKind::Function;
        v.id = V::CubicBezier;
        v.items = std::move(a);
        return v;
    }
    if (t.is_function("linear")) {
        /* linear( [ <number> && <percentage>{0,2} ]# ) (css-easing-2) */
        Stream inner = s.block();
        inner.consume_ws();
        std::vector<Value> stops;
        do {
            inner.consume_ws();
            Maybe out, at1, at2;
            for (int k = 0; k < 3; k++) {
                if (!out) if ((out = consume_number(inner, c, kAll))) { inner.consume_ws(); continue; }
                Maybe pct = consume_percent(inner, c, kAll);
                if (!pct) break;
                inner.consume_ws();
                if (!at1) at1 = pct; else if (!at2) at2 = pct; else return std::nullopt;
            }
            if (!out) return std::nullopt;
            if (!at1) { stops.push_back(std::move(*out)); continue; }
            std::vector<Value> parts { std::move(*out), std::move(*at1) };
            if (at2) parts.push_back(std::move(*at2));
            stops.push_back(Value::list(ValueKind::List, std::move(parts)));
        } while (consume_comma(inner));
        if (!inner.at_end() || stops.size() < 2)
            return std::nullopt;
        s.consume_ws();
        Value v;
        v.kind = ValueKind::Function;
        v.id = V::Linear;
        v.items = std::move(stops);
        return v;
    }
    if (t.is_function("steps")) {
        Stream inner = s.block();
        inner.consume_ws();
        Maybe n = consume_integer(inner, c, 1);
        if (!n)
            return std::nullopt;
        std::vector<Value> a;
        a.push_back(std::move(*n));
        if (consume_comma(inner)) {
            Maybe pos = consume_ident_of(inner, V::JumpStart, V::JumpEnd, V::JumpNone, V::JumpBoth, V::Start, V::End);
            if (!pos)
                return std::nullopt;
            a.push_back(std::move(*pos));
        }
        if (!inner.at_end())
            return std::nullopt;
        s.consume_ws();
        Value v;
        v.kind = ValueKind::Function;
        v.id = V::Steps;
        v.items = std::move(a);
        return v;
    }
    return std::nullopt;
}

Maybe image(Stream &s, const Context &c);

/* image(), image-set(), cross-fade(), light-dark() and paint(): checked, then kept as their source */
bool valid_image_function(const std::string &name, Stream in, const Context &c)
{
    auto color = [&](Stream &t) { return consume_color(t, c).has_value(); };
    auto img = [&](Stream &t) {
        size_t at = t.save();
        if (image(t, c)) return true;
        t.restore(at);
        return consume_string(t).has_value();
    };
    if (name == "paint") {
        if (!consume_ident(in)) return false;
        while (!in.at_end()) { if (!consume_comma(in)) return false; in.consume_ws(); while (!in.at_end() && !(in.peek().type == TokenType::Comma)) in.consume(); }
        return true;
    }
    if (name == "element" || name == "-webkit-canvas")
        return !in.at_end();
    if (name == "image") {
        if (in.at_end()) return false;
        Maybe u = consume_url(in);
        bool is_color = false;
        if (!u) { if (consume_string(in)) { /* a string is a url */ } else if (color(in)) is_color = true; else return false; }
        if (consume_comma(in)) return !is_color && color(in) && in.at_end();
        return in.at_end();
    }
    if (name == "light-dark") {
        if (!img(in) || !consume_comma(in) || !img(in)) return false;
        return in.at_end();
    }
    if (name == "cross-fade" || name == "-webkit-cross-fade") {
        do {
            size_t at = in.save();
            bool lead = consume_percent(in, c, ValueRange::NonNegative).has_value();
            if (!img(in) && !color(in)) return false;
            if (!lead) consume_percent(in, c, ValueRange::NonNegative);
            (void)at;
        } while (consume_comma(in));
        return in.at_end();
    }
    /* image-set */
    do {
        if (!img(in)) return false;
        consume_resolution(in, c);
        if (in.peek().is_function("type")) in.block(), in.consume_ws();
    } while (consume_comma(in));
    return in.at_end();
}

/* an <image>: url() for now, and gradients kept as their source until images.cc exists */
Maybe image(Stream &s, const Context &c)
{
    if (Maybe u = consume_url(s))
        return u;
    const Token &t = s.peek();
    if (t.type == TokenType::Function &&
        (t.is_function("linear-gradient") || t.is_function("radial-gradient") || t.is_function("conic-gradient") ||
         t.is_function("repeating-linear-gradient") || t.is_function("repeating-radial-gradient") ||
         t.is_function("repeating-conic-gradient"))) {
        Value v;
        v.kind = ValueKind::Gradient;
        v.id = t.id;
        size_t at = s.save();
        {
            std::string fname(t.value);
            for (char &ch : fname) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            Stream probe = s;
            Stream inner = probe.block();
            if (!valid_gradient(fname, inner, c))
                return std::nullopt;
        }
        s.block();
        v.text = s.text_since(at); /* the source, until images.cc parses it */
        s.consume_ws();
        return v;
    }
    if (t.type == TokenType::Function) {
        std::string fname(t.value);
        for (char &ch : fname) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (fname == "image" || fname == "image-set" || fname == "-webkit-image-set" || fname == "cross-fade" || fname == "-webkit-cross-fade" ||
            fname == "light-dark" || fname == "paint" || fname == "element" || fname == "-webkit-canvas") {
            size_t at = s.save();
            Stream probe = s;
            Stream in = probe.block();
            in.consume_ws();
            if (!valid_image_function(fname, in, c))
                return std::nullopt;
            s.block();
            Value v;
            v.kind = ValueKind::Shape;
            v.text = s.text_since(at);
            s.consume_ws();
            return v;
        }
    }
    return std::nullopt;
}

Maybe bg_size_item(Stream &s, const Context &c)
{
    if (Maybe k = consume_ident_of(s, V::Cover, V::Contain))
        return k;
    Maybe w = consume_ident_of(s, V::Auto);
    if (!w)
        w = lp(s, c);
    if (!w)
        return std::nullopt;
    Maybe h = consume_ident_of(s, V::Auto);
    if (!h)
        h = lp(s, c);
    if (!h)
        return w;
    return Value::pair(std::move(*w), std::move(*h), true);
}

Maybe bg_repeat_item(Stream &s)
{
    if (Maybe k = consume_ident_of(s, V::RepeatX, V::RepeatY))
        return k;
    Maybe a = consume_ident_of(s, V::Repeat, V::Space, V::Round, V::NoRepeat);
    if (!a)
        return std::nullopt;
    Maybe b = consume_ident_of(s, V::Repeat, V::Space, V::Round, V::NoRepeat);
    if (!b)
        return a;
    return Value::pair(std::move(*a), std::move(*b), true);
}

Maybe bg_position_axis(Stream &s, const Context &c, bool x)
{
    Maybe k = x ? consume_ident_of(s, V::Left, V::Right, V::Center) : consume_ident_of(s, V::Top, V::Bottom, V::Center);
    if (k) {
        if (k->id == V::Center)
            return k;
        if (Maybe off = lp(s, c, kAll, kQuirk)) /* an offset from that edge */
            return Value::list(ValueKind::List, { std::move(*k), std::move(*off) });
        return k;
    }
    return lp(s, c, kAll, kQuirk);
}

/* align-content and the like: normal | stretch | baseline | [safe|unsafe]? position | distribution */
Maybe alignment(Stream &s, bool allow_left_right)
{
    if (Maybe k = consume_ident_of(s, V::Normal, V::Stretch, V::SpaceBetween, V::SpaceAround, V::SpaceEvenly,
                                   V::Baseline, V::Auto, V::Legacy))
        return k;
    if (Maybe b = consume_ident_of(s, V::First, V::Last)) {
        Maybe base = consume_ident_of(s, V::Baseline);
        if (!base)
            return std::nullopt;
        return Value::list(ValueKind::List, { std::move(*b), std::move(*base) });
    }
    Maybe overflow = consume_ident_of(s, V::Safe, V::Unsafe);
    Maybe pos = consume_ident_of(s, V::Center, V::Start, V::End, V::FlexStart, V::FlexEnd, V::SelfStart, V::SelfEnd);
    if (!pos && allow_left_right)
        pos = consume_ident_of(s, V::Left, V::Right);
    if (!pos)
        return overflow ? std::nullopt : std::nullopt;
    if (overflow)
        return Value::list(ValueKind::List, { std::move(*overflow), std::move(*pos) });
    return pos;
}

/* grid tracks: <line-names>? [ <track-size> <line-names>? ]+, with repeat() */
Maybe track_size(Stream &s, const Context &c);

Maybe track_breadth(Stream &s, const Context &c, bool flex_ok)
{
    if (Maybe k = consume_ident_of(s, V::Auto, V::MinContent, V::MaxContent))
        return k;
    if (flex_ok && s.peek().type == TokenType::Dimension)
        if (Maybe f = consume_flex(s, c, kNonNeg))
            return f;
    return lp(s, c);
}

Maybe track_size(Stream &s, const Context &c)
{
    const Token &t = s.peek();
    if (t.is_function("minmax")) {
        Stream inner = s.block();
        inner.consume_ws();
        Maybe lo = track_breadth(inner, c, false);
        if (!lo || !consume_comma(inner))
            return std::nullopt;
        Maybe hi = track_breadth(inner, c, true);
        if (!hi || !inner.at_end())
            return std::nullopt;
        s.consume_ws();
        Value v;
        v.kind = ValueKind::Function;
        v.id = V::Minmax;
        v.items.push_back(std::move(*lo));
        v.items.push_back(std::move(*hi));
        return v;
    }
    if (t.is_function("fit-content")) {
        Stream inner = s.block();
        inner.consume_ws();
        Maybe l = lp(inner, c);
        if (!l || !inner.at_end())
            return std::nullopt;
        s.consume_ws();
        Value v;
        v.kind = ValueKind::Function;
        v.id = V::FitContent;
        v.items.push_back(std::move(*l));
        return v;
    }
    return track_breadth(s, c, true);
}

Maybe line_names(Stream &s)
{
    const Token &t = s.peek();
    if (t.type != TokenType::LeftBracket)
        return std::nullopt;
    Stream inner = s.block();
    inner.consume_ws();
    std::vector<Value> names;
    while (!inner.at_end()) {
 std::string w;
        for (char ch : inner.peek().value) w.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        if (w == "span" || w == "auto" || reserved_ident(w))
            return std::nullopt;
        Maybe n = consume_ident(inner);
        if (!n)
            return std::nullopt;
        names.push_back(std::move(*n));
    }
    s.consume_ws();
    return Value::list(ValueKind::LineNames, std::move(names));
}

bool track_items(Stream &s, const Context &c, std::vector<Value> &out, bool in_repeat)
{
    for (;;) {
        if (Maybe n = line_names(s)) {
            if (!out.empty() && out.back().kind == ValueKind::LineNames) return false; /* names come once between tracks */
            out.push_back(std::move(*n));
            continue;
        }
        if (s.peek().is_function("repeat") && !in_repeat) {
            Stream inner = s.block();
            inner.consume_ws();
            Maybe count = consume_integer(inner, c, 1);
            if (!count)
                count = consume_ident_of(inner, V::AutoFill, V::AutoFit);
            if (!count || !consume_comma(inner))
                return false;
            std::vector<Value> body;
            if (!track_items(inner, c, body, true) || !inner.at_end() || body.empty())
                return false;
            s.consume_ws();
            Value v;
            v.kind = ValueKind::Function;
            v.id = V::Repeat;
            v.items.push_back(std::move(*count));
            v.items.push_back(Value::list(ValueKind::List, std::move(body)));
            out.push_back(std::move(v));
            continue;
        }
        if (Maybe t = track_size(s, c)) { out.push_back(std::move(*t)); continue; }
        return true;
    }
}

/* a <fixed-size>: what auto repeats may hold */
bool fixed_size(const Value &v)
{
    if (v.kind == ValueKind::Numeric) return v.unit != Unit::Fr;
    if (v.kind == ValueKind::Function && v.id == V::Minmax && v.items.size() == 2) {
        auto fixed_breadth = [](const Value &b) { return b.kind != ValueKind::Keyword && !(b.kind == ValueKind::Numeric && b.unit == Unit::Fr); };
        auto inflexible = [](const Value &b) { return !(b.kind == ValueKind::Numeric && b.unit == Unit::Fr); };
        return (fixed_breadth(v.items[0])) || (inflexible(v.items[0]) && fixed_breadth(v.items[1]));
    }
    return v.kind == ValueKind::Math || v.kind == ValueKind::Function ? v.id != V::FitContent && v.id != V::Minmax : false;
}

/* subgrid [ <line-names> | repeat(<integer>, <line-names>+) ]*: the grid takes the parent's tracks in this axis */
Maybe subgrid_list(Stream &s, const Context &c)
{
    if (s.peek().type != TokenType::Ident || s.peek_id() != V::Subgrid)
        return std::nullopt;
    std::vector<Value> items;
    items.push_back(std::move(*consume_ident(s)));
    for (;;) {
        if (Maybe n = line_names(s)) { items.push_back(std::move(*n)); continue; }
        if (s.peek().is_function("repeat")) {
            Stream inner = s.block();
            inner.consume_ws();
            Maybe count = consume_integer(inner, c, 1);
            if (!count) count = consume_ident_of(inner, V::AutoFill);
            if (!count || !consume_comma(inner)) return std::nullopt;
            std::vector<Value> body;
            while (Maybe n = line_names(inner)) body.push_back(std::move(*n));
            if (body.empty() || !inner.at_end()) return std::nullopt;
            s.consume_ws();
            Value v;
            v.kind = ValueKind::Function;
            v.id = V::Repeat;
            v.items.push_back(std::move(*count));
            v.items.push_back(Value::list(ValueKind::List, std::move(body)));
            items.push_back(std::move(v));
            continue;
        }
        break;
    }
    return Value::list(ValueKind::List, std::move(items));
}

Maybe track_list(Stream &s, const Context &c)
{
    std::vector<Value> items;
    if (!track_items(s, c, items, false) || items.empty())
        return std::nullopt;
    int tracks = 0, auto_repeats = 0;
    bool all_fixed = true;
    for (const Value &v : items) {
        if (v.kind == ValueKind::LineNames) continue;
        tracks++;
        if (v.kind == ValueKind::Function && v.id == V::Repeat && !v.items.empty()) {
            bool is_auto = v.items[0].kind == ValueKind::Keyword;
            if (is_auto) {
                auto_repeats++;
            } else {
                for (const Value &b : v.items[1].items)
                    if (b.kind != ValueKind::LineNames && !fixed_size(b)) all_fixed = false;
            }
        } else if (!fixed_size(v)) all_fixed = false;
    }
    if (tracks == 0 || auto_repeats > 1 || (auto_repeats == 1 && !all_fixed))
        return std::nullopt;
    return Value::list(ValueKind::List, std::move(items));
}

/* auto | <custom-ident> | [ <integer> && <custom-ident>? ] | [ span && [ <integer> || <custom-ident> ] ] */
Maybe grid_line(Stream &s, const Context &c)
{
    if (Maybe k = consume_ident_of(s, V::Auto))
        return k;
    std::vector<Value> parts;
    Maybe span = consume_ident_of(s, V::Span);
    Maybe num, name;
    for (int i = 0; i < 2; i++) {
        if (!num && (num = consume_integer(s, c)))
            continue;
        if (!name && s.peek().type == TokenType::Ident && s.peek_id() != V::Span && s.peek_id() != V::Auto &&
            (name = consume_ident(s)))
            continue;
        break;
    }
    if (!span && !num && !name)
        return std::nullopt;
    if (span && num && num->number <= 0)
        return std::nullopt;
    if (num && num->number == 0)
        return std::nullopt;
    if (span) parts.push_back(std::move(*span));
    if (num) parts.push_back(std::move(*num));
    if (name) parts.push_back(std::move(*name));
    return parts.size() == 1 ? std::move(parts[0]) : Value::list(ValueKind::List, std::move(parts));
}

/* transform-origin: up to three of left|center|right|top|bottom|<lp>, z a length */
Maybe transform_origin(Stream &s, const Context &c, bool allow_z)
{
    std::vector<Value> items;
    auto kw = [&]() { return consume_ident_of(s, V::Left, V::Center, V::Right, V::Top, V::Bottom); };
    auto is_x = [](const Value &v) { return v.kind == ValueKind::Keyword && (v.id == V::Left || v.id == V::Right); };
    auto is_y = [](const Value &v) { return v.kind == ValueKind::Keyword && (v.id == V::Top || v.id == V::Bottom); };
    /* the edge-offset form: [left|right] <lp> [top|bottom] <lp> in either order */
    {
        size_t at = s.save();
        Maybe k1 = kw();
        Maybe o1 = k1 && k1->id != V::Center ? lp(s, c, kAll) : std::nullopt;
        Maybe k2 = o1 ? kw() : std::nullopt;
        Maybe o2 = k2 && k2->id != V::Center ? lp(s, c, kAll) : std::nullopt;
        if (o1 && o2 && ((is_x(*k1) && is_y(*k2)) || (is_y(*k1) && is_x(*k2)))) {
            if (!allow_z) { /* a position */ }
            return Value::list(ValueKind::List, { std::move(*k1), std::move(*o1), std::move(*k2), std::move(*o2) });
        }
        s.restore(at);
    }
    for (int i = 0; i < 2; i++) {
        Maybe v = kw();
        if (!v)
            v = lp(s, c, kAll);
        if (!v)
            break;
        items.push_back(std::move(*v));
    }
    if (items.empty())
        return std::nullopt;
    if (items.size() == 2) {
        const Value &a = items[0], &b = items[1];
        bool a_kw = a.kind == ValueKind::Keyword, b_kw = b.kind == ValueKind::Keyword;
        bool a_c = a_kw && a.id == V::Center, b_c = b_kw && b.id == V::Center;
        bool ok;
        if (is_y(a)) ok = is_x(b) || b_c;
        else if (is_x(b)) ok = is_y(a) ? true : (a_c);
        else if (is_x(a)) ok = is_y(b) || b_c || !b_kw;
        else if (is_y(b)) ok = a_c || !a_kw;
        else ok = true;
        if (!ok)
            return std::nullopt;
        if (allow_z)
            if (Maybe z = consume_length(s, c, kAll))
                items.push_back(std::move(*z));
    }
    return items.size() == 1 ? std::move(items[0]) : Value::list(ValueKind::List, std::move(items));
}

/* ---- the grammars ---- */

/* the part of each longhand's grammar beyond its keywords; nullopt if it has none or fails */
Maybe typed(PropertyId id, Stream &s, const Context &c, bool *known = nullptr)
{
    if (known)
        *known = true;
    switch (id) {
    case P::AlignContent: case P::JustifyContent: return alignment(s, id == P::JustifyContent);
    case P::AlignItems: case P::JustifyItems: return alignment(s, id == P::JustifyItems);
    case P::TransformOrigin: return transform_origin(s, c);
    case P::Cursor: {
        /* [ <url> [ <x> <y> ]? , ]* <keyword> */
        std::vector<Value> items;
        for (;;) {
            Maybe u = consume_url(s);
            if (!u) {
                Maybe k = keyword_of(id, s);
                if (!k || items.empty())
                    return std::nullopt;
                items.push_back(std::move(*k));
                return Value::list(ValueKind::CommaList, std::move(items));
            }
            std::vector<Value> parts;
            parts.push_back(std::move(*u));
            if (Maybe x = consume_number(s, c, kAll)) {
                Maybe y = consume_number(s, c, kAll);
                if (!y)
                    return std::nullopt;
                parts.push_back(std::move(*x));
                parts.push_back(std::move(*y));
            }
            items.push_back(parts.size() == 1 ? std::move(parts[0]) : Value::list(ValueKind::List, std::move(parts)));
            if (!consume_comma(s))
                return std::nullopt;
        }
    }
    case P::GridTemplateColumns: case P::GridTemplateRows: {
        if (Maybe k = consume_ident_of(s, V::None))
            return k;
        if (Maybe sg = subgrid_list(s, c))
            return sg;
        return track_list(s, c);
    }
    case P::GridAutoColumns: case P::GridAutoRows: return space_list(s, 64, [&](Stream &t) { return track_size(t, c); });
    case P::GridRowStart: case P::GridRowEnd: case P::GridColumnStart: case P::GridColumnEnd: return grid_line(s, c);
    case P::ObjectPosition: {
        Value x, y;
        auto item = [&]() -> Maybe {
            if (Maybe k = consume_ident_of(s, V::Left, V::Right, V::Top, V::Bottom, V::Center))
                return k;
            return lp(s, c, kAll);
        };
        Maybe a = item();
        if (!a)
            return std::nullopt;
        Maybe b = item();
        return b ? Maybe(Value::pair(std::move(*a), std::move(*b), true)) : a;
    }
    /* sizes and spacing */
    case P::Width: case P::Height: case P::MinWidth: case P::MinHeight: case P::MaxWidth: case P::MaxHeight:
    case P::InlineSize: case P::BlockSize: case P::MinInlineSize: case P::MinBlockSize: case P::MaxInlineSize:
    case P::MaxBlockSize: case P::FlexBasis:
        return consume_length_or_percent(s, c, kNonNeg, kQuirk, AllowCalcSize::WithAutoAndContent);
    case P::PaddingTop: case P::PaddingRight: case P::PaddingBottom: case P::PaddingLeft:
    case P::PaddingBlockStart: case P::PaddingBlockEnd: case P::PaddingInlineStart: case P::PaddingInlineEnd:
        return lp(s, c, kNonNeg, kQuirk);
    case P::MarginTop: case P::MarginRight: case P::MarginBottom: case P::MarginLeft: case P::MarginBlockStart:
    case P::MarginBlockEnd: case P::MarginInlineStart: case P::MarginInlineEnd: case P::Top: case P::Right:
    case P::Bottom: case P::Left: case P::InsetBlockStart: case P::InsetBlockEnd: case P::InsetInlineStart:
    case P::InsetInlineEnd:
        return lp(s, c, kAll, kQuirk);
    case P::ScrollMarginTop: case P::ScrollMarginRight: case P::ScrollMarginBottom: case P::ScrollMarginLeft:
    case P::ScrollMarginBlockStart: case P::ScrollMarginBlockEnd: case P::ScrollMarginInlineStart:
    case P::ScrollMarginInlineEnd:
        return consume_length(s, c, kAll);
    case P::ScrollPaddingTop: case P::ScrollPaddingRight: case P::ScrollPaddingBottom: case P::ScrollPaddingLeft:
    case P::ScrollPaddingBlockStart: case P::ScrollPaddingBlockEnd: case P::ScrollPaddingInlineStart:
    case P::ScrollPaddingInlineEnd:
        return lp(s, c);
    case P::RowGap: case P::ColumnGap: return lp(s, c);
    case P::TextIndent: return lp(s, c, kAll);
    case P::OutlineOffset: return consume_length(s, c, kAll);
    case P::BorderTopWidth: case P::BorderRightWidth: case P::BorderBottomWidth: case P::BorderLeftWidth:
    case P::BorderBlockStartWidth: case P::BorderBlockEndWidth: case P::BorderInlineStartWidth:
    case P::BorderInlineEndWidth: case P::OutlineWidth: case P::ColumnRuleWidth:
        return consume_length(s, c, kNonNeg, kQuirk);
    case P::BorderTopLeftRadius: case P::BorderTopRightRadius: case P::BorderBottomLeftRadius:
    case P::BorderBottomRightRadius: case P::BorderStartStartRadius: case P::BorderStartEndRadius:
    case P::BorderEndStartRadius: case P::BorderEndEndRadius: {
        Maybe h = lp(s, c);
        if (!h)
            return std::nullopt;
        Maybe v = lp(s, c);
        return Value::pair(std::move(*h), std::move(v ? *v : *h), false);
    }
    case P::LetterSpacing: case P::WordSpacing: return consume_length(s, c, kAll);
    case P::FontSize: return lp(s, c, kNonNeg, kQuirk);
    case P::LineHeight:
        if (Maybe n = consume_number(s, c, kNonNeg))
            return n;
        return lp(s, c);
    case P::FontWeight: {
        Maybe n = consume_number(s, c, kAll);
        if (n && n->kind == ValueKind::Numeric && (n->number < 1 || n->number > 1000))
            return std::nullopt;
        return n;
    }
    case P::TabSize:
        if (Maybe n = consume_number(s, c, kNonNeg))
            return n;
        return consume_length(s, c, kNonNeg);

    /* numbers */
    case P::FlexGrow: case P::FlexShrink: return consume_number(s, c, kNonNeg);
    case P::Order: case P::Widows: case P::Orphans: return consume_integer(s, c);
    case P::ZIndex: return consume_integer(s, c);
    case P::Opacity: case P::FillOpacity: case P::StrokeOpacity: case P::FloodOpacity: case P::StopOpacity: {
        if (Maybe n = consume_number(s, c, kAll))
            return n;
        return consume_percent(s, c, kAll);
    }

    /* colors */
    case P::Color: case P::BackgroundColor: case P::BorderTopColor: case P::BorderRightColor:
    case P::BorderBottomColor: case P::BorderLeftColor: case P::BorderBlockStartColor: case P::BorderBlockEndColor:
    case P::BorderInlineStartColor: case P::BorderInlineEndColor: case P::OutlineColor: case P::ColumnRuleColor:
    case P::TextDecorationColor: case P::CaretColor: case P::AccentColor: case P::TextEmphasisColor:
    case P::WebkitTextFillColor: case P::WebkitTextStrokeColor: case P::WebkitTapHighlightColor:
        return consume_color(s, c);

    /* text */
    case P::FontFamily: return comma_list(s, [](Stream &t) { return family_name(t); });
    case P::TextShadow: return comma_list(s, [&](Stream &t) { return shadow(t, c, true); });
    case P::BoxShadow: return comma_list(s, [&](Stream &t) { return shadow(t, c, false); });
    case P::Transform: {
        std::vector<Value> fns;
        while (Maybe f = transform_function(s, c))
            fns.push_back(std::move(*f));
        if (fns.empty())
            return std::nullopt;
        return Value::list(ValueKind::List, std::move(fns));
    }
    case P::Content: {
        std::vector<Value> items;
        for (;;) {
            if (Maybe str = consume_string(s)) { items.push_back(std::move(*str)); continue; }
            if (Maybe u = consume_url(s)) { items.push_back(std::move(*u)); continue; }
            break;
        }
        if (items.empty())
            return std::nullopt;
        return Value::list(ValueKind::List, std::move(items));
    }

    /* backgrounds */
    case P::MaskImage: case P::BackgroundImage: return comma_list(s, [&](Stream &t) -> Maybe {
        if (Maybe k = consume_ident_of(t, V::None))
            return k;
        return image(t, c);
    });
    case P::MaskSize: case P::BackgroundSize: return comma_list(s, [&](Stream &t) { return bg_size_item(t, c); });
    case P::MaskRepeat: case P::BackgroundRepeat: return comma_list(s, [](Stream &t) { return bg_repeat_item(t); });
    case P::WebkitMaskPositionX: case P::BackgroundPositionX: return comma_list(s, [&](Stream &t) { return bg_position_axis(t, c, true); });
    case P::WebkitMaskPositionY: case P::BackgroundPositionY: return comma_list(s, [&](Stream &t) { return bg_position_axis(t, c, false); });
    case P::BackgroundAttachment: case P::BackgroundClip: case P::BackgroundOrigin: return std::nullopt; /* keyword lists */

    /* motion */
    case P::TransitionDuration: case P::TransitionDelay: case P::AnimationDelay:
        return comma_list(s, [&](Stream &t) { return consume_time(t, c, id == P::TransitionDuration ? kNonNeg : kAll); });
    case P::TransitionTimingFunction: case P::AnimationTimingFunction:
        return comma_list(s, [&](Stream &t) { return easing(t, c); });
    case P::TransitionProperty:
        return comma_list(s, [](Stream &t) -> Maybe {
            if (Maybe k = consume_ident_of(t, V::All, V::None))
                return k;
            return consume_ident(t);
        });
    case P::AnimationDuration:
        return comma_list(s, [&](Stream &t) -> Maybe {
            if (Maybe k = consume_ident_of(t, V::Auto))
                return k;
            return consume_time(t, c, kNonNeg);
        });
    case P::AnimationName:
        return comma_list(s, [](Stream &t) -> Maybe {
            if (Maybe k = consume_ident_of(t, V::None))
                return k;
            if (Maybe str = consume_string(t))
                return str;
            return consume_custom_ident(t);
        });
    case P::AnimationIterationCount:
        return comma_list(s, [&](Stream &t) -> Maybe {
            if (Maybe k = consume_ident_of(t, V::Infinite))
                return k;
            return consume_number(t, c, kNonNeg);
        });
    default: break;
    }
    if (known)
        *known = false;
    return std::nullopt;
}

/* longhands whose value is a comma list of a keyword grammar */
bool keyword_list_property(PropertyId id)
{
    switch (id) {
    case P::BackgroundAttachment: case P::BackgroundClip: case P::BackgroundOrigin: case P::AnimationDirection:
    case P::AnimationFillMode: case P::AnimationPlayState: case P::AnimationComposition: case P::MaskClip:
    case P::MaskOrigin: case P::MaskComposite: case P::MaskMode: return true;
    default: return false;
    }
}

} // namespace

bool longhand_supported(PropertyId id)
{
    if (property_info(id).is_shorthand)
        return shorthand_supported(id);
    if (!keywords_of(id).empty())
        return true;
    switch (id) { /* the grammars parse_longhand handles before the generic path */
    case P::ListStyleType: case P::GridTemplateAreas: case P::GridAutoFlow: case P::Translate: case P::Rotate:
    case P::Scale: case P::Perspective: case P::PerspectiveOrigin: case P::Filter: case P::BackdropFilter:
    case P::ClipPath: case P::WebkitBorderHorizontalSpacing: case P::WebkitBorderVerticalSpacing:
    case P::TextDecorationLine: case P::GridTemplateColumns: case P::GridTemplateRows: case P::GridAutoColumns:
    case P::GridAutoRows:
        return true;
    default: break;
    }
    if (extra_supported(id))
        return true;
    bool known = false;
    Stream empty;
    Context ctx;
    {
        bool ported = true;
        Stream probe;
        spec_only_longhand(id, probe, ctx, ported);
        if (ported) return true;
    }
    typed(id, empty, ctx, &known);
    return known;
}

/* none | [ underline || overline || line-through || blink ] | spelling-error | grammar-error */
Maybe text_decoration_line(Stream &s)
{
    if (Maybe k = consume_ident_of(s, V::None, V::SpellingError, V::GrammarError))
        return k;
    bool has[4] = { false, false, false, false };
    for (;;) {
        size_t at = s.save();
        Maybe k = consume_ident_of(s, V::Underline, V::Overline, V::LineThrough, V::Blink);
        if (!k) { s.restore(at); break; }
        int i = k->id == V::Underline ? 0 : k->id == V::Overline ? 1 : k->id == V::LineThrough ? 2 : 3;
        if (has[i]) return std::nullopt;
        has[i] = true;
        s.consume_ws();
    }
    static const V order[4] = { V::Underline, V::Overline, V::LineThrough, V::Blink };
    std::vector<Value> items;
    for (int i = 0; i < 4; i++)
        if (has[i]) items.push_back(Value::keyword(order[i]));
    if (items.empty()) return std::nullopt;
    if (items.size() == 1) return items[0];
    return Value::list(ValueKind::List, std::move(items));
}

/* translate: none | <length-percentage> [ <length-percentage> <length>? ]? (a List) */
Maybe translate_property(Stream &s, const Context &c)
{
    if (Maybe k = consume_ident_of(s, V::None))
        return k;
    std::vector<Value> items;
    Maybe x = lp(s, c, kAll);
    if (!x)
        return std::nullopt;
    items.push_back(std::move(*x));
    if (Maybe y = lp(s, c, kAll)) {
        items.push_back(std::move(*y));
        if (Maybe z = consume_length(s, c, kAll))
            items.push_back(std::move(*z));
    }
    return Value::list(ValueKind::List, std::move(items));
}

/* rotate: none | <angle> | [ x | y | z | <number>{3} ] && <angle> (a List: the axis, then the angle) */
Maybe rotate_property(Stream &s, const Context &c)
{
    if (Maybe k = consume_ident_of(s, V::None))
        return k;
    std::vector<Value> axis;
    Maybe angle = consume_angle(s, c, UnitlessQuirk::Allow);
    if (!angle) {
        if (Maybe k = consume_ident_of(s, V::X, V::Y, V::Z)) {
            axis.push_back(std::move(*k));
        } else {
            for (int i = 0; i < 3; i++) {
                Maybe n = consume_number(s, c, kAll);
                if (!n)
                    return std::nullopt;
                axis.push_back(std::move(*n));
            }
        }
        angle = consume_angle(s, c, UnitlessQuirk::Allow);
        if (!angle)
            return std::nullopt;
    } else if (Maybe k = consume_ident_of(s, V::X, V::Y, V::Z)) {
        axis.push_back(std::move(*k));
    } else {
        size_t at = s.save();
        Maybe a = consume_number(s, c, kAll), b = consume_number(s, c, kAll), d = consume_number(s, c, kAll);
        if (a && b && d) { axis.push_back(std::move(*a)); axis.push_back(std::move(*b)); axis.push_back(std::move(*d)); }
        else s.restore(at);
    }
    axis.push_back(std::move(*angle));
    return Value::list(ValueKind::List, std::move(axis));
}

/* scale: none | [ <number> | <percentage> ]{1,3} (a List) */
Maybe scale_property(Stream &s, const Context &c)
{
    if (Maybe k = consume_ident_of(s, V::None))
        return k;
    std::vector<Value> items;
    while (items.size() < 3) {
        Maybe n = consume_number(s, c, kAll);
        if (!n) n = consume_percent(s, c, kAll);
        if (!n)
            break;
        items.push_back(std::move(*n));
    }
    if (items.empty())
        return std::nullopt;
    return Value::list(ValueKind::List, std::move(items));
}


/* [ item ]{1,4}: one value, or a list of two to four */
template <typename F> Maybe one_to_four(Stream &s, F item)
{
    std::vector<Value> v;
    while (v.size() < 4) {
        Maybe x = item(s);
        if (!x) break;
        v.push_back(std::move(*x));
    }
    if (v.empty()) return std::nullopt;
    return v.size() == 1 ? std::move(v[0]) : Value::list(ValueKind::List, std::move(v));
}

/* ---- more grammars: sets of words, counters, content, aspect-ratio, fonts, containment, ... ---- */

std::string lower_ident(const Stream &s)
{
    std::string w;
    const Token &t = s.peek();
    if (t.type != TokenType::Ident)
        return w;
    for (char ch : t.value) w.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    return w;
}

Maybe take_word(Stream &s, std::initializer_list<const char *> words)
{
    std::string w = lower_ident(s);
    if (w.empty())
        return std::nullopt;
    for (const char *x : words)
        if (w == x)
            return consume_ident(s);
    return std::nullopt;
}

/* [ a | b ] || [ c | d ] ...: each group at most once, any order; a lone `solo` word stands alone */
Maybe word_groups(Stream &s, const std::vector<std::vector<const char *>> &groups, std::initializer_list<const char *> solo)
{
    if (Maybe k = take_word(s, solo))
        return k;
    std::vector<char> used(groups.size(), 0);
    std::vector<Value> items;
    for (;;) {
        bool progressed = false;
        for (size_t i = 0; i < groups.size() && !progressed; i++) {
            if (used[i])
                continue;
            std::string w = lower_ident(s);
            if (w.empty())
                break;
            for (const char *x : groups[i])
                if (w == x) {
                    Maybe v = consume_ident(s);
                    items.push_back(std::move(*v));
                    used[i] = 1;
                    progressed = true;
                    break;
                }
        }
        if (!progressed)
            break;
    }
    if (items.empty())
        return std::nullopt;
    return items.size() == 1 ? std::move(items[0]) : Value::list(ValueKind::List, std::move(items));
}

/* the groups of a font-variant longhand, and its solo words */
bool font_variant_groups(PropertyId id, std::vector<std::vector<const char *>> &g, std::vector<const char *> &solo)
{
    switch (id) {
    case P::FontVariantLigatures:
        g = { { "common-ligatures", "no-common-ligatures" }, { "discretionary-ligatures", "no-discretionary-ligatures" },
              { "historical-ligatures", "no-historical-ligatures" }, { "contextual", "no-contextual" } };
        solo = { "normal", "none" };
        return true;
    case P::FontVariantNumeric:
        g = { { "lining-nums", "oldstyle-nums" }, { "proportional-nums", "tabular-nums" },
              { "diagonal-fractions", "stacked-fractions" }, { "ordinal" }, { "slashed-zero" } };
        solo = { "normal" };
        return true;
    case P::FontVariantEastAsian:
        g = { { "jis78", "jis83", "jis90", "jis04", "simplified", "traditional" }, { "full-width", "proportional-width" }, { "ruby" } };
        solo = { "normal" };
        return true;
    case P::FontVariantCaps:
        g = { { "small-caps", "all-small-caps", "petite-caps", "all-petite-caps", "unicase", "titling-caps" } };
        solo = { "normal" };
        return true;
    case P::FontVariantPosition:
        g = { { "sub", "super" } };
        solo = { "normal" };
        return true;
    case P::FontVariantEmoji:
        g = { { "text", "emoji", "unicode" } };
        solo = { "normal" };
        return true;
    case P::FontVariantAlternates:
        g = { { "historical-forms" } };
        solo = { "normal" };
        return true;
    default: return false;
    }
}

Maybe aspect_ratio(Stream &s, const Context &c)
{
    Maybe aut = take_word(s, { "auto" });
    Maybe w = consume_number(s, c, kNonNeg);
    Maybe ratio;
    if (w) {
        Maybe h = Value::numeric(1, Unit::Number);
        size_t at = s.save();
        if (consume_slash(s)) {
            h = consume_number(s, c, kNonNeg);
            if (!h) { s.restore(at); return std::nullopt; }
        }
        ratio = Value::pair(std::move(*w), std::move(*h), true);
    }
    if (!aut && !ratio)
        return std::nullopt;
    if (!ratio)
        return aut;
    if (!aut) {
        aut = take_word(s, { "auto" });
        if (!aut)
            return ratio;
    }
    return Value::list(ValueKind::List, { std::move(*aut), std::move(*ratio) });
}

Maybe counter_list(Stream &s, const Context &c, bool allow_none)
{
    if (allow_none)
        if (Maybe k = take_word(s, { "none" }))
            return k;
    std::vector<Value> items;
    for (;;) {
        if (lower_ident(s).empty() || lower_ident(s) == "none")
            break;
        Maybe name;
        if (s.peek().is_function("reversed")) { /* reversed(<name>) counts down */
            Stream in = s.block();
            in.consume_ws();
            Maybe id = consume_custom_ident(in);
            if (!id || !in.at_end()) return std::nullopt;
            s.consume_ws();
            Value f; f.kind = ValueKind::Function; f.text = "reversed"; f.items.push_back(std::move(*id));
            name = std::move(f);
        } else name = consume_custom_ident(s);
        if (!name)
            return std::nullopt;
        std::vector<Value> pair;
        pair.push_back(std::move(*name));
        if (Maybe n = consume_integer(s, c))
            pair.push_back(std::move(*n));
        items.push_back(Value::list(ValueKind::List, std::move(pair)));
    }
    if (items.empty())
        return std::nullopt;
    return Value::list(ValueKind::List, std::move(items));
}

/* normal | none | [ <string> | <url> | <counter()> | attr() | open-quote... ]+ [ / <string>+ ]? */
/* counter(name[, style]), counters(name, "sep"[, style]) and attr(...) as a Function value; false when malformed */
bool content_function(Stream &s, const Context &c, Value &out)
{
    const Token &t = s.peek();
    if (t.type != TokenType::Function)
        return false;
    std::string name;
    for (char ch : t.value) name.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    if (name != "counter" && name != "counters" && name != "attr")
        return false;
    Stream in = s.block();
    in.consume_ws();
    Value v;
    v.kind = ValueKind::Function;
    v.text = name;
    if (name == "attr") {
        while (!in.at_end()) {
            if (Maybe str = consume_string(in)) v.items.push_back(std::move(*str));
            else if (Maybe id = consume_ident(in)) v.items.push_back(std::move(*id));
            else if (Maybe n = consume_number(in, c, kAll)) v.items.push_back(std::move(*n));
            else if (!consume_comma(in)) return false;
            in.consume_ws();
        }
        if (v.items.empty())
            return false;
    } else {
        Maybe id = consume_custom_ident(in);
        if (!id) return false;
        v.items.push_back(std::move(*id));
        if (name == "counters") {
            if (!consume_comma(in)) return false;
            Maybe sep = consume_string(in);
            if (!sep) return false;
            v.items.push_back(std::move(*sep));
        }
        if (consume_comma(in)) {
            std::string w = lower_ident(in);
            if (w == "none") return false;
            Maybe style = in.peek().is_function("symbols") ? std::optional<Value>() : consume_custom_ident(in);
            if (!style && in.peek().is_function("symbols")) {
                size_t at = in.save();
                in.block();
                Value sv; sv.kind = ValueKind::Shape; sv.text = in.text_since(at);
                in.consume_ws();
                style = std::move(sv);
            }
            if (!style) return false;
            v.items.push_back(std::move(*style));
        }
        in.consume_ws();
        if (!in.at_end()) return false;
    }
    s.consume_ws();
    out = std::move(v);
    return true;
}

/* normal | none | [ <string> | <url> | <counter()> | attr() | open-quote... ]+ [ / [ <string> | <counter()> | attr() ]+ ]? */
Maybe content_value(Stream &s, const Context &c)
{
    if (Maybe k = take_word(s, { "normal", "none" }))
        return k;
    std::vector<Value> items;
    for (;;) {
        if (Maybe str = consume_string(s)) { items.push_back(std::move(*str)); continue; }
        if (Maybe u = consume_image_or_none(s, c)) { if (u->kind == ValueKind::Keyword) break; items.push_back(std::move(*u)); continue; }
        if (Maybe k = take_word(s, { "open-quote", "close-quote", "no-open-quote", "no-close-quote" })) { items.push_back(std::move(*k)); continue; }
        if (s.peek().type == TokenType::Function) {
            Value v;
            size_t at = s.save();
            if (content_function(s, c, v)) { items.push_back(std::move(v)); continue; }
            s.restore(at);
            const Token &t = s.peek();
            if (t.is_function("counter") || t.is_function("counters") || t.is_function("attr"))
                return std::nullopt;
        }
        break;
    }
    if (items.empty())
        return std::nullopt;
    if (consume_slash(s)) { /* alternative text: checked, not kept */
        bool any = false;
        for (;;) {
            if (consume_string(s)) { any = true; continue; }
            Value v;
            if (content_function(s, c, v)) { any = true; continue; }
            break;
        }
        if (!any)
            return std::nullopt;
    }
    return Value::list(ValueKind::List, std::move(items));
}

/* the grammars below return true in `handled` when the property is theirs */
Maybe extra_longhand(PropertyId id, Stream &s, const Context &c, bool &handled)
{
    handled = true;
    switch (id) {
    case P::MaskClip: case P::MaskOrigin:
        return comma_list(s, [&](Stream &t) {
            return id == P::MaskClip ? consume_ident_of(t, V::BorderBox, V::PaddingBox, V::ContentBox, V::MarginBox, V::FillBox, V::StrokeBox, V::ViewBox, V::NoClip)
                                     : consume_ident_of(t, V::BorderBox, V::PaddingBox, V::ContentBox, V::MarginBox, V::FillBox, V::StrokeBox, V::ViewBox);
        });
    case P::BorderImageSource: {
        if (Maybe k = take_word(s, { "none" })) return k;
        return image(s, c);
    }
    case P::BorderImageSlice: {
        /* [ <number> | <percentage> ]{1,4} && fill? */
        Maybe fill = take_word(s, { "fill" });
        Maybe v = one_to_four(s, [&](Stream &t) -> Maybe {
            if (Maybe n = consume_number(t, c, kNonNeg)) return n;
            return consume_percent(t, c, kNonNeg);
        });
        if (!v) return std::nullopt;
        if (!fill) fill = take_word(s, { "fill" });
        if (!fill) return v;
        std::vector<Value> items;
        if (v->kind == ValueKind::List) items = std::move(v->items); else items.push_back(std::move(*v));
        items.push_back(std::move(*fill));
        return Value::list(ValueKind::List, std::move(items));
    }
    case P::BorderImageWidth:
        return one_to_four(s, [&](Stream &t) -> Maybe {
            if (Maybe k = take_word(t, { "auto" })) return k;
            if (Maybe n = consume_number(t, c, kNonNeg)) return n;
            return lp(t, c, kNonNeg);
        });
    case P::BorderImageOutset:
        return one_to_four(s, [&](Stream &t) -> Maybe {
            if (Maybe n = consume_number(t, c, kNonNeg)) return n;
            return consume_length(t, c, kNonNeg);
        });
    case P::BorderImageRepeat: {
        Maybe a = take_word(s, { "stretch", "repeat", "round", "space" });
        if (!a) return std::nullopt;
        Maybe b = take_word(s, { "stretch", "repeat", "round", "space" });
        return b ? Value::pair(std::move(*a), std::move(*b), true) : std::move(a);
    }
    case P::ColumnWidth:
        if (Maybe k = take_word(s, { "auto" })) return k;
        return consume_length(s, c, kNonNeg);
    case P::ColumnCount:
        if (Maybe k = take_word(s, { "auto" })) return k;
        return consume_integer(s, c, 1);
    case P::ContainerName: {
        if (Maybe k = take_word(s, { "none" })) return k;
        std::vector<Value> names;
        while (!lower_ident(s).empty()) names.push_back(std::move(*consume_ident(s)));
        if (names.empty()) return std::nullopt;
        return names.size() == 1 ? std::move(names[0]) : Value::list(ValueKind::List, std::move(names));
    }
    case P::FontVariantLigatures: case P::FontVariantNumeric: case P::FontVariantEastAsian: case P::FontVariantCaps:
    case P::FontVariantPosition: case P::FontVariantEmoji: case P::FontVariantAlternates: {
        std::vector<std::vector<const char *>> g;
        std::vector<const char *> solo;
        font_variant_groups(id, g, solo);
        std::initializer_list<const char *> il = { solo[0], solo.size() > 1 ? solo[1] : solo[0] };
        return word_groups(s, g, il);
    }
    case P::FontFeatureSettings: case P::FontVariationSettings: {
        if (Maybe k = take_word(s, { "normal" })) return k;
        bool feature = id == P::FontFeatureSettings;
        return comma_list(s, [&](Stream &t) -> Maybe {
            if (t.peek().type == TokenType::String && t.peek().value.size() != 4) return std::nullopt;
            Maybe tag = consume_string(t);
            if (!tag) return std::nullopt;
            Maybe val;
            if (feature) {
                val = consume_integer(t, c, 0);
                if (!val) val = take_word(t, { "on", "off" });
            } else {
                val = consume_number(t, c, kAll);
                if (!val) return std::nullopt;
            }
            std::vector<Value> parts;
            parts.push_back(std::move(*tag));
            if (val) parts.push_back(std::move(*val));
            return Value::list(ValueKind::List, std::move(parts));
        });
    }
    case P::FontSizeAdjust: {
        if (Maybe k = take_word(s, { "none" })) return k;
        Maybe metric = take_word(s, { "ex-height", "cap-height", "ch-width", "ic-width", "ic-height" });
        Maybe v = take_word(s, { "from-font" });
        if (!v) v = consume_number(s, c, kNonNeg);
        if (!v) return std::nullopt;
        if (!metric) return v;
        return Value::list(ValueKind::List, { std::move(*metric), std::move(*v) });
    }
    case P::FontStretch: {
        if (Maybe p = consume_percent(s, c, kNonNeg)) return p;
        handled = false;
        return std::nullopt;
    }
    case P::FontStyle: {
        if (lower_ident(s) == "oblique") {
            Maybe k = consume_ident(s);
            if (Maybe a = consume_angle(s, c, UnitlessQuirk::Allow))
                return Value::list(ValueKind::List, { std::move(*k), std::move(*a) });
            return k;
        }
        handled = false;
        return std::nullopt;
    }
    case P::TextIndent: {
        Maybe len = lp(s, c, kAll);
        Maybe hang, each;
        for (int i = 0; i < 2; i++) {
            if (!hang && (hang = take_word(s, { "hanging" }))) continue;
            if (!each && (each = take_word(s, { "each-line" }))) continue;
            if (!len && (len = lp(s, c, kAll))) continue;
            break;
        }
        if (!len) return std::nullopt;
        if (!hang && !each) return len;
        std::vector<Value> items;
        items.push_back(std::move(*len));
        if (hang) items.push_back(std::move(*hang));
        if (each) items.push_back(std::move(*each));
        return Value::list(ValueKind::List, std::move(items));
    }
    case P::TextDecorationThickness: {
        if (Maybe k = take_word(s, { "auto", "from-font" })) return k;
        return lp(s, c, kNonNeg);
    }
    case P::TextUnderlineOffset: {
        if (Maybe k = take_word(s, { "auto" })) return k;
        return lp(s, c, kAll);
    }
    case P::VerticalAlign: {
        if (Maybe v = lp(s, c, kAll)) return v;
        handled = false;
        return std::nullopt;
    }
    case P::AspectRatio: return aspect_ratio(s, c);
    case P::Width: case P::Height: case P::MinWidth: case P::MinHeight: case P::MaxWidth: case P::MaxHeight: case P::FlexBasis: case P::InlineSize: case P::BlockSize:
    case P::MinInlineSize: case P::MinBlockSize: case P::MaxInlineSize: case P::MaxBlockSize: {
        if (!s.peek().is_function("fit-content")) { handled = false; return std::nullopt; }
        Stream in = s.block();
        in.consume_ws();
        Maybe l = lp(in, c, kNonNeg);
        in.consume_ws();
        if (!l || !in.at_end()) return std::nullopt;
        s.consume_ws();
        Value v;
        v.kind = ValueKind::Function;
        v.id = V::FitContent;
        v.text = "fit-content";
        v.items.push_back(std::move(*l));
        return v;
    }
    case P::ListStyleImage: {
        if (Maybe k = take_word(s, { "none" })) return k;
        return image(s, c);
    }
    case P::CounterReset: case P::CounterSet: return counter_list(s, c, true);
    case P::CounterIncrement: return counter_list(s, c, true);
    case P::Quotes: {
        if (Maybe k = take_word(s, { "auto", "none" })) return k;
        std::vector<Value> items;
        while (Maybe str = consume_string(s)) items.push_back(std::move(*str));
        if (items.empty() || items.size() % 2) return std::nullopt;
        return Value::list(ValueKind::List, std::move(items));
    }
    case P::Content: return content_value(s, c);
    case P::BackgroundBlendMode:
        return comma_list(s, [&](Stream &t) { return consume_ident_of_list(t, keywords_of(P::MixBlendMode)); });
    case P::WebkitTextStrokeWidth: {
        if (Maybe k = take_word(s, { "thin", "medium", "thick" })) return k;
        return consume_length(s, c, kNonNeg);
    }
    case P::WebkitLineClamp: {
        if (Maybe k = take_word(s, { "none" })) return k;
        return consume_integer(s, c, 1);
    }
    case P::OverflowBlock: case P::OverflowInline:
        return consume_ident_of_list(s, keywords_of(P::OverflowX));
    case P::OverscrollBehaviorBlock: case P::OverscrollBehaviorInline:
        return consume_ident_of_list(s, keywords_of(P::OverscrollBehaviorX));
    case P::OverflowClipMargin: {
        Maybe box = take_word(s, { "content-box", "padding-box", "border-box" });
        Maybe l = consume_length(s, c, kNonNeg);
        if (!box && !l) return std::nullopt;
        if (!l) return box;
        if (!box) box = take_word(s, { "content-box", "padding-box", "border-box" });
        if (!box) return l;
        return Value::list(ValueKind::List, { std::move(*box), std::move(*l) });
    }
    case P::Contain: {
        if (Maybe k = take_word(s, { "none", "strict", "content" })) return k;
        return word_groups(s, { { "size", "inline-size" }, { "layout" }, { "style" }, { "paint" } }, { "none", "none" });
    }
    case P::ContainIntrinsicWidth: case P::ContainIntrinsicHeight: {
        if (Maybe k = take_word(s, { "none" })) return k;
        Maybe aut = take_word(s, { "auto" });
        Maybe l = consume_length(s, c, kNonNeg);
        if (!l) {
            if (aut) { if (Maybe n = take_word(s, { "none" })) return Value::list(ValueKind::List, { std::move(*aut), std::move(*n) }); }
            return std::nullopt;
        }
        if (!aut) return l;
        return Value::list(ValueKind::List, { std::move(*aut), std::move(*l) });
    }
    case P::WillChange: {
        if (Maybe k = take_word(s, { "auto" })) return k;
        return comma_list(s, [&](Stream &t) -> Maybe {
            std::string w = lower_ident(t);
            if (w == "will-change" || w == "none" || w == "all" || w == "auto") return std::nullopt;
            return consume_custom_ident(t);
        });
    }
    case P::ColorScheme: {
        /* normal | [ light | dark | <custom-ident> ]+ && only? */
        if (Maybe k = take_word(s, { "normal" })) return k;
        std::vector<Value> items;
        bool only = false, scheme = false;
        for (;;) {
            std::string w = lower_ident(s);
            if (w.empty()) break;
            if (w == "only") {
                if (only || (scheme && items.size() > 0 && false)) return std::nullopt;
                if (scheme) { /* only after the schemes: it must end the list */
                    Maybe o = consume_ident(s);
                    if (!lower_ident(s).empty()) return std::nullopt;
                    items.push_back(std::move(*o));
                    only = true;
                    break;
                }
                only = true;
            } else {
                if (w == "normal") return std::nullopt;
                scheme = true;
            }
            Maybe v = w == "only" ? consume_ident(s) : (w == "light" || w == "dark" ? consume_ident(s) : consume_custom_ident(s));
            if (!v) return std::nullopt;
            items.push_back(std::move(*v));
        }
        if (!scheme) return std::nullopt;
        return items.size() == 1 ? std::move(items[0]) : Value::list(ValueKind::List, std::move(items));
    }
    case P::ScrollSnapType: {
        if (Maybe k = take_word(s, { "none" })) return k;
        Maybe axis = take_word(s, { "x", "y", "block", "inline", "both" });
        if (!axis) return std::nullopt;
        Maybe strict = take_word(s, { "mandatory", "proximity" });
        if (!strict) return axis;
        return Value::list(ValueKind::List, { std::move(*axis), std::move(*strict) });
    }
    case P::Zoom: {
        if (Maybe k = take_word(s, { "normal", "reset" })) return k;
        if (Maybe n = consume_number(s, c, kNonNeg)) return n;
        return consume_percent(s, c, kNonNeg);
    }
    case P::ShapeMargin: return lp(s, c, kNonNeg);
    case P::ShapeImageThreshold: {
        if (Maybe n = consume_number(s, c, kAll)) return n;
        return consume_percent(s, c, kAll);
    }
    case P::StrokeWidth: {
        if (Maybe n = consume_number(s, c, kNonNeg)) return n;
        return lp(s, c, kNonNeg);
    }
    case P::InitialLetter: {
        if (Maybe k = take_word(s, { "normal" })) return k;
        Maybe n = consume_number(s, c, kNonNeg);
        if (!n) return std::nullopt;
        if (Maybe i = consume_integer(s, c, 1)) return Value::list(ValueKind::List, { std::move(*n), std::move(*i) });
        return n;
    }
    case P::ScrollbarColor: {
        if (Maybe k = take_word(s, { "auto" })) return k;
        Maybe a = consume_color(s, c), b = a ? consume_color(s, c) : std::nullopt;
        if (!a || !b) return std::nullopt;
        return Value::list(ValueKind::List, { std::move(*a), std::move(*b) });
    }
    case P::ScrollbarGutter: {
        if (Maybe k = take_word(s, { "auto" })) return k;
        Maybe st = take_word(s, { "stable" });
        if (!st) return std::nullopt;
        if (Maybe both = take_word(s, { "both-edges" })) return Value::list(ValueKind::List, { std::move(*st), std::move(*both) });
        return st;
    }
    case P::ViewTransitionName: case P::Page: {
        if (Maybe k = take_word(s, { id == P::Page ? "auto" : "none" })) return k;
        return consume_ident(s);
    }
    case P::PageBreakInside: return take_word(s, { "auto", "avoid" });
    case P::PageBreakBefore: case P::PageBreakAfter: return take_word(s, { "auto", "always", "avoid", "left", "right" });
    case P::MarginTrim: return word_groups(s, { { "block", "inline", "block-start", "inline-start" }, { "block-end", "inline-end" } }, { "none", "none" });
    case P::PaintOrder: return word_groups(s, { { "fill" }, { "stroke" }, { "markers" } }, { "normal", "normal" });
    case P::Clip: {
        if (Maybe k = take_word(s, { "auto" })) return k;
        if (!s.peek().is_function("rect")) return std::nullopt;
        Stream in = s.block();
        in.consume_ws();
        Value v;
        v.kind = ValueKind::Function;
        v.text = "rect";
        for (int i = 0; i < 4; i++) {
            if (i) consume_comma(in);
            Maybe e = take_word(in, { "auto" });
            if (!e) e = consume_length(in, c, kAll);
            if (!e) return std::nullopt;
            v.items.push_back(std::move(*e));
        }
        in.consume_ws();
        if (!in.at_end()) return std::nullopt;
        s.consume_ws();
        return v;
    }
    default: handled = false; return std::nullopt;
    }
}

bool extra_supported(PropertyId id)
{
    switch (id) {
    case P::BorderImageSource: case P::BorderImageSlice: case P::BorderImageWidth: case P::BorderImageOutset:
    case P::BorderImageRepeat: case P::MaskClip: case P::MaskOrigin: case P::TextDecorationThickness: case P::ColumnWidth: case P::ColumnCount: case P::ContainerName: case P::FontVariantLigatures:
    case P::FontVariantNumeric: case P::FontVariantEastAsian: case P::FontVariantCaps: case P::FontVariantPosition:
    case P::FontVariantEmoji: case P::FontVariantAlternates: case P::FontFeatureSettings: case P::FontVariationSettings:
    case P::FontSizeAdjust: case P::FontStretch: case P::FontStyle: case P::TextIndent: case P::TextUnderlineOffset:
    case P::VerticalAlign: case P::AspectRatio: case P::ListStyleImage: case P::CounterReset: case P::CounterSet:
    case P::CounterIncrement: case P::Quotes: case P::Content: case P::BackgroundBlendMode: case P::WebkitTextStrokeWidth:
    case P::WebkitLineClamp: case P::OverflowBlock: case P::OverflowInline: case P::OverscrollBehaviorBlock:
    case P::OverscrollBehaviorInline: case P::OverflowClipMargin: case P::Contain: case P::ContainIntrinsicWidth:
    case P::ContainIntrinsicHeight: case P::WillChange: case P::ColorScheme: case P::ScrollSnapType: case P::Zoom:
    case P::ShapeMargin: case P::ShapeImageThreshold: case P::StrokeWidth: case P::InitialLetter: case P::ScrollbarColor:
    case P::ScrollbarGutter: case P::ViewTransitionName: case P::Page: case P::PageBreakInside: case P::PageBreakBefore:
    case P::PageBreakAfter: case P::MarginTrim: case P::PaintOrder: case P::Clip:
        return true;
    default: return false;
    }
}

/* grid-template-areas: none | <string>+ */
Maybe grid_template_areas(Stream &s)
{
    if (Maybe k = consume_ident_of(s, V::None))
        return k;
    std::vector<Value> rows;
    while (Maybe str = consume_string(s)) {
        if (str->text.find_first_not_of(" \t\n\r\f") == std::string::npos)
            return std::nullopt; /* a row needs at least one cell */
        rows.push_back(std::move(*str));
    }
    if (rows.empty())
        return std::nullopt;
    return Value::list(ValueKind::List, std::move(rows));
}

/* grid-auto-flow: [ row | column ] || dense */
Maybe grid_auto_flow(Stream &s)
{
    Maybe axis, dense;
    for (int i = 0; i < 2; i++) {
        if (!axis && (axis = consume_ident_of(s, V::Row, V::Column)))
            continue;
        if (!dense && (dense = consume_ident_of(s, V::Dense)))
            continue;
        break;
    }
    if (!axis && !dense)
        return std::nullopt;
    if (!dense)
        return axis;
    if (!axis)
        axis = Value::keyword(V::Row);
    return Value::list(ValueKind::List, { std::move(*axis), std::move(*dense) });
}

/* list-style-type: the keywords of the table, a string, or one of the common counter styles (as a CustomIdent) */
Maybe list_style_type(Stream &s)
{
    size_t at = s.save();
    if (Maybe k = keyword_of(P::ListStyleType, s))
        return k;
    s.restore(at);
    if (Maybe str = consume_string(s))
        return str;
    static const char *const styles[] = { "lower-alpha", "lower-latin", "upper-alpha", "upper-latin", "lower-roman",
                                          "upper-roman", "lower-greek", "decimal-leading-zero", "disc", "armenian",
                                          "georgian", "hiragana", "katakana", "cjk-decimal" };
    if (s.peek().type == TokenType::Ident) {
        std::string_view w = s.peek().value;
        for (const char *n : styles)
            if (equal_ignoring_ascii_case(w, n)) {
                std::string lower(w);
                for (char &c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                s.consume_including_ws();
                return Value::custom_ident(lower);
            }
    }
    if (s.peek().is_function("symbols")) { /* symbols( <type>? [ <string> | <image> ]+ ) */
        size_t at2 = s.save();
        Stream probe = s;
        Stream in = probe.block();
        in.consume_ws();
        std::string type = lower_ident(in);
        bool typed_sym = type == "cyclic" || type == "numeric" || type == "alphabetic" || type == "symbolic" || type == "fixed";
        if (typed_sym) in.consume_including_ws();
        int n = 0;
        for (;;) {
            if (consume_string(in)) { n++; continue; }
            Context cc;
            if (consume_url(in)) { n++; continue; }
            break;
        }
        if (!in.at_end() || n == 0 || ((type == "numeric" || type == "alphabetic") && n < 2))
            return std::nullopt;
        s.block();
        Value v; v.kind = ValueKind::Shape; v.text = s.text_since(at2);
        s.consume_ws();
        return v;
    }
    if (s.peek().type == TokenType::Ident && !reserved_ident(s.peek().value) && lower_ident(s) != "none")
        return consume_ident(s); /* a counter style by name: case-sensitive */
    return std::nullopt;
}

Maybe parse_longhand(PropertyId id, Stream &s, const Context &ctx, LocalContext &)
{
    if (id == P::ListStyleType)
        return list_style_type(s);
    if (id == P::GridTemplateAreas)
        return grid_template_areas(s);
    if (id == P::Filter || id == P::BackdropFilter)
        return filter_list(s, ctx);
    if (id == P::ClipPath)
        return clip_path(s, ctx);
    if (id == P::Translate)
        return translate_property(s, ctx);
    if (id == P::Rotate)
        return rotate_property(s, ctx);
    if (id == P::Scale)
        return scale_property(s, ctx);
    if (id == P::Perspective) {
        if (Maybe k = consume_ident_of(s, V::None))
            return k;
        return consume_length(s, ctx, kNonNeg);
    }
    if (id == P::PerspectiveOrigin)
        return transform_origin(s, ctx, false);
    /* before the keyword path: `auto auto` and `min-content 1fr` start with a keyword */
    if (id == P::GridTemplateColumns || id == P::GridTemplateRows) {
        if (Maybe k = consume_ident_of(s, V::None))
            return k;
        if (Maybe sg = subgrid_list(s, ctx))
            return sg;
        return track_list(s, ctx);
    }
    if (id == P::GridAutoColumns || id == P::GridAutoRows)
        return space_list(s, 64, [&](Stream &t) { return track_size(t, ctx); });
    if (id == P::GridAutoFlow)
        return grid_auto_flow(s);
    if (id == P::WebkitBorderHorizontalSpacing || id == P::WebkitBorderVerticalSpacing)
        return lp(s, ctx, kNonNeg);
    if (id == P::TextDecorationLine)
        return text_decoration_line(s);
    {
        bool handled = false;
        size_t at0 = s.save();
        Maybe v = more_longhand(id, s, ctx, handled);
        if (handled)
            return v;
        s.restore(at0);
    }
    {
        bool handled = false;
        size_t at0 = s.save();
        Maybe v = extra_longhand(id, s, ctx, handled);
        if (handled)
            return v;
        s.restore(at0);
    }
    bool ported = true;
    if (Maybe v = spec_only_longhand(id, s, ctx, ported))
        return v;
    if (ported && property_by_name(property_name(id)) == id) {
        /* spec-only properties answered above (ported stays true); fall through for the rest */
    }
    if (keyword_list_property(id))
        return comma_list(s, [&](Stream &t) { return keyword_of(id, t); });
    size_t at = s.save();
    if (Maybe v = keyword_of(id, s)) {
        /* `auto 100px`, `normal 2px`: a typed grammar that goes on past the keyword wins */
        size_t after = s.save();
        s.restore(at);
        if (Maybe t = typed(id, s, ctx))
            if (s.save() > after)
                return t;
        s.restore(after);
        return v;
    }
    return typed(id, s, ctx);
}

Maybe consume_easing(Stream &s, const Context &ctx) { return easing(s, ctx); }
Maybe consume_grid_line(Stream &s, const Context &ctx) { return grid_line(s, ctx); }
Maybe consume_line_names(Stream &s) { return line_names(s); }
Maybe consume_track_size(Stream &s, const Context &ctx) { return track_size(s, ctx); }

Maybe consume_image_or_none(Stream &s, const Context &ctx)
{
    if (Maybe k = consume_ident_of(s, V::None))
        return k;
    return image(s, ctx);
}


Maybe basic_shape_value(Stream &s, const Context &c) { return basic_shape(s, c); }
Maybe position_value(Stream &s, const Context &c, bool allow_z) { return transform_origin(s, c, allow_z); }

} // namespace veyra::css
