/* See computed.h */
#include <cstring>
#include "computed.h"

#include "../cascade/substitute.h"
#include "../parser/tokenizer.h"
#include "../values/longhands.h"
#include "colors.h"

#include <cmath>

namespace veyra::css {

namespace {

using V = ValueId;

/* what each property starts as, in CSS: shorthands spread. Font size and colors resolve below. */
const char *const kInitial[][2] = {
    { "display", "inline" }, { "position", "static" }, { "float", "none" }, { "clear", "none" },
    { "visibility", "visible" }, { "opacity", "1" }, { "overflow", "visible" },
    { "width", "auto" }, { "height", "auto" }, { "min-width", "auto" }, { "min-height", "auto" },
    { "max-width", "none" }, { "max-height", "none" }, { "margin", "0" }, { "padding", "0" },
    { "inset", "auto" }, { "z-index", "auto" }, { "box-sizing", "content-box" },
    { "color", "black" }, { "background-color", "transparent" }, { "background-image", "none" },
    { "background-repeat", "repeat" }, { "background-position", "0% 0%" }, { "background-size", "auto" },
    { "background-attachment", "scroll" }, { "background-clip", "border-box" }, { "background-origin", "padding-box" },
    { "border-width", "medium" }, { "border-style", "none" }, { "border-color", "currentcolor" },
    { "border-radius", "0" }, { "outline-style", "none" }, { "outline-width", "medium" },
    { "outline-color", "currentcolor" }, { "outline-offset", "0" },
    { "font-family", "serif" }, { "font-size", "medium" }, { "font-weight", "400" }, { "font-style", "normal" },
    { "font-stretch", "100%" }, { "line-height", "normal" }, { "letter-spacing", "normal" }, { "word-spacing", "normal" },
    { "text-align", "start" }, { "text-decoration-line", "none" }, { "text-decoration-style", "solid" },
    { "text-decoration-color", "currentcolor" }, { "text-transform", "none" }, { "text-indent", "0" },
    { "text-overflow", "clip" }, { "white-space-collapse", "collapse" }, { "text-wrap-mode", "wrap" },
    { "vertical-align", "baseline" }, { "overflow-wrap", "normal" }, { "word-break", "normal" },
    { "tab-size", "8" }, { "direction", "ltr" }, { "writing-mode", "horizontal-tb" }, { "content", "normal" },
    { "list-style-type", "disc" }, { "list-style-position", "outside" }, { "list-style-image", "none" },
    { "cursor", "auto" }, { "pointer-events", "auto" }, { "user-select", "auto" }, { "resize", "none" },
    { "flex-direction", "row" }, { "flex-wrap", "nowrap" }, { "flex-grow", "0" }, { "flex-shrink", "1" },
    { "flex-basis", "auto" }, { "order", "0" }, { "justify-content", "normal" }, { "align-items", "normal" },
    { "align-self", "auto" }, { "align-content", "normal" }, { "justify-items", "normal" }, { "justify-self", "auto" },
    { "row-gap", "normal" }, { "column-gap", "normal" },
    { "grid-template-columns", "none" }, { "grid-template-rows", "none" }, { "grid-auto-flow", "row" },
    { "grid-auto-columns", "auto" }, { "grid-auto-rows", "auto" }, { "grid-row", "auto" }, { "grid-column", "auto" },
    { "transform", "none" }, { "transform-origin", "50% 50%" }, { "translate", "none" }, { "rotate", "none" }, { "scale", "none" },
    { "perspective", "none" }, { "perspective-origin", "50% 50%" }, { "transition-property", "all" },
    { "border-image-source", "none" }, { "border-image-slice", "100%" }, { "border-image-width", "1" },
    { "border-image-outset", "0" }, { "border-image-repeat", "stretch" }, { "mask-image", "none" },
    { "transition-duration", "0s" }, { "transition-timing-function", "ease" }, { "transition-delay", "0s" },
    { "animation-name", "none" }, { "animation-duration", "0s" }, { "animation-timing-function", "ease" },
    { "animation-delay", "0s" }, { "animation-iteration-count", "1" }, { "animation-direction", "normal" },
    { "animation-fill-mode", "none" }, { "animation-play-state", "running" },
    { "animation-timeline", "auto" }, { "animation-range-start", "normal" }, { "animation-range-end", "normal" },
    { "scroll-timeline-name", "none" }, { "scroll-timeline-axis", "block" }, { "view-timeline-name", "none" },
    { "view-timeline-axis", "block" }, { "view-timeline-inset", "auto" }, { "timeline-scope", "none" },
    { "animation-trigger", "none" },
    { "box-shadow", "none" }, { "text-shadow", "none" }, { "filter", "none" }, { "backdrop-filter", "none" },
    { "object-fit", "fill" }, { "object-position", "50% 50%" }, { "aspect-ratio", "auto" },
    { "table-layout", "auto" }, { "border-collapse", "separate" }, { "-webkit-border-horizontal-spacing", "0px" }, { "-webkit-border-vertical-spacing", "0px" },
    { "caption-side", "top" }, { "empty-cells", "show" }, { "quotes", "auto" },
    { "counter-reset", "none" }, { "counter-increment", "none" }, { "scroll-behavior", "auto" },
    { "mix-blend-mode", "normal" }, { "isolation", "auto" }, { "will-change", "auto" },
    { "fill", "black" }, { "stroke", "none" }, { "stroke-width", "1" }, { "color-scheme", "normal" },
};

struct Initials {
    std::vector<Value> v;
    Initials() : v(kPropertyCount)
    {
        Context ctx;
        for (auto &e : kInitial) {
            PropertyId id = property_by_name(e[0]);
            if (id == PropertyId::Invalid)
                continue;
            std::string text = e[1];
            Tokenizer tz(text);
            auto toks = tz.all();
            std::vector<Longhand> out;
            if (!parse_declaration(id, toks.data(), toks.size(), ctx, out))
                continue;
            for (Longhand &l : out)
                v[static_cast<size_t>(l.id)] = std::move(l.value);
        }
        /* the ones that are constants */
        for (PropertyId w : { PropertyId::BorderTopWidth, PropertyId::BorderRightWidth, PropertyId::BorderBottomWidth,
                              PropertyId::BorderLeftWidth, PropertyId::OutlineWidth })
            v[static_cast<size_t>(w)] = Value::numeric(3, Unit::Px);
        v[static_cast<size_t>(PropertyId::FontSize)] = Value::numeric(16, Unit::Px);
        ColorEnv ce;
        if (auto b = compute_color(v[static_cast<size_t>(PropertyId::Color)], ce))
            v[static_cast<size_t>(PropertyId::Color)] = std::move(*b);
    }
};

const Initials &initials()
{
    static const Initials i;
    return i;
}

struct Env {
    double font = 16, root_font = 16, vw = 1280, vh = 800;
    double cqw = 1280, cqh = 800;
    bool *saw_cq = nullptr;
    bool dark = false;
    const Value *current = nullptr;
};

double unit_to_px(Unit u, double n, const Env &e)
{
    switch (u) {
    case Unit::Px: case Unit::UserUnits: return n;
    case Unit::Cm: return n * 96 / 2.54;
    case Unit::Mm: return n * 96 / 25.4;
    case Unit::Q: return n * 96 / 101.6;
    case Unit::In: return n * 96;
    case Unit::Pt: return n * 96 / 72;
    case Unit::Pc: return n * 16;
    case Unit::Em: case Unit::QuirkyEm: return n * e.font;
    case Unit::Rem: return n * e.root_font;
    case Unit::Ex: case Unit::Ch: return n * e.font * 0.5;
    case Unit::Cap: return n * e.font * 0.7;
    case Unit::Ic: return n * e.font;
    case Unit::Lh: return n * e.font * 1.2;
    case Unit::Rex: case Unit::Rch: return n * e.root_font * 0.5;
    case Unit::Rcap: return n * e.root_font * 0.7;
    case Unit::Ric: return n * e.root_font;
    case Unit::Rlh: return n * e.root_font * 1.2;
    case Unit::Vw: case Unit::Svw: case Unit::Lvw: case Unit::Dvw: case Unit::Vi: case Unit::Svi: case Unit::Lvi:
    case Unit::Dvi: return n * e.vw / 100;
    case Unit::Vh: case Unit::Svh: case Unit::Lvh: case Unit::Dvh: case Unit::Vb: case Unit::Svb: case Unit::Lvb:
    case Unit::Dvb: return n * e.vh / 100;
    case Unit::Vmin: case Unit::Svmin: case Unit::Lvmin: case Unit::Dvmin: return n * std::min(e.vw, e.vh) / 100;
    case Unit::Vmax: case Unit::Svmax: case Unit::Lvmax: case Unit::Dvmax: return n * std::max(e.vw, e.vh) / 100;
    case Unit::Cqw: case Unit::Cqi: case Unit::Cqh: case Unit::Cqb: case Unit::Cqmin: case Unit::Cqmax:
        if (e.saw_cq) *e.saw_cq = true;
        break;
    default: return n;
    }
    switch (u) {
    case Unit::Cqw: case Unit::Cqi: return n * e.cqw / 100;
    case Unit::Cqh: case Unit::Cqb: return n * e.cqh / 100;
    case Unit::Cqmin: return n * std::min(e.cqw, e.cqh) / 100;
    case Unit::Cqmax: return n * std::max(e.cqw, e.cqh) / 100;
    default: return n;
    }
}

bool convertible_length(Unit u)
{
    return unit_category(u) == Category::Length;
}

/* properties whose identifiers are names: `animation-name: red` is an animation called red, not a color */
bool names_only(PropertyId id)
{
    switch (id) {
    case PropertyId::AnimationName: case PropertyId::ViewTransitionName: case PropertyId::ViewTransitionClass:
    case PropertyId::ContainerName: case PropertyId::Page: case PropertyId::TransitionProperty: case PropertyId::WillChange:
    case PropertyId::ScrollTimelineName: case PropertyId::ViewTimelineName: case PropertyId::TimelineScope:
    case PropertyId::TimelineTriggerName: case PropertyId::TriggerScope: case PropertyId::AnchorName:
    case PropertyId::AnchorScope: case PropertyId::PositionAnchor: case PropertyId::CounterReset:
    case PropertyId::CounterIncrement: case PropertyId::CounterSet: case PropertyId::GridRowStart:
    case PropertyId::GridRowEnd: case PropertyId::GridColumnStart: case PropertyId::GridColumnEnd:
    case PropertyId::FontFamily:
        return true;
    default:
        return false;
    }
}

void absolutize(Value &v, const Env &env)
{
    if (is_color(v)) {
        ColorEnv ce;
        ce.dark = env.dark;
        ce.currentcolor = env.current;
        if (auto c = compute_color(v, ce))
            v = std::move(*c);
        return;
    }
    switch (v.kind) {
    case ValueKind::Numeric:
        if (convertible_length(v.unit)) {
            v.number = unit_to_px(v.unit, v.number, env);
            v.unit = Unit::Px;
        }
        return;
    case ValueKind::Math:
        for (Value &i : v.items)
            absolutize(i, env);
        v = math::simplify(std::move(v));
        return;
    case ValueKind::MathOp:
    case ValueKind::List: case ValueKind::CommaList: case ValueKind::SlashList: case ValueKind::Pair:
    case ValueKind::Function:
        for (Value &i : v.items)
            absolutize(i, env);
        if (v.kind == ValueKind::MathOp)
            v = math::simplify(std::move(v));
        return;
    default: return;
    }
}

double font_keyword_px(V id, double medium, double parent)
{
    switch (id) {
    case V::XxSmall: return medium * 9 / 16;
    case V::XSmall: return medium * 10 / 16;
    case V::Small: return medium * 13 / 16;
    case V::Medium: return medium;
    case V::Large: return medium * 18 / 16;
    case V::XLarge: return medium * 24 / 16;
    case V::XxLarge: return medium * 32 / 16;
    case V::XxxLarge: return medium * 48 / 16;
    case V::Smaller: return parent / 1.2;
    case V::Larger: return parent * 1.2;
    default: return -1;
    }
}

} // namespace

const Value &initial_value(PropertyId id) { return initials().v[static_cast<size_t>(id)]; }

static const std::shared_ptr<const std::map<std::string, std::string>> &empty_custom()
{
    static const auto e = std::make_shared<const std::map<std::string, std::string>>();
    return e;
}

ComputedStyle::ComputedStyle() : custom_(empty_custom()) { ptr_.fill(nullptr); }

ComputedStyle ComputedStyle::axis_swapped(bool rl, bool up) const
{
    ComputedStyle c;
    c.ptr_ = ptr_;
    c.custom_ = custom_;
    c.parent_ = parent_;
    c.font_px_ = font_px_;
    c.root_font_px_ = root_font_px_;
    auto at = [](PropertyId p) { return static_cast<size_t>(p); };
    auto swap2 = [&](PropertyId a, PropertyId b) { c.ptr_[at(a)] = ptr_[at(b)]; c.ptr_[at(b)] = ptr_[at(a)]; };
    swap2(PropertyId::Width, PropertyId::Height);
    swap2(PropertyId::MinWidth, PropertyId::MinHeight);
    swap2(PropertyId::MaxWidth, PropertyId::MaxHeight);
    /* virtual top/right/bottom/left <- physical (block-start, inline-end = bottom, block-end, inline-start = top) */
    struct Sides { PropertyId t, r, b, l; };
    static const Sides margin { PropertyId::MarginTop, PropertyId::MarginRight, PropertyId::MarginBottom, PropertyId::MarginLeft };
    static const Sides padding { PropertyId::PaddingTop, PropertyId::PaddingRight, PropertyId::PaddingBottom, PropertyId::PaddingLeft };
    static const Sides border { PropertyId::BorderTopWidth, PropertyId::BorderRightWidth, PropertyId::BorderBottomWidth, PropertyId::BorderLeftWidth };
    for (const Sides *sd : { &margin, &padding, &border }) {
        const Value *t = ptr_[at(sd->t)], *r = ptr_[at(sd->r)], *b = ptr_[at(sd->b)], *l = ptr_[at(sd->l)];
        c.ptr_[at(sd->t)] = rl ? r : l;   /* block-start */
        c.ptr_[at(sd->b)] = rl ? l : r;   /* block-end */
        c.ptr_[at(sd->l)] = up ? b : t;   /* inline-start */
        c.ptr_[at(sd->r)] = up ? t : b;   /* inline-end */
    }
    static const Value horizontal = Value::keyword(ValueId::HorizontalTb);
    c.ptr_[at(PropertyId::WritingMode)] = &horizontal;
    return c;
}

namespace {

const Value &zero_px()
{
    static const Value z = Value::numeric(0, Unit::Px);
    return z;
}

double weight_of(const Value &v, double inherited)
{
    if (v.kind == ValueKind::Numeric) return v.number;
    if (v.kind == ValueKind::Keyword) {
        if (v.id == V::Normal) return 400;
        if (v.id == V::Bold) return 700;
        if (v.id == V::Bolder) return inherited < 400 ? 400 : inherited < 600 ? 700 : 900;
        if (v.id == V::Lighter) return inherited < 600 ? 100 : inherited < 800 ? 400 : 700;
    }
    return -1;
}

} // namespace

std::shared_ptr<ComputedStyle> compute_style(const CascadedStyle &cas, std::shared_ptr<const ComputedStyle> parent,
                                             const ComputeContext &cx, const WritingContext &wc)
{
    auto st = std::make_shared<ComputedStyle>();
    st->parent_ = parent;
    const ComputedStyle *par = parent.get();
    std::shared_ptr<std::map<std::string, std::string>> own_custom; /* when this style has a map of its own */
    if (cas.custom.empty() && par)
        st->custom_ = par->custom_; /* nothing of its own: the parent's, shared */
    else if (!cas.custom.empty() || par) {
        own_custom = std::make_shared<std::map<std::string, std::string>>(resolve_custom_properties(cas.custom, par ? &*par->custom_ : nullptr));
        st->custom_ = own_custom;
    }
    /* @property: syntax, inheritance and initial values */
    if (cx.registry) {
        std::map<std::string, std::string> work = *st->custom_;
        if (apply_registrations(*cx.registry, cas.custom, par ? &*par->custom_ : nullptr, work)) {
            own_custom = std::make_shared<std::map<std::string, std::string>>(std::move(work));
            st->custom_ = own_custom;
        }
    }
    VarLookup lookup = [&](std::string_view name) -> const std::string * {
        if (st->custom_->empty()) return nullptr;
        auto it = st->custom_->find(std::string(name));
        return it == st->custom_->end() ? nullptr : &it->second;
    };
    const std::vector<Value> &init = initials().v;

    /* every property starts as the parent's (if it inherits) or the initial value */
    static const std::vector<uint8_t> inherits = [] {
        std::vector<uint8_t> t(kPropertyCount);
        for (size_t i = 0; i < kPropertyCount; i++)
            t[i] = property_inherited(static_cast<PropertyId>(i));
        return t;
    }();
    static const std::vector<const Value *> init_ptrs = [&] {
        std::vector<const Value *> t(kPropertyCount);
        for (size_t i = 0; i < kPropertyCount; i++) t[i] = &init[i];
        return t;
    }();
    static const std::vector<uint16_t> inherited_ids = [&] {
        std::vector<uint16_t> t;
        for (size_t i = 0; i < kPropertyCount; i++) if (inherits[i]) t.push_back(static_cast<uint16_t>(i));
        return t;
    }();
    std::memcpy(st->ptr_.data(), init_ptrs.data(), sizeof(const Value *) * kPropertyCount);
    if (par)
        for (uint16_t i : inherited_ids) st->ptr_[i] = par->ptr_[i];
    st->own_.reserve(cas.items.size() + 8); /* declared, + font size, color, border and outline widths */

    /* the declared values, with var() substituted and parsed again */
    std::vector<std::pair<PropertyId, Value>> spec;
    std::vector<std::pair<PropertyId, const Value *>> plain; /* the ones that need nothing before use */
    spec.reserve(4);
    Context pctx;
    for (const auto &it : cas.items) {
        ValueKind k = it.second->kind;
        if (k == ValueKind::Unparsed || k == ValueKind::Pending) spec.emplace_back(it.first, *it.second);
        else plain.push_back(it);
    }
    for (size_t k = 0; k < spec.size(); k++) {
        ValueKind kind = spec[k].second.kind;
        if (kind != ValueKind::Unparsed && kind != ValueKind::Pending)
            continue;
        PropertyId id = spec[k].first;
        PropertyId target = kind == ValueKind::Pending ? static_cast<PropertyId>(static_cast<int>(spec[k].second.number)) : id;
        std::string text = spec[k].second.text, out;
        std::vector<Longhand> parsed;
        bool ok = substitute_vars(text, lookup, out);
        if (ok && cx.functions && contains_function_call(out)) {
            std::string expanded;
            ok = substitute_functions(out, *cx.functions, lookup, expanded);
            out = std::move(expanded);
        }
        if (ok) {
            Tokenizer tz(out);
            auto toks = tz.all();
            ok = parse_declaration(target, toks.data(), toks.size(), pctx, parsed);
        }
        if (kind == ValueKind::Unparsed) {
            if (ok && !parsed.empty()) spec[k].second = std::move(parsed[0].value);
            else spec[k].second = Value::wide(V::Unset); /* invalid at computed-value time */
            continue;
        }
        double sh = spec[k].second.number;
        for (auto &item : spec) {
            if (item.second.kind != ValueKind::Pending || item.second.text != text || item.second.number != sh)
                continue;
            Value replacement = Value::wide(V::Unset);
            if (ok)
                for (Longhand &l : parsed) {
                    /* the declared id may be the logical twin: match by physical mapping of the shorthand's longhand */
                    if (logical_to_physical(l.id, wc) == item.first) { replacement = std::move(l.value); break; }
                }
            item.second = std::move(replacement);
        }
    }

    /* the wide keywords, then own values for the rest */
    std::vector<std::pair<size_t, Value *>> mine; /* own values that still need computing */
    mine.reserve(cas.items.size());
    auto place = [&](PropertyId id, const Value *src, Value *moved) {
        size_t i = static_cast<size_t>(id);
        const Value &v = src ? *src : *moved;
        if (v.kind == ValueKind::Wide) {
            V w = v.id;
            bool inherited = inherits[i];
            bool inherit = w == V::Inherit || ((w == V::Unset || w == V::Revert || w == V::RevertLayer || w == V::RevertRule) && inherited);
            st->ptr_[i] = inherit && par ? par->ptr_[i] : &init[i];
            return;
        }
        if (src) st->own_.push_back(*src);
        else st->own_.push_back(std::move(*moved));
        st->ptr_[i] = &st->own_.back();
        mine.emplace_back(i, &st->own_.back());
    };
    for (auto &item : plain)
        place(item.first, item.second, nullptr);
    for (auto &item : spec)
        place(item.first, nullptr, &item.second);

    /* font size first: everything in em depends on it */
    double pfont = par ? par->font_px_ : cx.medium_font_px;
    st->root_font_px_ = par ? par->root_font_px_ : 0;
    {
        Env e;
        e.font = pfont;
        e.root_font = st->root_font_px_ > 0 ? st->root_font_px_ : pfont;
        e.vw = cx.viewport_width; e.vh = cx.viewport_height;
        e.cqw = cx.container_w >= 0 ? cx.container_w : e.vw;
        e.cqh = cx.container_h >= 0 ? cx.container_h : e.vh;
        e.saw_cq = cx.saw_container_units;
        const Value *fs = st->ptr_[static_cast<size_t>(PropertyId::FontSize)];
        double px = -1;
        if (!par && !cas.declared(PropertyId::FontSize))
            px = cx.medium_font_px; /* the root's initial size: medium, as configured */
        else if (fs->kind == ValueKind::Numeric && fs->unit == Unit::Px)
            px = fs->number; /* inherited, or the initial */
        else if (fs->kind == ValueKind::Keyword)
            px = font_keyword_px(fs->id, cx.medium_font_px, pfont);
        else if (fs->kind == ValueKind::Numeric && fs->unit == Unit::Percentage)
            px = pfont * fs->number / 100;
        else {
            Value t = *fs;
            absolutize(t, e);
            if (t.kind == ValueKind::Numeric && t.unit == Unit::Px) px = t.number;
        }
        if (px < 0) px = pfont;
        if (!(fs->kind == ValueKind::Numeric && fs->unit == Unit::Px && fs->number == px)) {
            st->own_.push_back(Value::numeric(px, Unit::Px));
            st->ptr_[static_cast<size_t>(PropertyId::FontSize)] = &st->own_.back();
        }
        st->font_px_ = px;
        if (st->root_font_px_ <= 0) st->root_font_px_ = px;
    }

    /* the color: currentcolor in `color` itself means the parent's */
    {
        const Value *c = st->ptr_[static_cast<size_t>(PropertyId::Color)];
        bool own = !(par && c == par->ptr_[static_cast<size_t>(PropertyId::Color)]) && c != &init[static_cast<size_t>(PropertyId::Color)];
        if (own) {
            ColorEnv ce;
            ce.dark = cx.dark;
            ce.currentcolor = par ? &par->get(PropertyId::Color) : nullptr;
            std::optional<Value> r = compute_color(*c, ce);
            st->own_.push_back(r ? std::move(*r) : (par ? par->get(PropertyId::Color) : init[static_cast<size_t>(PropertyId::Color)]));
            st->ptr_[static_cast<size_t>(PropertyId::Color)] = &st->own_.back();
        }
    }

    /* the other declared values, against the font and color */
    Env env;
    env.font = st->font_px_;
    env.root_font = st->root_font_px_;
    env.vw = cx.viewport_width; env.vh = cx.viewport_height;
    env.cqw = cx.container_w >= 0 ? cx.container_w : env.vw;
    env.cqh = cx.container_h >= 0 ? cx.container_h : env.vh;
    env.saw_cq = cx.saw_container_units;
    env.dark = cx.dark;
    env.current = st->ptr_[static_cast<size_t>(PropertyId::Color)];
    for (auto &m : mine) {
        PropertyId id = static_cast<PropertyId>(m.first);
        if (id == PropertyId::FontSize || id == PropertyId::Color)
            continue;
        Value &v = *m.second;
        if (v.kind == ValueKind::Keyword && v.id == V::Currentcolor)
            continue; /* stays currentcolor; consumers resolve it against `color` */
        if (id == PropertyId::FontWeight) {
            const Value &pw = par ? par->get(PropertyId::FontWeight) : init[m.first];
            double w = weight_of(v, pw.kind == ValueKind::Numeric ? pw.number : 400);
            if (w >= 0) v = Value::numeric(w, Unit::Number);
            continue;
        }
        if (v.kind == ValueKind::Keyword && v.id == V::Invalid)
            continue;
        if (names_only(id))
            continue; /* names and integers: nothing to absolutize, and no color keywords */
        absolutize(v, env);
    }
    /* inherited font-weight keywords were already numbers; a declared bolder/lighter needed the parent's */

    /* registered lengths and colors compute (to px, rgb()), so descendants inherit the resolved value */
    if (cx.registry && own_custom)
        for (auto &[name, text] : *own_custom) {
            auto reg = cx.registry->find(name);
            if (reg == cx.registry->end()) continue;
            std::string_view type = syntax_single_type(reg->second.syntax);
            PropertyId proxy = type == "length" || type == "length-percentage" ? PropertyId::Width
                               : type == "color"                               ? PropertyId::Color
                                                                               : PropertyId::Invalid;
            if (proxy == PropertyId::Invalid) continue;
            Tokenizer tz(text);
            auto toks = tz.all();
            std::vector<Longhand> parsed;
            if (!parse_declaration(proxy, toks.data(), toks.size(), pctx, parsed) || parsed.empty()) continue;
            Value v = std::move(parsed[0].value);
            if (proxy == PropertyId::Color) {
                ColorEnv ce;
                ce.dark = cx.dark;
                ce.currentcolor = env.current;
                if (auto c = compute_color(v, ce)) v = std::move(*c);
                else continue;
            } else {
                absolutize(v, env);
            }
            text = serialize(v);
        }

    /* border widths: keywords are px, and a border with no style has no width */
    struct Side { PropertyId style, width; };
    static const Side sides[] = {
        { PropertyId::BorderTopStyle, PropertyId::BorderTopWidth }, { PropertyId::BorderRightStyle, PropertyId::BorderRightWidth },
        { PropertyId::BorderBottomStyle, PropertyId::BorderBottomWidth }, { PropertyId::BorderLeftStyle, PropertyId::BorderLeftWidth },
        { PropertyId::OutlineStyle, PropertyId::OutlineWidth },
    };
    for (const Side &s : sides) {
        size_t wi = static_cast<size_t>(s.width);
        const Value *w = st->ptr_[wi];
        if (w->kind == ValueKind::Keyword) {
            st->own_.push_back(Value::numeric(w->id == V::Thin ? 1 : w->id == V::Thick ? 5 : 3, Unit::Px));
            st->ptr_[wi] = &st->own_.back();
        }
        const Value &style = st->get(s.style);
        if (style.kind == ValueKind::Keyword && (style.id == V::None || (style.id == V::Hidden && s.style != PropertyId::OutlineStyle)))
            st->ptr_[wi] = &zero_px();
    }
    return st;
}

} // namespace veyra::css
