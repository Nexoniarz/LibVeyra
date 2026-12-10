/* See include/veyra/veyra_c.h */
#include "../include/veyra/veyra_c.h"

#include "../include/veyra/veyra.h"
#include "paint/color.h"

#include <cstring>
#include <new>
#include <string>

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
void veyra_restyle(veyra_engine *v, const void *root) { if (v && root) v->engine.restyle(root); }
void veyra_restyle_subtree(veyra_engine *v, const void *el) { if (v && el) v->engine.restyle_subtree(el); }
void veyra_set_time(veyra_engine *v, double ms) { if (v) v->engine.set_time(ms); }
int veyra_animating(const veyra_engine *v) { return v && v->engine.animating(); }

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
