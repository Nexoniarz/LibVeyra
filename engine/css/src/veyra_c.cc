/* See include/veyra/veyra_c.h */
#include "../include/veyra/veyra_c.h"

#include "../include/veyra/veyra.h"
#include "paint/color.h"
#include "paint/display_list.h"

#include <deque>

#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

struct CDom final : veyra::MatchDom {
    veyra_dom d;
    mutable std::string tmp_class;
    veyra::ElementHandle parent(veyra::ElementHandle e) const override { return d.parent ? d.parent(d.user, e) : nullptr; }
    veyra::ElementHandle previous_sibling(veyra::ElementHandle e) const override { return d.prev_sibling ? d.prev_sibling(d.user, e) : nullptr; }
    veyra::ElementHandle next_sibling(veyra::ElementHandle e) const override { return d.next_sibling ? d.next_sibling(d.user, e) : nullptr; }
    veyra::ElementHandle first_child(veyra::ElementHandle e) const override { return d.first_child ? d.first_child(d.user, e) : nullptr; }
    std::string_view local_name(veyra::ElementHandle e) const override { const char *s = d.tag ? d.tag(d.user, e) : nullptr; return s ? s : ""; }
    std::string_view id(veyra::ElementHandle e) const override { const char *s = d.id ? d.id(d.user, e) : nullptr; return s ? s : ""; }
    void for_each_class(veyra::ElementHandle e, const std::function<void(std::string_view)> &fn) const override
    {
        const char *s = d.classes ? d.classes(d.user, e) : nullptr;
        if (!s) return;
        std::string_view v = s;
        size_t i = 0;
        while (i < v.size()) {
            while (i < v.size() && v[i] == ' ') i++;
            size_t st = i;
            while (i < v.size() && v[i] != ' ') i++;
            if (i > st) fn(v.substr(st, i - st));
        }
    }
    bool has_class(veyra::ElementHandle e, std::string_view name) const override
    {
        bool found = false;
        for_each_class(e, [&](std::string_view c) { if (c == name) found = true; });
        return found;
    }
    bool attribute(veyra::ElementHandle e, std::string_view name, std::string_view &value) const override
    {
        if (!d.attribute) return false;
        std::string n(name);
        const char *s = d.attribute(d.user, e, n.c_str());
        if (!s) return false;
        value = s;
        return true;
    }
    bool has_content(veyra::ElementHandle e) const override { return d.has_content ? d.has_content(d.user, e) != 0 : true; }
    uint32_t states(veyra::ElementHandle e) const override { return d.states ? d.states(d.user, e) : 0; }
};

} // namespace

namespace {

/* the C host's tree and fonts as a LayoutHost; element queries go to the engine's veyra_dom */
struct CLayoutHost final : veyra::css::LayoutHost {
    const CDom &dom;
    veyra_layout_host h;
    mutable std::unordered_map<const veyra::ComputedStyle *, std::pair<std::string, veyra_font>> fonts;
    CLayoutHost(const CDom &d, const veyra_layout_host &host) : dom(d), h(host) {}

    const veyra_font &font(const veyra::ComputedStyle &s) const
    {
        auto it = fonts.find(&s);
        if (it != fonts.end()) return it->second.second;
        auto &slot = fonts[&s];
        slot.first = veyra::css::serialize(s.get(veyra::css::PropertyId::FontFamily));
        veyra_font &f = slot.second;
        f.family = slot.first.c_str();
        f.size = s.font_px();
        const veyra::css::Value &w = s.get(veyra::css::PropertyId::FontWeight);
        f.weight = w.kind == veyra::css::ValueKind::Numeric ? w.number : 400;
        const veyra::css::Value &st = s.get(veyra::css::PropertyId::FontStyle);
        f.italic = !(st.kind == veyra::css::ValueKind::Keyword && st.id == veyra::css::ValueId::Normal);
        double ls = 0;
        veyra::css::resolve_length(s.get(veyra::css::PropertyId::LetterSpacing), 0, ls);
        f.letter_spacing = ls;
        return f;
    }

    veyra::ElementHandle parent(veyra::ElementHandle e) const override { return dom.parent(e); }
    veyra::ElementHandle previous_sibling(veyra::ElementHandle e) const override { return dom.previous_sibling(e); }
    veyra::ElementHandle next_sibling(veyra::ElementHandle e) const override { return dom.next_sibling(e); }
    veyra::ElementHandle first_child(veyra::ElementHandle e) const override { return dom.first_child(e); }
    std::string_view local_name(veyra::ElementHandle e) const override { return dom.local_name(e); }
    std::string_view id(veyra::ElementHandle e) const override { return dom.id(e); }
    void for_each_class(veyra::ElementHandle e, const std::function<void(std::string_view)> &fn) const override { dom.for_each_class(e, fn); }
    bool has_class(veyra::ElementHandle e, std::string_view name) const override { return dom.has_class(e, name); }
    bool attribute(veyra::ElementHandle e, std::string_view name, std::string_view &value) const override { return dom.attribute(e, name, value); }
    bool has_content(veyra::ElementHandle e) const override { return dom.has_content(e); }
    uint32_t states(veyra::ElementHandle e) const override { return dom.states(e); }

    veyra::ElementHandle first_node(veyra::ElementHandle p) const override { return h.first_node ? h.first_node(h.user, p) : nullptr; }
    veyra::ElementHandle next_node(veyra::ElementHandle n) const override { return h.next_node ? h.next_node(h.user, n) : nullptr; }
    bool is_text(veyra::ElementHandle n) const override { return h.is_text && h.is_text(h.user, n) != 0; }
    std::string_view text(veyra::ElementHandle n) const override
    {
        size_t len = 0;
        const char *t = h.text ? h.text(h.user, n, &len) : nullptr;
        return t ? std::string_view(t, len) : std::string_view();
    }
    double measure_text(std::string_view t, const veyra::ComputedStyle &s) const override
    {
        return h.measure_text ? h.measure_text(h.user, t.data(), t.size(), &font(s)) : double(t.size()) * s.font_px() * 0.5;
    }
    veyra::css::FontMetrics metrics(const veyra::ComputedStyle &s) const override
    {
        if (!h.metrics) return LayoutHost::metrics(s);
        veyra::css::FontMetrics m;
        h.metrics(h.user, &font(s), &m.ascent, &m.descent);
        return m;
    }
    bool replaced_size(veyra::ElementHandle e, veyra::css::ReplacedInfo &info) const override
    {
        if (!h.replaced_size) return false;
        double w = -1, hh = -1, ratio = 0;
        if (!h.replaced_size(h.user, e, &w, &hh, &ratio)) return false;
        info.has_width = w >= 0; info.width = w >= 0 ? w : 0;
        info.has_height = hh >= 0; info.height = hh >= 0 ? hh : 0;
        info.ratio = ratio;
        return true;
    }
    bool image_size(std::string_view url, veyra::css::ReplacedInfo &info) const override
    {
        if (!h.image_size) return false;
        std::string u(url);
        double w = 0, hh = 0;
        if (!h.image_size(h.user, u.c_str(), &w, &hh)) return false;
        info.width = w; info.height = hh; info.has_width = info.has_height = true;
        return true;
    }
    bool image_alpha(std::string_view url, int &w, int &hh, std::vector<uint8_t> &alpha) const override
    {
        if (!h.image_alpha) return false;
        std::string u(url);
        const uint8_t *a = nullptr;
        if (!h.image_alpha(h.user, u.c_str(), &w, &hh, &a) || !a || w <= 0 || hh <= 0) return false;
        alpha.assign(a, a + size_t(w) * size_t(hh));
        return true;
    }
};

} // namespace

struct veyra_layout {
    veyra_engine *engine = nullptr;
    std::unique_ptr<CLayoutHost> host;
    std::unique_ptr<veyra::css::LayoutBox> root;
    veyra::css::PagedLayout paged;
    bool is_paged = false;
    bool dirty = true;
    veyra::css::DisplayList list;
    std::vector<veyra_paint_item> items;
    /* what the C items point to */
    std::deque<veyra_gradient> gradients;
    std::deque<veyra_shape> shapes;
    std::deque<veyra_border_image> border_images;
    std::deque<std::vector<veyra_filter>> filters;
    std::deque<std::vector<double>> doubles;
    std::deque<std::vector<uint32_t>> colors;
    std::unordered_map<const void *, const veyra::css::LayoutBox *> boxes;
    bool boxes_ready = false;
};

struct veyra_engine {
    CDom dom;
    veyra::Engine engine;
    std::vector<veyra::css::AnimationEvent> events; /* taken, not yet handed out */
    size_t next_event = 0;
    std::string event_name;
    explicit veyra_engine(const veyra_dom &d) : dom(), engine(dom) { dom.d = d; }
};

extern "C" {

veyra_engine *veyra_new(const veyra_dom *dom) { return dom ? new (std::nothrow) veyra_engine(*dom) : nullptr; }
void veyra_free(veyra_engine *v) { delete v; }

int veyra_add_stylesheet(veyra_engine *v, const char *css, size_t len)
{
    if (!v || !css) return 0;
    v->engine.add_stylesheet(len ? std::string(css, len) : std::string(css));
    return 1;
}
void veyra_clear_stylesheets(veyra_engine *v) { if (v) v->engine.clear_stylesheets(); }
void veyra_set_viewport(veyra_engine *v, double w, double h) { if (v) v->engine.set_viewport(w, h); }
void veyra_set_dark_mode(veyra_engine *v, int dark) { if (v) v->engine.set_dark_mode(dark != 0); }
void veyra_set_reduced_motion(veyra_engine *v, int reduced) { if (v) v->engine.set_reduced_motion(reduced != 0); }
void veyra_set_user_agent_sheet(veyra_engine *v, int on) { if (v) v->engine.set_user_agent_sheet(on != 0); }
void veyra_set_default_font_size(veyra_engine *v, double px) { if (v) v->engine.set_default_font_size(px); }
void veyra_forget(veyra_engine *v, const void *el) { if (v && el) v->engine.forget(el); }
int veyra_is_declared(const veyra_engine *v, const void *el, const char *property)
{
    return v && el && property && v->engine.declared(el, property);
}
void veyra_restyle(veyra_engine *v, const void *root) { if (v && root) v->engine.restyle(root); }
void veyra_restyle_subtree(veyra_engine *v, const void *el) { if (v && el) v->engine.restyle_subtree(el); }
void veyra_set_time(veyra_engine *v, double ms) { if (v) v->engine.set_time(ms); }
int veyra_animating(const veyra_engine *v) { return v && v->engine.animating(); }
int veyra_element_animating(const veyra_engine *v, const void *el) { return v && el && v->engine.animating(el); }

int veyra_next_event(veyra_engine *v, veyra_event *out)
{
    if (!v || !out) return 0;
    if (v->next_event >= v->events.size()) {
        v->events = v->engine.take_animation_events();
        v->next_event = 0;
        if (v->events.empty()) return 0;
    }
    const veyra::css::AnimationEvent &e = v->events[v->next_event++];
    v->event_name = e.name;
    out->type = int(e.type);
    out->element = e.element;
    out->name = v->event_name.c_str();
    out->elapsed = e.elapsed;
    return 1;
}

static const veyra::ComputedStyle *style_of(const veyra_engine *v, const void *el) { return v && el ? v->engine.style(el) : nullptr; }

int veyra_get_number(const veyra_engine *v, const void *el, const char *property, double *out)
{
    const veyra::ComputedStyle *s = style_of(v, el);
    if (!s || !property || !out) return 0;
    veyra::css::PropertyId id = veyra::css::property_by_name(property);
    if (id == veyra::css::PropertyId::Invalid) return 0;
    const veyra::css::Value &val = s->get(id);
    const veyra::css::Value *n = &val;
    /* a corner radius or the like is a pair of numbers: the first stands for it */
    while ((n->kind == veyra::css::ValueKind::Pair || n->kind == veyra::css::ValueKind::List) && !n->items.empty()) n = &n->items[0];
    if (n->kind != veyra::css::ValueKind::Numeric) return 0;
    *out = n->number;
    return 1;
}

int veyra_get_color(const veyra_engine *v, const void *el, const char *property, uint32_t *rgba)
{
    const veyra::ComputedStyle *s = style_of(v, el);
    if (!s || !property || !rgba) return 0;
    veyra::css::PropertyId id = veyra::css::property_by_name(property);
    if (id == veyra::css::PropertyId::Invalid) return 0;
    veyra::css::Rgba cur { 0, 0, 0, 255 };
    veyra::css::to_rgba(s->get(veyra::css::PropertyId::Color), cur, cur);
    veyra::css::Rgba c;
    if (!veyra::css::to_rgba(s->get(id), cur, c)) return 0;
    *rgba = (uint32_t(c.r) << 24) | (uint32_t(c.g) << 16) | (uint32_t(c.b) << 8) | c.a;
    return 1;
}

size_t veyra_get_text(const veyra_engine *v, const void *el, const char *property, char *buf, size_t cap)
{
    if (!v || !el || !property) return 0;
    std::string t = v->engine.computed(el, property);
    if (buf && cap) {
        size_t n = t.size() < cap - 1 ? t.size() : cap - 1;
        std::memcpy(buf, t.data(), n);
        buf[n] = 0;
    }
    return t.size();
}

int veyra_is_keyword(const veyra_engine *v, const void *el, const char *property, const char *keyword)
{
    if (!v || !el || !property || !keyword) return 0;
    return v->engine.computed(el, property) == keyword;
}

size_t veyra_resources(const veyra_engine *v, char *buf, size_t cap)
{
    if (!v) return 0;
    std::string out;
    for (const auto &i : v->engine.imports()) out += "import\t" + i.url + "\n";
    for (const auto &f : v->engine.font_faces()) {
        out += "face-family\t" + f.family + "\n";
        for (const auto &s : f.sources) out += std::string("face-src\t") + (s.local ? "local:" : "") + s.location + "\n";
    }
    if (buf && cap) {
        size_t n = out.size() < cap - 1 ? out.size() : cap - 1;
        std::memcpy(buf, out.data(), n);
        buf[n] = 0;
    }
    return out.size();
}

} // extern "C"

/* ---- layout and painting ---- */

static_assert(int(veyra::css::PaintItem::Kind::FillRect) == VEYRA_PAINT_FILL_RECT, "paint kinds");
static_assert(int(veyra::css::PaintItem::Kind::Text) == VEYRA_PAINT_TEXT, "paint kinds");
static_assert(int(veyra::css::PaintItem::Kind::PushShapeClip) == VEYRA_PAINT_PUSH_SHAPE_CLIP, "paint kinds");
static_assert(int(veyra::css::PaintItem::Kind::Replaced) == VEYRA_PAINT_REPLACED, "paint kinds");
static_assert(int(veyra::css::LineStyle::Outset) == VEYRA_LINE_OUTSET, "line styles");
static_assert(int(veyra::css::FilterOp::Kind::Url) == VEYRA_FILTER_URL, "filter kinds");

namespace {

uint32_t pack(const veyra::css::Rgba &c) { return uint32_t(c.r) << 24 | uint32_t(c.g) << 16 | uint32_t(c.b) << 8 | c.a; }

veyra_rect rect_of(const veyra::css::Rect &r) { return { r.x, r.y, r.w, r.h }; }

veyra_radii radii_of(const veyra::css::CornerRadii &r)
{
    return { r.tl_x, r.tl_y, r.tr_x, r.tr_y, r.br_x, r.br_y, r.bl_x, r.bl_y };
}

void convert(veyra_layout &l)
{
    using namespace veyra::css;
    l.items.clear();
    l.gradients.clear(); l.shapes.clear(); l.border_images.clear(); l.filters.clear(); l.doubles.clear(); l.colors.clear();
    l.items.reserve(l.list.items.size());
    for (const PaintItem &p : l.list.items) {
        veyra_paint_item c;
        std::memset(&c, 0, sizeof c);
        c.kind = int(p.kind);
        c.rect = rect_of(p.rect);
        c.radii = radii_of(p.radii);
        c.color = pack(p.color);
        for (int i = 0; i < 4; i++) { c.widths[i] = p.widths[i]; c.colors[i] = pack(p.colors[i]); c.styles[i] = int(p.styles[i]); }
        c.shadow_dx = p.shadow_dx; c.shadow_dy = p.shadow_dy; c.shadow_blur = p.shadow_blur; c.shadow_spread = p.shadow_spread;
        c.inset = p.inset;
        if (p.kind == PaintItem::Kind::MaskLayer) c.mode = p.text.c_str();
        else if (!p.text.empty()) { c.text = p.text.c_str(); c.text_len = p.text.size(); }
        c.baseline = p.baseline;
        c.vertical = p.vertical; c.upright = p.upright; c.combine = p.combine; c.ccw = p.ccw;
        if (p.style && p.kind == PaintItem::Kind::Text) c.font = l.host->font(*p.style);
        c.element = p.node;
        c.line_style = int(p.line_style);
        c.opacity = p.opacity;
        for (int i = 0; i < 16; i++) c.matrix[i] = p.matrix.m[i];
        if (!p.blend.empty()) c.blend = p.blend.c_str();
        if (!p.url.empty()) c.url = p.url.c_str();
        c.tile = rect_of(p.tile);
        c.repeat_x = p.repeat_x == PaintItem::Repeat::Tile; c.repeat_y = p.repeat_y == PaintItem::Repeat::Tile;
        c.gap_x = p.gap_x; c.gap_y = p.gap_y;
        if (p.filters && !p.filters->empty()) {
            std::vector<veyra_filter> &fs = l.filters.emplace_back();
            for (const FilterOp &f : *p.filters)
                fs.push_back({ int(f.kind), f.amount, f.dx, f.dy, f.blur, pack(f.color), f.url.empty() ? nullptr : f.url.c_str() });
            c.filters = fs.data();
            c.filter_count = fs.size();
        }
        if (p.shape) {
            veyra_shape &sh = l.shapes.emplace_back();
            std::memset(&sh, 0, sizeof sh);
            sh.kind = int(p.shape->kind);
            sh.rect = rect_of(p.shape->rect);
            sh.radii = radii_of(p.shape->radii);
            sh.cx = p.shape->cx; sh.cy = p.shape->cy; sh.rx = p.shape->rx; sh.ry = p.shape->ry;
            std::vector<double> &pts = l.doubles.emplace_back();
            for (auto [x, y] : p.shape->points) { pts.push_back(x); pts.push_back(y); }
            sh.points = pts.data();
            sh.point_count = p.shape->points.size();
            sh.evenodd = p.shape->evenodd;
            c.shape = &sh;
        }
        if (p.gradient) {
            const ResolvedGradient &g = *p.gradient;
            veyra_gradient &cg = l.gradients.emplace_back();
            cg.kind = int(g.kind); cg.repeating = g.repeating;
            cg.x0 = g.x0; cg.y0 = g.y0; cg.x1 = g.x1; cg.y1 = g.y1;
            cg.cx = g.cx; cg.cy = g.cy; cg.rx = g.rx; cg.ry = g.ry; cg.from_deg = g.from_deg;
            std::vector<double> &ts = l.doubles.emplace_back();
            std::vector<uint32_t> &cs = l.colors.emplace_back();
            for (const GradientStop &st : g.stops) { ts.push_back(st.t); cs.push_back(pack(st.color)); }
            cg.stop_count = ts.size(); cg.stop_t = ts.data(); cg.stop_color = cs.data();
            c.gradient = &cg;
        }
        if (p.border_image) {
            const BorderImageData &b = *p.border_image;
            veyra_border_image &cb = l.border_images.emplace_back();
            for (int i = 0; i < 4; i++) {
                cb.slice[i] = b.slice[i]; cb.slice_percent[i] = b.slice_percent[i];
                cb.width[i] = b.width[i]; cb.outset[i] = b.outset[i];
            }
            cb.fill = b.fill;
            cb.repeat_x = b.repeat_x.c_str(); cb.repeat_y = b.repeat_y.c_str();
            c.border_image = &cb;
        }
        l.items.push_back(c);
    }
}

void rebuild(veyra_layout &l)
{
    using namespace veyra::css;
    const CLayoutHost *host = l.host.get();
    ImageSizer sizer = [host](const std::string &url, double &w, double &h) {
        ReplacedInfo info;
        if (!host->image_size(url, info)) return false;
        w = info.width; h = info.height;
        return true;
    };
    l.list = DisplayList();
    if (l.is_paged) {
        for (const Page &pg : l.paged.pages)
            if (pg.box) {
                DisplayList d = build_display_list(*pg.box, sizer);
                for (PaintItem &i : d.items) l.list.items.push_back(std::move(i));
            }
        if (l.paged.root) {
            DisplayList d = build_display_list(*l.paged.root, sizer);
            for (PaintItem &i : d.items) l.list.items.push_back(std::move(i));
        }
    } else if (l.root) {
        l.list = build_display_list(*l.root, sizer);
    }
    convert(l);
    l.dirty = false;
}

const veyra::css::LayoutBox *root_of(const veyra_layout &l) { return l.is_paged ? l.paged.root.get() : l.root.get(); }

} // namespace

extern "C" {

veyra_layout *veyra_layout_document(veyra_engine *v, const veyra_layout_host *host, const void *root, double width, double height)
{
    if (!v || !host || !root) return nullptr;
    auto l = std::make_unique<veyra_layout>();
    l->engine = v;
    l->host = std::make_unique<CLayoutHost>(v->dom, *host);
    l->root = v->engine.layout(*l->host, root, width, height);
    if (!l->root) return nullptr;
    return l.release();
}

veyra_layout *veyra_layout_pages(veyra_engine *v, const veyra_layout_host *host, const void *root, double page_width,
                                 double page_height, double gap)
{
    if (!v || !host || !root) return nullptr;
    auto l = std::make_unique<veyra_layout>();
    l->engine = v;
    l->host = std::make_unique<CLayoutHost>(v->dom, *host);
    veyra::css::PageOptions o;
    if (page_width > 0) o.width = page_width;
    if (page_height > 0) o.height = page_height;
    o.gap = gap;
    l->paged = v->engine.layout_pages(*l->host, root, o);
    l->is_paged = true;
    if (!l->paged.root) return nullptr;
    return l.release();
}

void veyra_layout_free(veyra_layout *l) { delete l; }

int veyra_layout_box(veyra_layout *l, const void *el, veyra_rect *border, veyra_rect *content)
{
    if (!l || !el) return 0;
    if (!l->boxes_ready) {
        std::vector<const veyra::css::LayoutBox *> stack;
        if (const veyra::css::LayoutBox *r = root_of(*l)) stack.push_back(r);
        while (!stack.empty()) {
            const veyra::css::LayoutBox *b = stack.back();
            stack.pop_back();
            if (b->node) l->boxes.emplace(b->node, b);
            for (auto it = b->atoms.rbegin(); it != b->atoms.rend(); ++it) stack.push_back(it->get());
            for (auto it = b->children.rbegin(); it != b->children.rend(); ++it) stack.push_back(it->get());
        }
        l->boxes_ready = true;
    }
    auto it = l->boxes.find(el);
    if (it == l->boxes.end()) return 0;
    if (border) *border = rect_of(it->second->border);
    if (content) *content = rect_of(it->second->content());
    return 1;
}

size_t veyra_layout_page_count(const veyra_layout *l) { return l && l->is_paged ? l->paged.pages.size() : 0; }

int veyra_layout_page(const veyra_layout *l, size_t index, veyra_rect *page, veyra_rect *area)
{
    if (!l || !l->is_paged || index >= l->paged.pages.size()) return 0;
    if (page) *page = rect_of(l->paged.pages[index].rect);
    if (area) *area = rect_of(l->paged.pages[index].area);
    return 1;
}

void veyra_layout_scroll(veyra_layout *l, double x, double y, double width, double height)
{
    if (!l) return;
    veyra::css::LayoutBox *r = l->is_paged ? l->paged.root.get() : l->root.get();
    if (!r) return;
    veyra::css::apply_sticky(*r, { x, y, width, height });
    l->dirty = true;
    l->boxes_ready = false;
    l->boxes.clear();
}

size_t veyra_display_list(veyra_layout *l, const veyra_paint_item **items)
{
    if (!l) return 0;
    if (l->dirty) rebuild(*l);
    if (items) *items = l->items.data();
    return l->items.size();
}

} // extern "C"
