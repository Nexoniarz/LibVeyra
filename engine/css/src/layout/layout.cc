/* See layout.h */
#include "layout.h"

#include "../values/strings.h"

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
    case V::InlineBlock: case V::InlineFlex: case V::InlineGrid: case V::InlineTable: return Disp::InlineBlock;
    default: return Disp::Block;
    }
}

bool out_of_flow(const ComputedStyle &s)
{
    const Value &p = s.get(P::Position);
    return is_kw(p, V::Absolute) || is_kw(p, V::Fixed);
}

bool establishes_bfc(const ComputedStyle &s)
{
    const Value &d = s.get(P::Display);
    if (is_kw(d, V::FlowRoot) || is_kw(d, V::Flex) || is_kw(d, V::Grid) || is_kw(d, V::Table)) return true;
    for (P p : { P::OverflowX, P::OverflowY }) {
        const Value &o = s.get(p);
        if (o.kind == ValueKind::Keyword && o.id != V::Visible && o.id != V::Clip) return true;
    }
    return false;
}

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
    }
}

/* ---- inline items ---- */

struct Item {
    enum Kind { Word, Space, Open, Close, Atom, Break } kind = Word;
    std::string text;
    double width = 0;
    bool collapsible = true;   /* Space */
    bool can_wrap = true;
    const ComputedStyle *style = nullptr;
    ElementHandle node = nullptr;
    LayoutBox *box = nullptr;  /* Atom, in layout mode */
    double min_w = 0;          /* Atom: its min-content outer width, in intrinsic mode */
};

struct Layouter {
    const LayoutHost &host;
    const StyleEngine &styles;
    double vw, vh;
    Layouter(const LayoutHost &h, const StyleEngine &st, double w, double hgt) : host(h), styles(st), vw(w), vh(hgt) {}
    std::unordered_map<const ComputedStyle *, double> space_w;
    std::unordered_map<const ComputedStyle *, FontMetrics> metric_cache;

    const ComputedStyle *style_of(ElementHandle e) const { return styles.style(e); }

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

    void edges(const ComputedStyle &s, double cbw, LayoutBox &b, bool horizontal_margins_auto_ok = true)
    {
        (void)horizontal_margins_auto_ok;
        b.padding = { px(s.get(P::PaddingTop), cbw), px(s.get(P::PaddingRight), cbw), px(s.get(P::PaddingBottom), cbw), px(s.get(P::PaddingLeft), cbw) };
        auto w = [&](P p) { return std::max(0.0, px(s.get(p), 0)); };
        b.border_width = { w(P::BorderTopWidth), w(P::BorderRightWidth), w(P::BorderBottomWidth), w(P::BorderLeftWidth) };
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
        auto flush_word = [&](size_t from, size_t to) {
            if (to <= from) return;
            Item it;
            it.kind = Item::Word;
            it.text = std::string(t.substr(from, to - from));
            it.width = host.measure_text(it.text, s);
            it.style = &s; it.node = node; it.can_wrap = wrap;
            c.items.push_back(std::move(it));
            c.last_space = false;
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
                int n = ch == '\t' ? 8 : 1;
                for (int k = 0; k < n; k++) {
                    Item sp; sp.kind = Item::Space; sp.width = space_width(s); sp.collapsible = false;
                    sp.style = &s; sp.node = node; sp.can_wrap = wrap && !is_kw(col, V::BreakSpaces) ? wrap : wrap;
                    sp.text = " ";
                    c.items.push_back(sp);
                }
                c.last_space = true;
            } else if (!c.last_space) {
                Item sp; sp.kind = Item::Space; sp.width = space_width(s); sp.collapsible = true;
                sp.style = &s; sp.node = node; sp.can_wrap = wrap; sp.text = " ";
                c.items.push_back(sp);
                c.last_space = true;
            }
        }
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
        if (d == Disp::None || out_of_flow(*cs)) return;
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
        if (d == Disp::Inline) {
            double pw = std::max(0.0, px(cs->get(P::PaddingLeft), 0)), bw = std::max(0.0, px(cs->get(P::BorderLeftWidth), 0));
            double ml = px(cs->get(P::MarginLeft), 0);
            Item o; o.kind = Item::Open; o.width = pw + bw + ml; o.style = cs; o.node = n;
            c.items.push_back(o);
            for (ElementHandle k = host.first_node(n); k; k = host.next_node(k))
                collect_node(c, k, n, *cs);
            double pr = std::max(0.0, px(cs->get(P::PaddingRight), 0)), br = std::max(0.0, px(cs->get(P::BorderRightWidth), 0));
            double mr = px(cs->get(P::MarginRight), 0);
            Item cl; cl.kind = Item::Close; cl.width = pr + br + mr; cl.style = cs; cl.node = n;
            c.items.push_back(cl);
            return;
        }
        /* an atomic inline: inline-block, or a block inside inline content */
        Item a;
        a.kind = Item::Atom; a.style = cs; a.node = n;
        if (c.intrinsic) {
            Intr in = outer_intrinsic(n, *cs);
            a.width = in.max; a.min_w = in.min;
        } else {
            auto box = std::make_unique<LayoutBox>();
            layout_atom(*box, n, *cs, c.atom_avail);
            a.width = box->margin_box().w;
            a.box = box.get();
            atom_store.push_back(std::move(box));
        }
        c.items.push_back(std::move(a));
        c.last_space = false;
    }

    std::vector<std::unique_ptr<LayoutBox>> atom_store;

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
            }
        }
        end_word();
        r.max = std::max(r.max, line);
        r.min = longest;
        return r;
    }

    /* content-box min/max width of an element's contents */
    Intr intrinsic(ElementHandle el, const ComputedStyle &st)
    {
        Intr r;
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
            each_node(el, [&](ElementHandle n) {
                const ComputedStyle *cs = host.is_text(n) ? nullptr : style_of(n);
                if (cs && display_of(*cs) == Disp::Block && !out_of_flow(*cs)) {
                    flush();
                    Intr i = outer_intrinsic(n, *cs);
                    r.min = std::max(r.min, i.min); r.max = std::max(r.max, i.max);
                } else {
                    collect_node(run, n, el, st);
                }
            });
            flush();
            return r;
        }
        Collect c;
        c.intrinsic = true;
        each_node(el, [&](ElementHandle n) { collect_node(c, n, el, st); });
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
        if (shrink_to_fit) { b.margin.left = mlv; b.margin.right = mrv; return; } /* inline-blocks: auto margins are 0 */
        double rest = cbw - (w + pb) - mlv - mrv;
        if (ml_auto && mr_auto) { b.margin.left = mlv + std::max(0.0, rest) / 2; b.margin.right = mrv + std::max(0.0, rest) / 2; }
        else if (ml_auto) { b.margin.left = std::max(0.0, rest) + mlv; b.margin.right = mrv; }
        else if (mr_auto) { b.margin.left = mlv; b.margin.right = std::max(0.0, rest) + mrv; }
        else { b.margin.left = mlv; b.margin.right = mrv + rest; } /* over-constrained: margin-right takes the difference (ltr) */
    }

    /* ---- blocks ---- */

    void layout_atom(LayoutBox &b, ElementHandle el, const ComputedStyle &s, double avail)
    {
        b.node = el; b.style = &s; b.inline_block = true;
        Flow f;
        block(b, el, s, std::max(0.0, avail), kNaN, 0, f, true, true, false);
        /* sit at the origin; the line moves it */
    }

    struct ChildBlock { ElementHandle el; const ComputedStyle *style; };

    /* Lays out `b` (an element's box, or an anonymous one when el is null) with its border box's
       left margin edge at x. cbh is the containing block's height, NaN when it depends on content. */
    void block(LayoutBox &b, ElementHandle el, const ComputedStyle &s, double cbw, double cbh, double x, Flow &flow,
               bool bfc, bool shrink_to_fit, bool anonymous)
    {
        b.node = el; b.style = &s; b.anonymous = anonymous;
        double content_w;
        if (anonymous) {
            content_w = cbw;
        } else {
            edges(s, cbw, b);
            used_width(s, el, cbw, b, shrink_to_fit, content_w);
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
        double min_h = 0, max_h = kInf;
        if (!anonymous) {
            double v;
            if (eval_math(s.get(P::MinHeight), cbh, v) && !std::isnan(v)) min_h = std::max(0.0, border_box ? v - pb_v : v);
            if (eval_math(s.get(P::MaxHeight), cbh, v) && !std::isnan(v)) max_h = std::max(0.0, border_box ? v - pb_v : v);
        }
        bool top_open = !bfc && b.border_width.top == 0 && b.padding.top == 0;
        bool bottom_open = !bfc && b.border_width.bottom == 0 && b.padding.bottom == 0 && std::isnan(explicit_h) && min_h == 0;

        flow.acc.add(b.margin.top);
        if (top_open) {
            flow.pending.push_back(&b);
        } else {
            flow.resolve();
            b.border.y = flow.cursor;
            flow.cursor += b.border_width.top + b.padding.top;
        }

        double content_x = b.border.x + b.border_width.left + b.padding.left;
        double child_cbh = std::isnan(explicit_h) ? kNaN : explicit_h;
        bool had_content = false;
        if (el) {
            if (has_block_child(el)) had_content = block_children(b, el, s, content_x, content_w, child_cbh, flow);
            else had_content = inline_content(b, el, s, content_x, content_w, flow, nullptr);
        }
        (void)had_content;

        if (!bottom_open)
            flow.resolve();
        double content_top = b.border.y + b.border_width.top + b.padding.top;
        bool unresolved_empty = bottom_open && !flow.pending.empty() && flow.pending.back() == &b;
        double ch;
        if (!std::isnan(explicit_h)) ch = explicit_h;
        else if (unresolved_empty) ch = 0;
        else ch = std::max(0.0, flow.cursor - content_top);
        ch = std::max(min_h, std::min(ch, max_h));
        b.border.h = b.border_width.top + b.padding.top + ch + b.padding.bottom + b.border_width.bottom;
        if (!bottom_open) {
            flow.cursor = b.border.y + b.border.h;
        } else if (!unresolved_empty) {
            flow.cursor = std::max(flow.cursor, content_top + ch);
        }
        flow.acc.add(b.margin.bottom);
    }

    /* block-level children, with anonymous boxes around the inline runs between them */
    bool block_children(LayoutBox &b, ElementHandle el, const ComputedStyle &s, double cx, double cw, double cbh, Flow &flow)
    {
        std::vector<ElementHandle> run;
        bool any = false;
        auto flush = [&] {
            bool visible = false;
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
                inline_content(*anon, el, s, cx, cw, flow, &run);
                double top = anon->border.y;
                (void)top;
                anon->border.h = std::max(0.0, flow.cursor - anon->border.y);
                b.children.push_back(std::move(anon));
                any = true;
            }
            run.clear();
        };
        each_node(el, [&](ElementHandle n) {
            const ComputedStyle *cs = host.is_text(n) ? nullptr : style_of(n);
            if (cs && display_of(*cs) == Disp::Block && !out_of_flow(*cs)) {
                flush();
                auto child = std::make_unique<LayoutBox>();
                block(*child, n, *cs, cw, cbh, cx, flow, establishes_bfc(*cs), false, false);
                b.children.push_back(std::move(child));
                any = true;
            } else if (!cs || (display_of(*cs) != Disp::None && !out_of_flow(*cs))) {
                run.push_back(n);
            }
        });
        flush();
        return any;
    }

    /* ---- inline formatting ---- */

    struct Placed { Item item; double x; };

    bool inline_content(LayoutBox &b, ElementHandle el, const ComputedStyle &s, double cx, double cw, Flow &flow,
                        const std::vector<ElementHandle> *nodes)
    {
        Collect c;
        c.atom_avail = cw;
        if (nodes) for (ElementHandle n : *nodes) collect_node(c, n, el, s);
        else each_node(el, [&](ElementHandle n) { collect_node(c, n, el, s); });
        for (auto &a : atom_store) b.atoms.push_back(std::move(a));
        atom_store.clear();
        if (c.items.empty()) return false;

        FontMetrics sm = metrics(s);
        double sl = line_height_px(s, sm);
        double strut_above = sm.ascent + (sl - (sm.ascent + sm.descent)) / 2;
        double strut_below = sm.descent + (sl - (sm.ascent + sm.descent)) / 2;
        bool rtl = is_kw(s.get(P::Direction), V::Rtl);
        const Value &ta = s.get(P::TextAlign);
        double align = 0; /* 0 start/left, 1 center, 2 end/right */
        if (ta.kind == ValueKind::Keyword) {
            if (ta.id == V::Center) align = 1;
            else if (ta.id == V::Right) align = 2;
            else if (ta.id == V::End) align = rtl ? 0 : 2;
            else if (ta.id == V::Start) align = rtl ? 2 : 0;
        }
        double indent = 0;
        eval_math(s.get(P::TextIndent), cw, indent);

        std::vector<Placed> line;
        double x = 0;
        bool first_line = true, line_has_content = false;
        double line_start = first_line ? indent : 0;

        auto finish = [&](bool force_empty) {
            while (!line.empty() && line.back().item.kind == Item::Space) { x -= line.back().item.width; line.pop_back(); }
            if (line.empty() && !force_empty) return;
            double above = strut_above, below = strut_below;
            for (Placed &p : line) {
                const Item &i = p.item;
                if (i.kind == Item::Word || i.kind == Item::Space) {
                    FontMetrics m = metrics(*i.style);
                    double l = line_height_px(*i.style, m);
                    double half = (l - (m.ascent + m.descent)) / 2;
                    above = std::max(above, m.ascent + half);
                    below = std::max(below, m.descent + half);
                } else if (i.kind == Item::Atom) {
                    above = std::max(above, i.box->margin_box().h);
                }
            }
            flow.resolve();
            double used = x;
            double off = align == 1 ? (cw - used) / 2 : align == 2 ? cw - used : 0;
            if (off < 0 || (align != 0 && used > cw)) off = 0;
            if (rtl && align == 0) off = 0;
            LineBox lb;
            lb.rect = { cx, flow.cursor, cw, above + below };
            lb.baseline = flow.cursor + above;
            TextRun *cur = nullptr;
            for (Placed &p : line) {
                const Item &i = p.item;
                double px_ = cx + off + p.x;
                if (i.kind == Item::Word || i.kind == Item::Space) {
                    if (!cur || cur->style != i.style || cur->node != i.node) {
                        TextRun r;
                        r.x = px_; r.style = i.style; r.node = i.node; r.baseline = lb.baseline;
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
                        translate(*a, px_ - mb.x, lb.baseline - mb.bottom());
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
            case Item::Word: case Item::Atom: {
                bool wrap = it.kind == Item::Atom || it.can_wrap;
                if (wrap && line_has_content && x + it.width > cw + 0.001) {
                    std::vector<Placed> carry;
                    while (!line.empty() && line.back().item.kind == Item::Open) { carry.push_back(line.back()); line.pop_back(); }
                    while (!line.empty() && line.back().item.kind == Item::Space) { x -= line.back().item.width; line.pop_back(); }
                    for (Placed &p : carry) x -= p.item.width;
                    finish(false);
                    x = line_start;
                    std::reverse(carry.begin(), carry.end());
                    for (Placed &p : carry) { p.x = x; x += p.item.width; line.push_back(p); }
                }
                line.push_back({ it, x });
                x += it.width;
                line_has_content = true;
                break;
            }
            }
        }
        if (!line.empty() || line_has_content) finish(false);
        return !b.lines.empty();
    }
};

} // namespace

bool resolve_length(const Value &v, double base, double &out) { return eval_math(v, base, out); }

std::unique_ptr<LayoutBox> layout_document(const LayoutHost &host, const StyleEngine &styles, ElementHandle root,
                                           double viewport_width, double viewport_height)
{
    const ComputedStyle *rs = styles.style(root);
    if (!rs || display_of(*rs) == Disp::None)
        return nullptr;
    Layouter L(host, styles, viewport_width, viewport_height);
    auto box = std::make_unique<LayoutBox>();
    Flow flow;
    L.block(*box, root, *rs, viewport_width, viewport_height > 0 ? viewport_height : kNaN, 0, flow, true, false, false);
    flow.resolve();
    return box;
}

} // namespace veyra::css
