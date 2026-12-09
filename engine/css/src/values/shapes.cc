/* Shape grammars beyond inset/circle/ellipse/polygon: rect(), xywh(), shape(), SVG path data, ray(), and the
   properties that take them (shape-outside, offset-path). Values keep their source as a String item. */
#include "shapes.h"
#include <cctype>

namespace veyra::css {

namespace {

using V = ValueId;

std::string lower(std::string_view v)
{
    std::string w;
    for (char ch : v) w.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    return w;
}

std::string word(const Stream &s)
{
    const Token &t = s.peek();
    return t.type == TokenType::Ident ? lower(t.value) : std::string();
}

bool eat(Stream &s, const char *w)
{
    if (word(s) != w) return false;
    s.consume_including_ws();
    return true;
}

Maybe lp(Stream &s, const Context &c, ValueRange r = ValueRange::All)
{
    return consume_length_or_percent(s, c, r, UnitlessQuirk::Forbid, AllowCalcSize::Forbid);
}

bool pair(Stream &s, const Context &c)
{
    return lp(s, c) && lp(s, c);
}

/* <border-radius> after `round`: one to four lengths, optionally / one to four */
bool radius(Stream &s, const Context &c)
{
    int n = 0;
    while (n < 4 && lp(s, c, ValueRange::NonNegative)) n++;
    if (n == 0) return false;
    if (consume_slash(s)) {
        n = 0;
        while (n < 4 && lp(s, c, ValueRange::NonNegative)) n++;
        if (n == 0) return false;
    }
    return true;
}

bool shape_command(Stream &s, const Context &c)
{
    std::string w = word(s);
    if (w == "close") { s.consume_including_ws(); return true; }
    if (w != "move" && w != "line" && w != "hline" && w != "vline" && w != "curve" && w != "smooth" && w != "arc")
        return false;
    s.consume_including_ws();
    if (!eat(s, "to") && !eat(s, "by")) return false;
    if (w == "hline" || w == "vline") return lp(s, c).has_value();
    if (!pair(s, c)) return false;
    if (w == "move" || w == "line") return true;
    if (w == "curve") {
        if (!eat(s, "with") || !pair(s, c)) return false;
        if (consume_slash(s)) return pair(s, c);
        return true;
    }
    if (w == "smooth") {
        if (eat(s, "with")) return pair(s, c);
        return true;
    }
    /* arc */
    if (!eat(s, "of")) return false;
    if (!lp(s, c, ValueRange::NonNegative)) return false;
    lp(s, c, ValueRange::NonNegative);
    bool sweep = false, size = false, rot = false;
    for (int i = 0; i < 3; i++) {
        std::string k = word(s);
        if ((k == "cw" || k == "ccw") && !sweep) { sweep = true; s.consume_including_ws(); }
        else if ((k == "large" || k == "small") && !size) { size = true; s.consume_including_ws(); }
        else if (k == "rotate" && !rot) {
            s.consume_including_ws();
            if (!consume_angle(s, c, UnitlessQuirk::Forbid)) return false;
            rot = true;
        } else break;
    }
    return true;
}

} // namespace

/* M/m L/l H/h V/v C/c S/s Q/q T/t A/a Z/z with the numbers each needs */
bool valid_path_data(std::string_view d)
{
    size_t i = 0, n = d.size();
    auto ws = [&] { while (i < n && (std::isspace(static_cast<unsigned char>(d[i])) || d[i] == ',')) i++; };
    auto number = [&]() -> bool {
        ws();
        size_t st = i;
        if (i < n && (d[i] == '+' || d[i] == '-')) i++;
        size_t digits = 0;
        while (i < n && std::isdigit(static_cast<unsigned char>(d[i]))) { i++; digits++; }
        if (i < n && d[i] == '.') { i++; while (i < n && std::isdigit(static_cast<unsigned char>(d[i]))) { i++; digits++; } }
        if (!digits) { i = st; return false; }
        if (i < n && (d[i] == 'e' || d[i] == 'E')) {
            size_t save = i++;
            if (i < n && (d[i] == '+' || d[i] == '-')) i++;
            size_t e = 0;
            while (i < n && std::isdigit(static_cast<unsigned char>(d[i]))) { i++; e++; }
            if (!e) i = save;
        }
        return true;
    };
    auto flag = [&]() -> bool { ws(); if (i < n && (d[i] == '0' || d[i] == '1')) { i++; return true; } return false; };
    ws();
    if (i >= n) return false;
    bool first = true;
    while (i < n) {
        ws();
        if (i >= n) break;
        char cmd = d[i++];
        char u = static_cast<char>(std::toupper(static_cast<unsigned char>(cmd)));
        if (first && u != 'M') return false;
        first = false;
        int args;
        switch (u) {
        case 'M': case 'L': case 'T': args = 2; break;
        case 'H': case 'V': args = 1; break;
        case 'C': args = 6; break;
        case 'S': case 'Q': args = 4; break;
        case 'A': args = 7; break;
        case 'Z': args = 0; break;
        default: return false;
        }
        if (args == 0) continue;
        int groups = 0;
        for (;;) {
            ws();
            size_t save = i;
            bool ok = true;
            for (int k = 0; k < args && ok; k++) {
                if (u == 'A' && (k == 3 || k == 4)) ok = flag();
                else ok = number();
            }
            if (!ok) {
                if (groups == 0) return false;
                i = save;
                break;
            }
            groups++;
            ws();
            if (i >= n || std::isalpha(static_cast<unsigned char>(d[i]))) break;
        }
    }
    return true;
}

Maybe shape_function(std::string_view name, Stream in, const Context &c, std::string_view source)
{
    in.consume_ws();
    bool ok = false;
    if (name == "rect") {
        int n = 0;
        while (n < 4) {
            if (consume_ident_of(in, V::Auto)) { n++; continue; }
            if (!lp(in, c)) break;
            n++;
        }
        ok = n == 4;
        if (ok && eat(in, "round")) ok = radius(in, c);
    } else if (name == "xywh") {
        ok = lp(in, c) && lp(in, c) && lp(in, c, ValueRange::NonNegative) && lp(in, c, ValueRange::NonNegative);
        if (ok && eat(in, "round")) ok = radius(in, c);
    } else if (name == "shape") {
        if (!eat(in, "nonzero")) eat(in, "evenodd");
        ok = eat(in, "from") && pair(in, c);
        while (ok && consume_comma(in)) ok = shape_command(in, c);
        ok = ok && !in.at_end() ? false : ok;
        if (ok) { /* at least one command after the origin */ }
    }
    if (!ok || !in.at_end())
        return std::nullopt;
    Value v;
    v.kind = ValueKind::Shape;
    v.text = std::string(source);
    return v;
}

/* ray( <angle> && <size>? && contain? && [at <position>]? ) */
Maybe ray_function(Stream in, const Context &c, bool (*position)(Stream &, const Context &), std::string_view source)
{
    in.consume_ws();
    bool angle = false, size = false, contain = false, at = false;
    for (int guard = 0; guard < 4 && !in.at_end(); guard++) {
        std::string w = word(in);
        if (!angle && consume_angle(in, c, UnitlessQuirk::Forbid)) { angle = true; continue; }
        if (!size && (w == "closest-side" || w == "farthest-side" || w == "closest-corner" || w == "farthest-corner" || w == "sides")) {
            size = true; in.consume_including_ws(); continue;
        }
        if (!contain && w == "contain") { contain = true; in.consume_including_ws(); continue; }
        if (!at && w == "at") {
            in.consume_including_ws();
            if (!position(in, c)) return std::nullopt;
            at = true;
            continue;
        }
        break;
    }
    if (!angle || !in.at_end())
        return std::nullopt;
    Value v;
    v.kind = ValueKind::Shape;
    v.text = std::string(source);
    return v;
}

} // namespace veyra::css
