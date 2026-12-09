/* See gradient.h */
#include "gradient.h"

#include "../compute/colors.h"
#include "../parser/tokenizer.h"
#include "../values/color.h"
#include "../values/consume.h"
#include "../values/strings.h"

#include <algorithm>
#include <cmath>

namespace veyra::css {

namespace {

struct Len { double v = 0; bool pct = false; };
struct Stop { Rgba color; bool has = false; Len pos; bool angle = false; };

bool ieq(std::string_view a, std::string_view b) { return equal_ignoring_ascii_case(a, b); }

bool read_len(Stream &s, const GradientEnv &env, Len &out)
{
    const Token &t = s.peek();
    if (t.type == TokenType::Percentage) { out = { t.number, true }; s.consume_including_ws(); return true; }
    if (t.type == TokenType::Number && t.number == 0) { out = { 0, false }; s.consume_including_ws(); return true; }
    if (t.type != TokenType::Dimension) return false;
    std::string_view u = t.value;
    double n = t.number, px;
    if (ieq(u, "px")) px = n;
    else if (ieq(u, "em")) px = n * env.font_px;
    else if (ieq(u, "rem")) px = n * env.root_font_px;
    else if (ieq(u, "ex") || ieq(u, "ch")) px = n * env.font_px * 0.5;
    else if (ieq(u, "cm")) px = n * 96 / 2.54;
    else if (ieq(u, "mm")) px = n * 96 / 25.4;
    else if (ieq(u, "q")) px = n * 96 / 101.6;
    else if (ieq(u, "in")) px = n * 96;
    else if (ieq(u, "pt")) px = n * 96 / 72;
    else if (ieq(u, "pc")) px = n * 16;
    else return false;
    out = { px, false };
    s.consume_including_ws();
    return true;
}

bool read_angle(Stream &s, double &deg)
{
    const Token &t = s.peek();
    if (t.type == TokenType::Number && t.number == 0) { deg = 0; s.consume_including_ws(); return true; }
    if (t.type != TokenType::Dimension) return false;
    std::string_view u = t.value;
    if (ieq(u, "deg")) deg = t.number;
    else if (ieq(u, "grad")) deg = t.number * 0.9;
    else if (ieq(u, "rad")) deg = t.number * 180 / M_PI;
    else if (ieq(u, "turn")) deg = t.number * 360;
    else return false;
    s.consume_including_ws();
    return true;
}

bool comma_or_end(Stream &s)
{
    s.consume_ws();
    if (s.at_end()) return true;
    return consume_comma(s);
}

bool at_comma_or_end(Stream &s)
{
    return s.at_end() || s.peek().type == TokenType::Comma;
}

double px_of(const Len &l, double base) { return l.pct ? base * l.v / 100 : l.v; }

/* <position>: one or two of left/center/right/top/bottom/<length-percentage>; the result in px from the tile's top-left */
bool read_position(Stream &s, const GradientEnv &env, double w, double h, double &x, double &y)
{
    struct Part { int kw = -1; Len len; bool is_len = false; }; /* kw: 0 left, 1 center, 2 right, 3 top, 4 bottom */
    std::vector<Part> parts;
    while (parts.size() < 2) {
        Part p;
        const Token &t = s.peek();
        if (t.type == TokenType::Ident) {
            if (ieq(t.value, "left")) p.kw = 0;
            else if (ieq(t.value, "center")) p.kw = 1;
            else if (ieq(t.value, "right")) p.kw = 2;
            else if (ieq(t.value, "top")) p.kw = 3;
            else if (ieq(t.value, "bottom")) p.kw = 4;
            else break;
            s.consume_including_ws();
        } else if (read_len(s, env, p.len)) {
            p.is_len = true;
        } else break;
        parts.push_back(p);
    }
    if (parts.empty()) return false;
    x = w / 2; y = h / 2;
    auto kx = [&](int k) { return k == 0 ? 0.0 : k == 2 ? w : w / 2; };
    auto ky = [&](int k) { return k == 3 ? 0.0 : k == 4 ? h : h / 2; };
    if (parts.size() == 1) {
        const Part &p = parts[0];
        if (p.is_len) x = px_of(p.len, w);
        else if (p.kw == 3 || p.kw == 4) y = ky(p.kw);
        else x = kx(p.kw);
        return true;
    }
    Part a = parts[0], b = parts[1];
    bool a_vertical = !a.is_len && (a.kw == 3 || a.kw == 4);
    bool b_horizontal = !b.is_len && (b.kw == 0 || b.kw == 2);
    if (a_vertical || b_horizontal) std::swap(a, b);
    x = a.is_len ? px_of(a.len, w) : kx(a.kw);
    y = b.is_len ? px_of(b.len, h) : ky(b.kw);
    return true;
}

bool parse_color(Stream &s, const GradientEnv &env, Rgba &out)
{
    Context ctx;
    size_t at = s.save();
    Maybe c = consume_color(s, ctx);
    if (!c) { s.restore(at); return false; }
    Value cur = Value::color(0);
    cur.rgba = (uint32_t(env.current.r) << 24) | (uint32_t(env.current.g) << 16) | (uint32_t(env.current.b) << 8) | env.current.a;
    ColorEnv ce;
    ce.currentcolor = &cur;
    std::optional<Value> computed = compute_color(*c, ce);
    if (!computed) return false;
    s.consume_ws();
    return to_rgba(*computed, env.current, out);
}

} // namespace

bool resolve_gradient(const std::string &source, const GradientEnv &env, double w, double h, ResolvedGradient &out)
{
    Tokenizer tz(source);
    std::vector<Token> tokens = tz.all();
    Stream top(tokens.data(), tokens.size());
    top.consume_ws();
    if (top.peek().type != TokenType::Function) return false;
    std::string name(top.peek().value);
    for (char &c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    bool repeating = name.rfind("repeating-", 0) == 0;
    std::string base = repeating ? name.substr(10) : name;
    ResolvedGradient::Kind kind;
    if (base == "linear-gradient") kind = ResolvedGradient::Kind::Linear;
    else if (base == "radial-gradient") kind = ResolvedGradient::Kind::Radial;
    else if (base == "conic-gradient") kind = ResolvedGradient::Kind::Conic;
    else return false;
    Stream s = top.block();
    s.consume_ws();

    /* the prelude */
    double angle = 180;
    bool corner = false;
    int csx = 0, csy = 0;
    bool circle = false;
    enum Size { ClosestSide, FarthestSide, ClosestCorner, FarthestCorner, Explicit } size = FarthestCorner;
    Len rx_l, ry_l;
    int nlens = 0;
    double px_ = w / 2, py_ = h / 2, from = 0;

    auto skip_interpolation = [&] {
        if (s.peek().type == TokenType::Ident && ieq(s.peek().value, "in")) {
            while (!s.at_end() && s.peek().type != TokenType::Comma) {
                const Token &t = s.peek();
                if (t.type == TokenType::Ident && (ieq(t.value, "at") || ieq(t.value, "from"))) break;
                s.consume_including_ws();
            }
        }
    };

    if (kind == ResolvedGradient::Kind::Linear) {
        if (s.peek().type == TokenType::Ident && ieq(s.peek().value, "to")) {
            s.consume_including_ws();
            int hx = 0, vy = 0;
            for (int i = 0; i < 2 && s.peek().type == TokenType::Ident; i++) {
                std::string_view k = s.peek().value;
                if (ieq(k, "left")) hx = -1;
                else if (ieq(k, "right")) hx = 1;
                else if (ieq(k, "top")) vy = -1;
                else if (ieq(k, "bottom")) vy = 1;
                else return false;
                s.consume_including_ws();
            }
            if (!hx && !vy) return false;
            if (hx && vy) { corner = true; csx = hx; csy = vy; }
            else angle = hx ? (hx > 0 ? 90 : 270) : (vy > 0 ? 180 : 0);
            skip_interpolation();
            if (!comma_or_end(s)) return false;
        } else if (read_angle(s, angle)) {
            skip_interpolation();
            if (!comma_or_end(s)) return false;
        } else {
            size_t at = s.save();
            skip_interpolation();
            if (s.save() != at) { if (!comma_or_end(s)) return false; }
        }
    } else if (kind == ResolvedGradient::Kind::Radial) {
        bool any = false;
        for (;;) {
            const Token &t = s.peek();
            if (t.type == TokenType::Ident) {
                std::string_view k = t.value;
                if (ieq(k, "circle")) { circle = true; any = true; s.consume_including_ws(); continue; }
                if (ieq(k, "ellipse")) { circle = false; any = true; s.consume_including_ws(); continue; }
                if (ieq(k, "closest-side")) { size = ClosestSide; any = true; s.consume_including_ws(); continue; }
                if (ieq(k, "farthest-side")) { size = FarthestSide; any = true; s.consume_including_ws(); continue; }
                if (ieq(k, "closest-corner")) { size = ClosestCorner; any = true; s.consume_including_ws(); continue; }
                if (ieq(k, "farthest-corner")) { size = FarthestCorner; any = true; s.consume_including_ws(); continue; }
                if (ieq(k, "at")) {
                    s.consume_including_ws();
                    if (!read_position(s, env, w, h, px_, py_)) return false;
                    any = true;
                    continue;
                }
                if (ieq(k, "in")) { skip_interpolation(); any = true; continue; }
                break;
            }
            Len l;
            if (nlens < 2 && read_len(s, env, l)) { (nlens++ == 0 ? rx_l : ry_l) = l; size = Explicit; any = true; continue; }
            break;
        }
        if (any && !comma_or_end(s)) return false;
    } else {
        for (;;) {
            const Token &t = s.peek();
            if (t.type == TokenType::Ident && ieq(t.value, "from")) {
                s.consume_including_ws();
                if (!read_angle(s, from)) return false;
                continue;
            }
            if (t.type == TokenType::Ident && ieq(t.value, "at")) {
                s.consume_including_ws();
                if (!read_position(s, env, w, h, px_, py_)) return false;
                continue;
            }
            if (t.type == TokenType::Ident && ieq(t.value, "in")) { skip_interpolation(); continue; }
            break;
        }
        s.consume_ws();
        if (s.peek().type == TokenType::Comma) consume_comma(s);
    }

    /* the stops */
    std::vector<Stop> stops;
    bool conic = kind == ResolvedGradient::Kind::Conic;
    for (;;) {
        s.consume_ws();
        if (s.at_end()) break;
        size_t at = s.save();
        {   /* a color hint: a lone length or percentage */
            Len l; double a;
            if ((read_len(s, env, l) || (conic && read_angle(s, a))) && at_comma_or_end(s)) {
                if (!comma_or_end(s)) return false;
                continue;
            }
            s.restore(at);
        }
        Stop st;
        if (!parse_color(s, env, st.color)) return false;
        for (int i = 0; i < 2; i++) {
            Len l; double a;
            if (conic && read_angle(s, a)) l = { a / 360 * 100, true };
            else if (!read_len(s, env, l)) break;
            Stop copy = st;
            copy.has = true; copy.pos = l;
            if (i == 0) st = copy;
            else { stops.push_back(st); st.color = copy.color; st.pos = l; st.has = true; }
        }
        stops.push_back(st);
        if (!comma_or_end(s)) return false;
    }
    if (stops.empty()) return false;

    /* geometry and the length the stops' px positions are measured against */
    ResolvedGradient g;
    g.kind = kind;
    g.repeating = repeating;
    double length = 1;
    if (kind == ResolvedGradient::Kind::Linear) {
        double dx, dy;
        if (corner) {
            double hyp = std::hypot(w, h);
            dx = hyp > 0 ? csx * h / hyp : 0;
            dy = hyp > 0 ? csy * w / hyp : 1;
        } else {
            double r = angle * M_PI / 180;
            dx = std::sin(r); dy = -std::cos(r);
        }
        length = std::fabs(w * dx) + std::fabs(h * dy);
        g.x0 = w / 2 - dx * length / 2; g.y0 = h / 2 - dy * length / 2;
        g.x1 = w / 2 + dx * length / 2; g.y1 = h / 2 + dy * length / 2;
    } else if (kind == ResolvedGradient::Kind::Radial) {
        g.cx = px_; g.cy = py_;
        double dl = px_, dr = w - px_, dt = py_, db = h - py_;
        double near_x = std::min(dl, dr), far_x = std::max(dl, dr), near_y = std::min(dt, db), far_y = std::max(dt, db);
        double rx, ry;
        if (size == Explicit) {
            if (circle) rx = ry = px_of(rx_l, w);
            else { rx = px_of(rx_l, w); ry = nlens > 1 ? px_of(ry_l, h) : rx; if (nlens == 1 && rx_l.pct) ry = px_of(rx_l, h); }
        } else if (circle) {
            switch (size) {
            case ClosestSide: rx = std::min(near_x, near_y); break;
            case FarthestSide: rx = std::max(far_x, far_y); break;
            case ClosestCorner: rx = std::hypot(near_x, near_y); break;
            default: rx = std::hypot(far_x, far_y); break;
            }
            ry = rx;
        } else {
            switch (size) {
            case ClosestSide: rx = near_x; ry = near_y; break;
            case FarthestSide: rx = far_x; ry = far_y; break;
            case ClosestCorner: rx = near_x * M_SQRT2; ry = near_y * M_SQRT2; break;
            default: rx = far_x * M_SQRT2; ry = far_y * M_SQRT2; break;
            }
        }
        g.rx = std::max(rx, 1e-6); g.ry = std::max(ry, 1e-6);
        length = g.rx;
    } else {
        g.cx = px_; g.cy = py_;
        g.from_deg = from;
        length = 1;
    }

    /* positions: lengths against the gradient line; missing ones spread evenly */
    std::vector<double> pos(stops.size(), 0);
    std::vector<char> known(stops.size(), 0);
    for (size_t i = 0; i < stops.size(); i++)
        if (stops[i].has) {
            const Len &l = stops[i].pos;
            pos[i] = conic ? l.v / 100 : (l.pct ? l.v / 100 : (length > 0 ? l.v / length : 0));
            known[i] = 1;
        }
    if (!known[0]) { pos[0] = 0; known[0] = 1; }
    if (!known.back()) { pos.back() = 1; known.back() = 1; }
    double running = pos[0];
    for (size_t i = 0; i < stops.size(); i++) { if (known[i]) { pos[i] = std::max(pos[i], running); running = pos[i]; } }
    for (size_t i = 0; i < stops.size();) {
        if (known[i]) { i++; continue; }
        size_t j = i;
        while (!known[j]) j++;
        double a = pos[i - 1], b = pos[j];
        for (size_t k = i; k < j; k++) pos[k] = a + (b - a) * double(k - i + 1) / double(j - i + 1);
        i = j;
    }
    for (size_t i = 0; i < stops.size(); i++) g.stops.push_back({ pos[i], stops[i].color });
    out = std::move(g);
    return true;
}

} // namespace veyra::css
