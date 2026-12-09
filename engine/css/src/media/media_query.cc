/* See media_query.h */
#include "media_query.h"

#include "../selectors/parse.h"
#include "../values/longhands.h"
#include "../values/strings.h"

#include <cmath>

namespace veyra::css {

namespace {

enum class Tri : uint8_t { False, True, Unknown };

Tri tri_not(Tri t) { return t == Tri::Unknown ? Tri::Unknown : t == Tri::True ? Tri::False : Tri::True; }
Tri tri_and(Tri a, Tri b) { return a == Tri::False || b == Tri::False ? Tri::False : a == Tri::True && b == Tri::True ? Tri::True : Tri::Unknown; }
Tri tri_or(Tri a, Tri b) { return a == Tri::True || b == Tri::True ? Tri::True : a == Tri::False && b == Tri::False ? Tri::False : Tri::Unknown; }
Tri tri(bool b) { return b ? Tri::True : Tri::False; }

std::string lower(std::string_view s)
{
    std::string o(s);
    for (char &c : o) c = ascii_lower(c);
    return o;
}

/* a value in a feature: a number, a length (px), a resolution (dppx), a ratio, or an ident */
struct MV {
    enum Kind { None, Num, Len, Res, Ratio, Ident } kind = None;
    double n = 0;
    std::string ident;
};

bool read_value(Stream &s, const MediaValues &v, MV &out)
{
    s.consume_ws();
    const Token t = s.peek();
    if (t.type == TokenType::Ident) {
        out.kind = MV::Ident;
        out.ident = lower(t.value);
        s.consume();
        return true;
    }
    if (t.type == TokenType::Number) {
        s.consume();
        s.consume_ws();
        if (s.peek().is_delim('/')) {
            s.consume_including_ws();
            const Token d = s.peek();
            if (d.type != TokenType::Number || d.number < 0 || t.number < 0) return false;
            s.consume();
            out.kind = MV::Ratio;
            out.n = d.number == 0 ? INFINITY : t.number / d.number;
            return true;
        }
        out.kind = MV::Num;
        out.n = t.number;
        return true;
    }
    if (t.type == TokenType::Dimension) {
        Unit u = unit_by_name(t.value);
        s.consume();
        switch (unit_category(u)) {
        case Category::Length: {
            double n = t.number;
            switch (u) {
            case Unit::Px: break;
            case Unit::Cm: n *= 96 / 2.54; break;
            case Unit::Mm: n *= 96 / 25.4; break;
            case Unit::Q: n *= 96 / 101.6; break;
            case Unit::In: n *= 96; break;
            case Unit::Pt: n *= 96 / 72; break;
            case Unit::Pc: n *= 16; break;
            case Unit::Em: case Unit::Rem: case Unit::Ch: case Unit::Ex: n *= (u == Unit::Ch || u == Unit::Ex ? 0.5 : 1) * v.font_px; break;
            default: return false;
            }
            out.kind = MV::Len;
            out.n = n;
            return true;
        }
        case Category::Resolution:
            out.kind = MV::Res;
            out.n = u == Unit::Dpi ? t.number / 96 : u == Unit::Dpcm ? t.number * 2.54 / 96 : t.number;
            return true;
        default: return false;
        }
    }
    return false;
}

enum class Op { Eq, Lt, Le, Gt, Ge };

bool read_op(Stream &s, Op &op)
{
    s.consume_ws();
    const Token &t = s.peek();
    if (t.type != TokenType::Delimiter) return false;
    char c = static_cast<char>(t.delim);
    if (c != '<' && c != '>' && c != '=') return false;
    s.consume();
    if (c == '=') { op = Op::Eq; return true; }
    if (s.peek().is_delim('=')) { s.consume(); op = c == '<' ? Op::Le : Op::Ge; return true; }
    op = c == '<' ? Op::Lt : Op::Gt;
    return true;
}

bool compare(double a, Op op, double b)
{
    switch (op) {
    case Op::Eq: return std::fabs(a - b) < 1e-9;
    case Op::Lt: return a < b;
    case Op::Le: return a <= b;
    case Op::Gt: return a > b;
    case Op::Ge: return a >= b;
    }
    return false;
}

/* a feature's current value, or kind None when there is no such feature */
struct Feature {
    MV::Kind kind = MV::None; /* the type the feature takes */
    double n = 0;
    std::string ident;
    bool ranged = false;
    bool known = false;
};

Feature feature_value(const std::string &name, const MediaValues &v)
{
    Feature f;
    f.known = true;
    auto len = [&](double n) { f.kind = MV::Len; f.n = n; f.ranged = true; };
    auto num = [&](double n) { f.kind = MV::Num; f.n = n; f.ranged = true; };
    auto id = [&](const char *s) { f.kind = MV::Ident; f.ident = s; };
    if (name == "width") len(v.width);
    else if (name == "height") len(v.height);
    else if (name == "device-width") len(v.device_width);
    else if (name == "device-height") len(v.device_height);
    else if (name == "aspect-ratio") { f.kind = MV::Ratio; f.n = v.width / v.height; f.ranged = true; }
    else if (name == "device-aspect-ratio") { f.kind = MV::Ratio; f.n = v.device_width / v.device_height; f.ranged = true; }
    else if (name == "resolution") { f.kind = MV::Res; f.n = v.resolution; f.ranged = true; }
    else if (name == "color") num(v.color_bits);
    else if (name == "color-index" || name == "monochrome") num(0);
    else if (name == "orientation") id(v.height >= v.width ? "portrait" : "landscape");
    else if (name == "hover" || name == "any-hover") id(v.can_hover ? "hover" : "none");
    else if (name == "pointer" || name == "any-pointer")
        id(v.pointer == MediaValues::Pointer::Fine ? "fine" : v.pointer == MediaValues::Pointer::Coarse ? "coarse" : "none");
    else if (name == "prefers-color-scheme") id(v.dark ? "dark" : "light");
    else if (name == "prefers-reduced-motion") id(v.reduced_motion ? "reduce" : "no-preference");
    else if (name == "prefers-contrast") id(v.high_contrast ? "more" : "no-preference");
    else if (name == "prefers-reduced-transparency") id("no-preference");
    else if (name == "prefers-reduced-data") id("no-preference");
    else if (name == "forced-colors") id(v.forced_colors ? "active" : "none");
    else if (name == "inverted-colors") id("none");
    else if (name == "scripting") id(v.scripting ? "enabled" : "none");
    else if (name == "update") id(v.print ? "none" : "fast");
    else if (name == "display-mode") id("browser");
    else if (name == "overflow-block") id(v.print ? "paged" : "scroll");
    else if (name == "overflow-inline") id(v.print ? "none" : "scroll");
    else if (name == "grid") num(0);
    else f.known = false;
    return f;
}

Tri evaluate_feature(Stream in, const MediaValues &v)
{
    in.consume_ws();
    /* (name), (name: value), or a range */
    const Token first = in.peek();
    if (first.type == TokenType::Ident) {
        std::string name = lower(first.value);
        size_t at = in.save();
        in.consume_including_ws();
        if (in.at_end()) { /* boolean context */
            Feature f = feature_value(name, v);
            if (!f.known) return Tri::Unknown;
            if (f.kind == MV::Ident) return tri(f.ident != "none" && f.ident != "no-preference");
            return tri(f.n != 0);
        }
        if (in.peek().type == TokenType::Colon) {
            in.consume_including_ws();
            int cmp = 0; /* 0 equal, -1 min-, +1 max- */
            if (name.rfind("min-", 0) == 0) { cmp = -1; name = name.substr(4); }
            else if (name.rfind("max-", 0) == 0) { cmp = 1; name = name.substr(4); }
            Feature f = feature_value(name, v);
            if (!f.known || (cmp != 0 && !f.ranged)) return Tri::Unknown;
            MV val;
            if (!read_value(in, v, val)) return Tri::Unknown;
            in.consume_ws();
            if (!in.at_end()) return Tri::Unknown;
            if (f.kind == MV::Ident)
                return val.kind == MV::Ident ? tri(val.ident == f.ident) : Tri::Unknown;
            bool compatible = val.kind == f.kind || (f.kind == MV::Len && val.kind == MV::Num && val.n == 0) ||
                              (f.kind == MV::Num && val.kind == MV::Num);
            if (!compatible) return Tri::Unknown;
            return tri(compare(f.n, cmp < 0 ? Op::Ge : cmp > 0 ? Op::Le : Op::Eq, val.n));
        }
        in.restore(at);
    }
    /* range syntax: value op name, name op value, value op name op value */
    MV a;
    std::string name;
    Op op1 = Op::Eq, op2 = Op::Eq;
    auto read_name = [&](std::string &out) {
        in.consume_ws();
        const Token &t = in.peek();
        if (t.type != TokenType::Ident) return false;
        out = lower(t.value);
        in.consume();
        return true;
    };
    Feature f;
    if (in.peek().type == TokenType::Ident) {
        if (!read_name(name) || !read_op(in, op1)) return Tri::Unknown;
        f = feature_value(name, v);
        MV b;
        if (!read_value(in, v, b)) return Tri::Unknown;
        in.consume_ws();
        if (!in.at_end() || !f.known || !f.ranged) return Tri::Unknown;
        bool ok = b.kind == f.kind || (f.kind == MV::Len && b.kind == MV::Num && b.n == 0);
        return ok ? tri(compare(f.n, op1, b.n)) : Tri::Unknown;
    }
    if (!read_value(in, v, a) || !read_op(in, op1) || !read_name(name))
        return Tri::Unknown;
    f = feature_value(name, v);
    if (!f.known || !f.ranged) return Tri::Unknown;
    auto fits = [&](const MV &m) { return m.kind == f.kind || (f.kind == MV::Len && m.kind == MV::Num && m.n == 0); };
    if (!fits(a)) return Tri::Unknown;
    Tri r = tri(compare(a.n, op1, f.n));
    in.consume_ws();
    if (in.at_end())
        return r;
    MV b;
    if (!read_op(in, op2) || !read_value(in, v, b) || !fits(b))
        return Tri::Unknown;
    in.consume_ws();
    if (!in.at_end()) return Tri::Unknown;
    /* the operators must point the same way */
    bool lt1 = op1 == Op::Lt || op1 == Op::Le, lt2 = op2 == Op::Lt || op2 == Op::Le;
    if (op1 == Op::Eq || op2 == Op::Eq || lt1 != lt2) return Tri::Unknown;
    return tri_and(r, tri(compare(f.n, op2, b.n)));
}

Tri evaluate_condition(Stream &s, const MediaValues &v, bool allow_or, int depth);

Tri evaluate_in_parens(Stream &s, const MediaValues &v, int depth)
{
    s.consume_ws();
    if (depth > 32) return Tri::Unknown;
    const Token t = s.peek();
    if (t.type == TokenType::LeftParen) {
        Stream in = s.block();
        in.consume_ws();
        /* ( condition ) or ( feature ) */
        const Token &f = in.peek();
        bool nested = (f.type == TokenType::Ident && equal_ignoring_ascii_case(f.value, "not")) || f.type == TokenType::LeftParen;
        if (nested) {
            Tri r = evaluate_condition(in, v, true, depth + 1);
            in.consume_ws();
            if (in.at_end())
                return r;
        }
        return evaluate_feature(in, v);
    }
    /* general-enclosed: a function or anything else in a block is unknown */
    if (t.type == TokenType::Function) { s.block(); return Tri::Unknown; }
    return Tri::Unknown;
}

Tri evaluate_condition(Stream &s, const MediaValues &v, bool allow_or, int depth)
{
    s.consume_ws();
    const Token t = s.peek();
    if (t.type == TokenType::Ident && equal_ignoring_ascii_case(t.value, "not")) {
        s.consume_including_ws();
        return tri_not(evaluate_in_parens(s, v, depth + 1));
    }
    Tri r = evaluate_in_parens(s, v, depth + 1);
    s.consume_ws();
    int mode = 0; /* 1 and, 2 or */
    while (!s.at_end() && s.peek().type == TokenType::Ident) {
        const Token &op = s.peek();
        int m = equal_ignoring_ascii_case(op.value, "and") ? 1 : equal_ignoring_ascii_case(op.value, "or") ? 2 : 0;
        if (!m || (m == 2 && !allow_or) || (mode && m != mode)) return Tri::Unknown;
        mode = m;
        s.consume_including_ws();
        Tri n = evaluate_in_parens(s, v, depth + 1);
        r = m == 1 ? tri_and(r, n) : tri_or(r, n);
        s.consume_ws();
    }
    return r;
}

bool query_matches(Stream s, const MediaValues &v)
{
    s.consume_ws();
    if (s.at_end())
        return false;
    const Token first = s.peek();
    bool negate = false;
    bool typed = false;
    Tri type_ok = Tri::True;
    if (first.type == TokenType::Ident) {
        std::string w = lower(first.value);
        if (w == "not" || w == "only") {
            /* `not (cond)` is a condition; `not screen` a negated type */
            size_t at = s.save();
            s.consume_including_ws();
            if (s.peek().type == TokenType::Ident) {
                negate = w == "not";
                typed = true;
            } else {
                s.restore(at);
                if (w == "only") return false;
            }
        }
        if (typed || (w != "not" && w != "only")) {
            const Token ty = s.peek();
            if (ty.type != TokenType::Ident) return false;
            std::string name = lower(ty.value);
            s.consume_including_ws();
            if (name == "all") type_ok = Tri::True;
            else if (name == "screen") type_ok = tri(!v.print);
            else if (name == "print") type_ok = tri(v.print);
            else if (name == "and" || name == "or" || name == "not" || name == "only" || name == "layer") return false;
            else type_ok = Tri::False; /* tv, tty, projection...: never match (and so is the legacy set) */
            typed = true;
            if (negate && type_ok != Tri::Unknown) { /* applied after the condition */ }
            Tri cond = Tri::True;
            if (!s.at_end()) {
                const Token &a = s.peek();
                if (a.type != TokenType::Ident || !equal_ignoring_ascii_case(a.value, "and")) return false;
                s.consume_including_ws();
                cond = evaluate_condition(s, v, false, 0);
                s.consume_ws();
                if (!s.at_end()) return false;
            }
            Tri r = tri_and(type_ok, cond);
            if (negate) r = tri_not(r);
            return r == Tri::True;
        }
    }
    Tri r = evaluate_condition(s, v, true, 0);
    s.consume_ws();
    if (!s.at_end())
        return false;
    return r == Tri::True;
}

} // namespace

bool media_matches(const Token *tokens, size_t count, const MediaValues &values)
{
    Stream all(tokens, count);
    all.consume_ws();
    if (all.at_end())
        return true;
    /* split at top-level commas; any query matching is enough, a malformed one is `not all` */
    bool any = false;
    std::vector<Token> cur;
    Stream s(tokens, count);
    size_t start = 0, idx = 0;
    (void)start;
    (void)idx;
    while (true) {
        size_t from = s.save();
        while (!s.at_end() && s.peek().type != TokenType::Comma) {
            if (s.peek().block == BlockType::Start) s.block();
            else s.consume();
        }
        size_t to = s.save();
        if (query_matches(Stream(tokens + from, to - from), values))
            any = true;
        if (s.at_end())
            break;
        s.consume();
    }
    return any;
}

namespace {

Tri supports_condition(Stream &s, int depth);

Tri supports_in_parens(Stream &s, int depth)
{
    s.consume_ws();
    if (depth > 32) return Tri::False;
    const Token t = s.peek();
    if (t.type == TokenType::LeftParen) {
        Stream in = s.block();
        in.consume_ws();
        const Token &f = in.peek();
        if (f.type == TokenType::LeftParen || (f.type == TokenType::Ident && equal_ignoring_ascii_case(f.value, "not"))) {
            Tri r = supports_condition(in, depth + 1);
            in.consume_ws();
            if (in.at_end()) return r;
            return Tri::False;
        }
        /* (property: value) */
        if (f.type != TokenType::Ident && f.type != TokenType::Function) return Tri::False;
        std::string name(f.value);
        in.consume_including_ws();
        if (in.peek().type != TokenType::Colon) return Tri::False;
        in.consume_including_ws();
        std::vector<Token> toks;
        while (!in.at_end()) toks.push_back(in.consume());
        while (!toks.empty() && toks.back().type == TokenType::Whitespace) toks.pop_back();
        if (name.size() > 2 && name[0] == '-' && name[1] == '-')
            return tri(!toks.empty());
        PropertyId id = property_by_name(name);
        if (id == PropertyId::Invalid || toks.empty())
            return Tri::False;
        return tri(check_declaration(nullptr, id, toks.data(), toks.size()));
    }
    if (t.type == TokenType::Function) {
        std::string fn = lower(t.value);
        Stream in = s.block();
        if (fn == "selector") {
            SelectorParseOptions o;
            return tri(parse_selector_list(in, o).has_value());
        }
        return Tri::False; /* font-tech(), font-format(), at-rule()... not supported */
    }
    return Tri::False;
}

Tri supports_condition(Stream &s, int depth)
{
    s.consume_ws();
    const Token t = s.peek();
    if (t.type == TokenType::Ident && equal_ignoring_ascii_case(t.value, "not")) {
        s.consume_including_ws();
        return tri_not(supports_in_parens(s, depth + 1));
    }
    Tri r = supports_in_parens(s, depth + 1);
    s.consume_ws();
    int mode = 0;
    while (!s.at_end() && s.peek().type == TokenType::Ident) {
        const Token &op = s.peek();
        int m = equal_ignoring_ascii_case(op.value, "and") ? 1 : equal_ignoring_ascii_case(op.value, "or") ? 2 : 0;
        if (!m || (mode && m != mode)) return Tri::False;
        mode = m;
        s.consume_including_ws();
        Tri n = supports_in_parens(s, depth + 1);
        r = m == 1 ? tri_and(r, n) : tri_or(r, n);
        s.consume_ws();
    }
    if (!s.at_end()) return Tri::False;
    return r;
}

} // namespace

bool supports_matches(const Token *tokens, size_t count)
{
    Stream s(tokens, count);
    return supports_condition(s, 0) == Tri::True;
}

RuleConditions rule_conditions(const MediaValues &values)
{
    RuleConditions c;
    c.applies = [values](const StyleSheet &sheet, const Rule &r) {
        size_t n = r.prelude.end - r.prelude.begin;
        switch (r.type) {
        case RuleType::Media: return media_matches(sheet.tokens(r.prelude), n, values);
        case RuleType::Supports: return supports_matches(sheet.tokens(r.prelude), n);
        default: return false;
        }
    };
    return c;
}

} // namespace veyra::css
