/* See timeline.h */
#include "timeline.h"

#include "../properties/properties.gen.h"
#include "../values/keywords.gen.h"

#include <algorithm>
#include <cmath>

namespace veyra::css {

using P = PropertyId;
using V = ValueId;

namespace {

bool is_kw(const Value &v, V id) { return v.kind == ValueKind::Keyword && v.id == id; }

const Value &item(const Value &list, size_t i)
{
    if (list.kind != ValueKind::CommaList) return list;
    if (list.items.empty()) return list;
    return list.items[std::min(i, list.items.size() - 1)];
}

/* the index of name in a [ none | <dashed-ident> ]# list, or -1 */
int name_index(const Value &list, const std::string &name)
{
    auto match = [&](const Value &v) { return v.kind == ValueKind::CustomIdent && v.text == name; };
    if (list.kind != ValueKind::CommaList) return match(list) ? 0 : -1;
    for (size_t i = 0; i < list.items.size(); i++)
        if (match(list.items[i])) return int(i);
    return -1;
}

bool scrolls(const ComputedStyle &s)
{
    auto clips = [](const Value &v) { return v.kind == ValueKind::Keyword && v.id != V::Visible && v.id != V::Clip; };
    return clips(s.get(P::OverflowX)) || clips(s.get(P::OverflowY));
}

/* the nearest ancestor of e that is a scroll container, else the root */
ElementHandle nearest_scroller(const TimelineContext &cx, ElementHandle e)
{
    ElementHandle last = e;
    for (ElementHandle a = cx.dom->parent(e); a; a = cx.dom->parent(a)) {
        last = a;
        const ComputedStyle *s = cx.style(a);
        if (s && scrolls(*s)) return a;
    }
    return last;
}

ElementHandle root_of(const TimelineContext &cx, ElementHandle e)
{
    ElementHandle r = e;
    for (ElementHandle a = cx.dom->parent(e); a; a = cx.dom->parent(a)) r = a;
    return r;
}

/* block / inline / x / y to "is it the vertical axis?" for the scroller's writing mode */
bool vertical_axis(const Value &axis, const ComputedStyle *scroller_style)
{
    bool vertical_writing = false;
    if (scroller_style) {
        const Value &wm = scroller_style->get(P::WritingMode);
        vertical_writing = wm.kind == ValueKind::Keyword && wm.id != V::HorizontalTb;
    }
    if (is_kw(axis, V::X)) return false;
    if (is_kw(axis, V::Y)) return true;
    if (is_kw(axis, V::Inline)) return vertical_writing;
    return !vertical_writing; /* block, the default */
}

double length_px(const Value &v, double percent_of)
{
    if (v.kind != ValueKind::Numeric) return 0;
    if (v.unit == Unit::Percentage) return v.number / 100 * percent_of;
    return v.number;
}

struct Resolved {
    bool view = false;
    ElementHandle scroller = nullptr, subject = nullptr;
    Value axis = Value::keyword(V::Block);
    Value inset = Value::keyword(V::Auto);
};

/* does a (with style s) declare a scroll or view timeline of this name? Fills r with it. */
bool declares(const TimelineContext &cx, ElementHandle a, const ComputedStyle &s, const std::string &name, Resolved &r)
{
    int k = name_index(s.get(P::ScrollTimelineName), name);
    if (k >= 0) {
        r.scroller = a;
        r.axis = item(s.get(P::ScrollTimelineAxis), size_t(k));
        return true;
    }
    k = name_index(s.get(P::ViewTimelineName), name);
    if (k >= 0) {
        r.view = true;
        r.subject = a;
        r.scroller = nearest_scroller(cx, a);
        r.axis = item(s.get(P::ViewTimelineAxis), size_t(k));
        r.inset = item(s.get(P::ViewTimelineInset), size_t(k));
        return true;
    }
    return false;
}

/* timeline-scope / trigger-scope: none | all | <dashed-ident>#: does it take this name to the element's subtree? */
bool scopes(const ComputedStyle &s, const std::string &name, P scope = P::TimelineScope)
{
    const Value &v = s.get(scope);
    if (is_kw(v, V::All)) return true;
    return name_index(v, name) >= 0;
}

/* the descendants of a that declare the name (decl says whether one does): how many, and the first. A subtree
   whose root scopes the name itself keeps its declarations to itself. */
void find_declarers(const TimelineContext &cx, ElementHandle a, const std::string &name, P scope,
                    const std::function<bool(ElementHandle, const ComputedStyle &)> &decl, ElementHandle &found, int &count)
{
    for (ElementHandle c = cx.dom->first_child(a); c && count < 2; c = cx.dom->next_sibling(c)) {
        const ComputedStyle *s = cx.style(c);
        if (!s) continue;
        if (decl(c, *s)) {
            if (!count) found = c;
            count++;
        }
        if (!scopes(*s, name, scope)) find_declarers(cx, c, name, scope, decl, found, count);
    }
}

/* the element whose declaration of a name e sees: e or an ancestor declaring it, or the one descendant of an
   ancestor that scopes the name; null if none (or several under the scope) */
ElementHandle find_declaration(const TimelineContext &cx, ElementHandle e, const std::string &name, P scope,
                               const std::function<bool(ElementHandle, const ComputedStyle &)> &decl)
{
    for (ElementHandle a = e; a; a = cx.dom->parent(a)) {
        const ComputedStyle *s = cx.style(a);
        if (!s) continue;
        if (decl(a, *s)) return a;
        if (scopes(*s, name, scope)) {
            ElementHandle found = nullptr;
            int count = 0;
            find_declarers(cx, a, name, scope, decl, found, count);
            return count == 1 ? found : nullptr;
        }
    }
    return nullptr;
}

bool resolve(const TimelineContext &cx, ElementHandle e, const Value &tl, Resolved &r)
{
    if (tl.kind == ValueKind::Function && (tl.id == V::Scroll || tl.id == V::View)) {
        /* the arguments: one, or several in one space-separated list (an axis keyword first); a view()
           inset alone may itself be a two-value list, which starts with auto or a length */
        auto axis_kw = [](const Value &v) {
            return v.kind == ValueKind::Keyword && (v.id == V::Block || v.id == V::Inline || v.id == V::X || v.id == V::Y);
        };
        std::vector<const Value *> args;
        if (tl.items.size() == 1 && tl.items[0].kind == ValueKind::List &&
            (tl.id == V::Scroll || (!tl.items[0].items.empty() && axis_kw(tl.items[0].items[0]))))
            for (const Value &b : tl.items[0].items) args.push_back(&b);
        else
            for (const Value &b : tl.items) args.push_back(&b);
        if (tl.id == V::Scroll) {
            ElementHandle sc = nearest_scroller(cx, e);
            for (const Value *a : args) {
                if (is_kw(*a, V::Self)) sc = e;
                else if (is_kw(*a, V::Root)) sc = root_of(cx, e);
                else if (is_kw(*a, V::Nearest)) sc = nearest_scroller(cx, e);
                else r.axis = *a;
            }
            r.scroller = sc;
            return true;
        }
        r.view = true;
        r.subject = e;
        r.scroller = nearest_scroller(cx, e);
        for (const Value *a : args) {
            if (axis_kw(*a)) r.axis = *a;
            else r.inset = *a;
        }
        return true;
    }
    if (tl.kind != ValueKind::CustomIdent) return false;
    /* a named timeline: declared on e or an ancestor, or by a descendant of an ancestor whose timeline-scope
       names it (exactly one such descendant; none or several leave the timeline inactive) */
    auto decl = [&](ElementHandle a, const ComputedStyle &s) {
        Resolved probe;
        return declares(cx, a, s, tl.text, probe);
    };
    ElementHandle d = find_declaration(cx, e, tl.text, P::TimelineScope, decl);
    const ComputedStyle *ds = d ? cx.style(d) : nullptr;
    return ds && declares(cx, d, *ds, tl.text, r);
}

} // namespace

bool trigger_active(const TimelineContext &cx, ElementHandle e, const std::string &name, bool was_active, bool &active)
{
    active = false;
    if (!cx.dom || !cx.style) return false;
    auto decl = [&](ElementHandle, const ComputedStyle &s) { return name_index(s.get(P::TimelineTriggerName), name) >= 0; };
    ElementHandle d = find_declaration(cx, e, name, P::TriggerScope, decl);
    const ComputedStyle *ds = d ? cx.style(d) : nullptr;
    if (!ds) return false;
    size_t k = size_t(name_index(ds->get(P::TimelineTriggerName), name));
    const Value &source = item(ds->get(P::TimelineTriggerSource), k);
    if (is_kw(source, V::None)) return true;   /* never activates */
    if (!scroll_driven(source)) { active = true; return true; } /* auto: the document timeline, always running */
    const Value &a0 = item(ds->get(P::TimelineTriggerActivationRangeStart), k), &a1 = item(ds->get(P::TimelineTriggerActivationRangeEnd), k);
    const Value *b0 = &item(ds->get(P::TimelineTriggerActiveRangeStart), k), *b1 = &item(ds->get(P::TimelineTriggerActiveRangeEnd), k);
    if (is_kw(*b0, V::Auto)) b0 = &a0;
    if (is_kw(*b1, V::Auto)) b1 = &a1;
    auto inside = [&](const Value &r0, const Value &r1) {
        double p;
        return timeline_progress(cx, d, source, r0, r1, p) && p >= -1e-9 && p <= 1 + 1e-9;
    };
    /* it activates inside the activation range and stays active until it leaves the active range */
    active = inside(a0, a1) || (was_active && inside(*b0, *b1));
    return true;
}

bool scroll_driven(const Value &timeline)
{
    return is_kw(timeline, V::None) || timeline.kind == ValueKind::CustomIdent ||
           (timeline.kind == ValueKind::Function && (timeline.id == V::Scroll || timeline.id == V::View));
}

bool timeline_progress(const TimelineContext &cx, ElementHandle e, const Value &timeline, const Value &range_start,
                       const Value &range_end, double &progress)
{
    if (!cx.dom || !cx.source || !cx.style) return false;
    Resolved r;
    if (!resolve(cx, e, timeline, r) || !r.scroller) return false;
    ScrollerGeometry g;
    if (!cx.source->scroller(r.scroller, g)) return false;
    bool vert = vertical_axis(r.axis, cx.style(r.scroller));
    double offset = vert ? g.scroll_y : g.scroll_x, max = vert ? g.max_y : g.max_x, port = vert ? g.client_h : g.client_w;

    /* the named ranges, in scroll offsets: [start, end] */
    double cover0 = 0, cover1 = max, contain0 = 0, contain1 = max, cross_in0 = 0, cross_in1 = max, cross_out0 = 0, cross_out1 = max;
    if (r.view) {
        TimelineBox b;
        if (!cx.source->box_in(r.subject, r.scroller, b)) return false;
        double pos = vert ? b.y : b.x, size = vert ? b.h : b.w;
        /* an auto inset is the scroller's scroll-padding on that side (scroll-animations-1 4.2.2) */
        const ComputedStyle *ss = cx.style(r.scroller);
        auto side = [&](const Value &v, bool start) {
            if (!is_kw(v, V::Auto)) return length_px(v, port);
            if (!ss) return 0.0;
            return length_px(ss->get(vert ? (start ? P::ScrollPaddingTop : P::ScrollPaddingBottom)
                                          : (start ? P::ScrollPaddingLeft : P::ScrollPaddingRight)), port);
        };
        double in_start = 0, in_end = 0;
        if (r.inset.kind == ValueKind::List && r.inset.items.size() == 2) {
            in_start = side(r.inset.items[0], true);
            in_end = side(r.inset.items[1], false);
        } else {
            in_start = side(r.inset, true);
            in_end = side(r.inset, false);
        }
        /* the subject's leading edge reaching the scrollport's end edge, ..., its trailing edge leaving
           the start edge */
        cover0 = pos - port + in_end;
        cover1 = pos + size - in_start;
        double a = pos + size - port + in_end, b2 = pos - in_start;
        contain0 = std::min(a, b2);
        contain1 = std::max(a, b2);
        cross_in0 = pos - port + in_end;
        cross_in1 = pos + size - port + in_end;
        cross_out0 = pos - in_start;
        cross_out1 = pos + size - in_start;
    }
    auto range_of = [&](V name, double &a, double &b) {
        switch (name) {
        case V::Contain: a = contain0; b = contain1; return;
        case V::Entry: a = cover0; b = contain0; return;
        case V::Exit: a = contain1; b = cover1; return;
        case V::EntryCrossing: a = cross_in0; b = cross_in1; return;
        case V::ExitCrossing: a = cross_out0; b = cross_out1; return;
        default: a = cover0; b = cover1; return; /* cover, and a scroll timeline's whole range */
        }
    };
    auto at = [&](const Value &v, bool end) {
        double a, b;
        if (is_kw(v, V::Normal) || is_kw(v, V::Auto)) { range_of(V::Cover, a, b); return end ? b : a; }
        if (v.kind == ValueKind::Keyword) { range_of(r.view ? v.id : V::Cover, a, b); return end ? b : a; }
        if (v.kind == ValueKind::List && v.items.size() == 2 && v.items[0].kind == ValueKind::Keyword) {
            range_of(r.view ? v.items[0].id : V::Cover, a, b);
            return a + length_px(v.items[1], b - a);
        }
        range_of(V::Cover, a, b);
        return a + length_px(v, b - a);
    };
    double s0 = at(range_start, false), s1 = at(range_end, true);
    if (!(s1 - s0 > 1e-9)) return false;
    progress = (offset - s0) / (s1 - s0);
    return true;
}

} // namespace veyra::css
