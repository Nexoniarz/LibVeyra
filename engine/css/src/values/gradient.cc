/* Validating the gradient functions (css-images-3/4): the value keeps the source text, this says
   whether the source is a gradient at all. Checked against WPT's css-images parsing pages. */
#include "gradient.h"
#include "color.h"
#include <cctype>

namespace veyra::css {

namespace {

using V = ValueId;

std::string word(const Stream &s)
{
    std::string w;
    const Token &t = s.peek();
    if (t.type != TokenType::Ident)
        return w;
    for (char ch : t.value) w.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    return w;
}

bool eat(Stream &s, const char *w)
{
    if (word(s) != w)
        return false;
    s.consume_including_ws();
    return true;
}

bool one_of(const std::string &w, std::initializer_list<const char *> set)
{
    for (const char *x : set)
        if (w == x) return true;
    return false;
}

} // namespace

/* in <color-space> [ <hue-method> hue ]? */
bool valid_interpolation(Stream &s)
{
    if (!eat(s, "in"))
        return false;
    std::string sp = word(s);
    static const char *const rect[] = { "srgb", "srgb-linear", "display-p3", "display-p3-linear", "a98-rgb", "prophoto-rgb", "rec2020", "lab", "oklab", "xyz", "xyz-d50", "xyz-d65" };
    static const char *const polar[] = { "hsl", "hwb", "lch", "oklch" };
    bool is_polar = false, ok = false;
    for (const char *x : rect) if (sp == x) ok = true;
    for (const char *x : polar) if (sp == x) ok = is_polar = true;
    if (!ok)
        return false;
    s.consume_including_ws();
    if (is_polar && one_of(word(s), { "shorter", "longer", "increasing", "decreasing" })) {
        std::string m = word(s);
        if (!one_of(m, { "shorter", "longer", "increasing", "decreasing" }))
            return false;
        s.consume_including_ws();
        if (!eat(s, "hue"))
            return false;
    }
    return true;
}

namespace {

/* a <position>: one to four values, as the origin grammars have it */
bool position(Stream &s, const Context &c)
{
    auto kw = [&]() { return consume_ident_of(s, V::Left, V::Center, V::Right, V::Top, V::Bottom); };
    auto lp = [&]() { return consume_length_or_percent(s, c, ValueRange::All, UnitlessQuirk::Forbid, AllowCalcSize::Forbid); };
    auto is_x = [](const Value &v) { return v.id == V::Left || v.id == V::Right; };
    auto is_y = [](const Value &v) { return v.id == V::Top || v.id == V::Bottom; };
    size_t at = s.save();
    Maybe k1 = kw();
    if (k1 && k1->id != V::Center) {
        if (Maybe o1 = lp()) {
            if (Maybe k2 = kw()) {
                if (k2->id != V::Center && lp() && ((is_x(*k1) && is_y(*k2)) || (is_y(*k1) && is_x(*k2))))
                    return true;
            }
            s.restore(at);
        } else s.restore(at);
    } else s.restore(at);
    Maybe a = kw();
    bool a_lp = false;
    if (!a) { if (!lp()) return false; a_lp = true; }
    size_t mid = s.save();
    Maybe b = kw();
    bool b_lp = false;
    if (!b) { if (lp()) b_lp = true; }
    if (!b && !b_lp) { s.restore(mid); return true; }
    if (a_lp) return !b || b->id == V::Center || is_y(*b);
    if (is_y(*a)) return b && !b_lp && (is_x(*b) || b->id == V::Center);
    if (is_x(*a)) return b_lp || (b && (is_y(*b) || b->id == V::Center));
    /* center */
    return true;
}

/* the color stops: <color> <stop>{0,2} and the hints between them */
bool stops(Stream &s, const Context &c, bool conic)
{
    int colors = 0;
    bool last_hint = true; /* a hint cannot come first or twice running */
    auto pos = [&]() -> bool {
        if (conic) {
            if (s.peek().type == TokenType::Function && s.peek().is_function("calc")) {
                Value v; CalcCategory cat;
                if (!consume_math_function(s, c, math::AllowPercent, v, cat)) return false;
                return cat == CalcCategory::Angle || cat == CalcCategory::AnglePercent || cat == CalcCategory::Percent;
            }
            if (consume_angle(s, c, UnitlessQuirk::Allow)) return true;
            return consume_length_or_percent(s, c, ValueRange::All, UnitlessQuirk::Forbid, AllowCalcSize::Forbid).has_value()
                       ? false /* a length is not an angle */
                       : consume_percent(s, c, ValueRange::All).has_value();
        }
        return consume_length_or_percent(s, c, ValueRange::All, UnitlessQuirk::Forbid, AllowCalcSize::Forbid).has_value();
    };
    for (;;) {
        s.consume_ws();
        if (consume_color(s, c)) {
            colors++;
            int n = 0;
            while (n < 2 && pos()) n++;
            last_hint = false;
        } else {
            if (last_hint || !pos())
                return false;
            last_hint = true;
        }
        if (!consume_comma(s))
            break;
    }
    return colors >= 1 && !last_hint && s.at_end();
}

} // namespace

bool valid_gradient(std::string_view name, Stream in, const Context &c)
{
    in.consume_ws();
    bool repeating = name.rfind("repeating-", 0) == 0;
    std::string kind(name.substr(repeating ? 10 : 0));
    bool conic = kind == "conic-gradient";
    bool prefix = false, interp = false, shape_done = false;
    if (kind == "linear-gradient") {
        for (int i = 0; i < 2; i++) {
            if (word(in) == "in") {
                if (interp || !valid_interpolation(in)) return false;
                interp = true; prefix = true;
            } else if (!shape_done) {
                if (word(in) == "to") {
                    in.consume_including_ws();
                    Maybe a = consume_ident_of(in, V::Left, V::Right, V::Top, V::Bottom);
                    if (!a) return false;
                    if (Maybe b = consume_ident_of(in, V::Left, V::Right, V::Top, V::Bottom)) {
                        bool ah = a->id == V::Left || a->id == V::Right, bh = b->id == V::Left || b->id == V::Right;
                        if (ah == bh) return false;
                    }
                    shape_done = prefix = true;
                } else if (consume_angle(in, c, UnitlessQuirk::Allow)) {
                    shape_done = prefix = true;
                } else break;
            } else break;
        }
    } else if (kind == "radial-gradient") {
        bool have_shape = false, have_size = false, circle = false, ellipse = false;
        for (int guard = 0; guard < 6; guard++) {
            std::string w = word(in);
            if (w == "in") {
                if (interp || !valid_interpolation(in)) return false;
                interp = prefix = true;
            } else if (w == "circle" || w == "ellipse") {
                if (have_shape) return false;
                have_shape = prefix = true;
                circle = w == "circle"; ellipse = !circle;
                in.consume_including_ws();
            } else if (one_of(w, { "closest-side", "farthest-side", "closest-corner", "farthest-corner" })) {
                if (have_size) return false;
                have_size = prefix = true;
                in.consume_including_ws();
                if (ellipse || circle) { /* shape and extent in either order: fine */ }
            } else if (!have_size) {
                size_t at = in.save();
                Maybe a = consume_length_or_percent(in, c, ValueRange::NonNegative, UnitlessQuirk::Forbid, AllowCalcSize::Forbid);
                if (!a) {
                    in.restore(at);
                    if (consume_length_or_percent(in, c, ValueRange::All, UnitlessQuirk::Forbid, AllowCalcSize::Forbid)) return false; /* negative */
                    break;
                }
                Maybe b = consume_length_or_percent(in, c, ValueRange::NonNegative, UnitlessQuirk::Forbid, AllowCalcSize::Forbid);
                bool a_pct = a->kind == ValueKind::Numeric && a->unit == Unit::Percentage;
                if (circle && (b || a_pct)) return false;
                if (ellipse && !b) return false;
                if (!have_shape && !b && a_pct) return false;
                if (!have_shape && !b) circle = true;
                have_size = prefix = true;
            } else break;
        }
        if (word(in) == "at") {
            in.consume_including_ws();
            if (!position(in, c)) return false;
            prefix = true;
        }
        if (word(in) == "in") {
            if (interp || !valid_interpolation(in)) return false;
            interp = prefix = true;
        }
    } else if (conic) {
        for (int guard = 0; guard < 3; guard++) {
            std::string w = word(in);
            if (w == "from") {
                if (shape_done) return false;
                in.consume_including_ws();
                if (!consume_angle(in, c, UnitlessQuirk::Allow)) return false;
                shape_done = prefix = true;
            } else if (w == "at") {
                in.consume_including_ws();
                if (!position(in, c)) return false;
                prefix = true;
            } else if (w == "in") {
                if (interp || !valid_interpolation(in)) return false;
                interp = prefix = true;
            } else break;
        }
    } else return false;
    if (prefix && !consume_comma(in))
        return false;
    return stops(in, c, conic);
}

} // namespace veyra::css
