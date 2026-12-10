/* See scroll_source.h */
#include "scroll_source.h"

#include "../properties/properties.gen.h"
#include "../values/keywords.gen.h"

#include <algorithm>

namespace veyra::css {

namespace {

bool scrolls(const ComputedStyle &s)
{
    auto clips = [](const Value &v) { return v.kind == ValueKind::Keyword && v.id != ValueId::Visible && v.id != ValueId::Clip; };
    return clips(s.get(PropertyId::OverflowX)) || clips(s.get(PropertyId::OverflowY));
}

/* the far edges of everything inside b (margin boxes, lines, inline-blocks) */
void extent(const LayoutBox &b, double &right, double &bottom)
{
    for (const auto &c : b.children) {
        Rect m = c->margin_box();
        right = std::max(right, m.right());
        bottom = std::max(bottom, m.bottom());
        if (!c->style || !scrolls(*c->style)) extent(*c, right, bottom);
    }
    for (const LineBox &l : b.lines) {
        right = std::max(right, l.rect.right());
        bottom = std::max(bottom, l.rect.bottom());
    }
    for (const auto &a : b.atoms) {
        Rect m = a->margin_box();
        right = std::max(right, m.right());
        bottom = std::max(bottom, m.bottom());
    }
}

} // namespace

LayoutScrollSource::LayoutScrollSource(const LayoutBox &root, double vw, double vh) : vw_(vw), vh_(vh)
{
    index(root);
    const LayoutBox *r = &root;
    while (!r->node && !r->children.empty()) r = r->children.front().get();
    root_ = r->node;
    Port p;
    p.w = vw;
    p.h = vh;
    double right = root.border.right(), bottom = root.border.bottom();
    extent(root, right, bottom);
    p.max_x = std::max(0.0, right - vw);
    p.max_y = std::max(0.0, bottom - vh);
    if (root_) ports_[root_] = p;
}

void LayoutScrollSource::index(const LayoutBox &b)
{
    if (b.node && !b.anonymous) {
        boxes_.emplace(b.node, &b);
        if (b.style && scrolls(*b.style) && !ports_.count(b.node)) {
            Port p;
            p.x = b.border.x + b.border_width.left;
            p.y = b.border.y + b.border_width.top;
            p.w = std::max(0.0, b.border.w - b.border_width.horizontal());
            p.h = std::max(0.0, b.border.h - b.border_width.vertical());
            double right = p.x + p.w, bottom = p.y + p.h;
            extent(b, right, bottom);
            right += b.padding.right;
            bottom += b.padding.bottom;
            p.max_x = std::max(0.0, right - (p.x + p.w));
            p.max_y = std::max(0.0, bottom - (p.y + p.h));
            ports_[b.node] = p;
        }
    }
    for (const auto &c : b.children) index(*c);
    for (const auto &a : b.atoms) index(*a);
}

bool LayoutScrollSource::port_of(ElementHandle e, Port *&out) const
{
    auto it = ports_.find(e);
    if (it == ports_.end()) return false;
    out = &it->second;
    return true;
}

void LayoutScrollSource::scroll_to(ElementHandle e, double x, double y)
{
    Port *p;
    if (!port_of(e, p)) return;
    p->sx = std::clamp(x, 0.0, p->max_x);
    p->sy = std::clamp(y, 0.0, p->max_y);
}

bool LayoutScrollSource::scroller(ElementHandle e, ScrollerGeometry &out) const
{
    Port *p;
    if (!port_of(e, p)) return false;
    out.scroll_x = p->sx; out.scroll_y = p->sy;
    out.max_x = p->max_x; out.max_y = p->max_y;
    out.client_w = p->w; out.client_h = p->h;
    return true;
}

bool LayoutScrollSource::box_in(ElementHandle subject, ElementHandle scroller, TimelineBox &out) const
{
    auto b = boxes_.find(subject);
    Port *p;
    if (b == boxes_.end() || !port_of(scroller, p)) return false;
    out.x = b->second->border.x - p->x;
    out.y = b->second->border.y - p->y;
    out.w = b->second->border.w;
    out.h = b->second->border.h;
    return true;
}

} // namespace veyra::css
