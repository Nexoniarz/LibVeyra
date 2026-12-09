/* See computed.h */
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
    { "transform", "none" }, { "transform-origin", "50% 50%" }, { "transition-property", "all" },
    { "transition-duration", "0s" }, { "transition-timing-function", "ease" }, { "transition-delay", "0s" },
    { "animation-name", "none" }, { "animation-duration", "0s" }, { "animation-timing-function", "ease" },
    { "animation-delay", "0s" }, { "animation-iteration-count", "1" }, { "animation-direction", "normal" },
    { "animation-fill-mode", "none" }, { "animation-play-state", "running" },
    { "box-shadow", "none" }, { "text-shadow", "none" }, { "filter", "none" }, { "backdrop-filter", "none" },
    { "object-fit", "fill" }, { "object-position", "50% 50%" }, { "aspect-ratio", "auto" },
    { "table-layout", "auto" }, { "border-collapse", "separate" }, { "border-spacing", "0" },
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
    }
};

const Initials &initials()
{
    static const Initials i;
    return i;
}

struct Env {
    double font = 16, root_font = 16, vw = 1280, vh = 800;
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
    default: return n; /* container units: left to layout */
    }
}

bool convertible_length(Unit u)
{
    return unit_category(u) == Category::Length && !(u >= Unit::Cqw && u <= Unit::Cqmax);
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

std::shared_ptr<ComputedStyle> compute_style(const CascadedStyle &cas, const ComputedStyle *parent,
                                             const ComputedStyle *root, const ComputeContext &cx)
{
    auto st = std::make_shared<ComputedStyle>();
    st->custom = resolve_custom_properties(cas.custom, parent ? &parent->custom : nullptr);
    VarLookup lookup = [&](std::string_view name) -> const std::string * {
        auto it = st->custom.find(std::string(name));
        return it == st->custom.end() ? nullptr : &it->second;
    };

    /* 1. the specified value of every property: declared (var() resolved), inherited or initial */
    std::vector<Value> spec(kPropertyCount);
    std::vector<uint8_t> have(kPropertyCount, 0);
    Context pctx;
    for (size_t i = 0; i < kPropertyCount; i++)
        if (cas.has[i]) { spec[i] = cas.values[i]; have[i] = 1; }

    /* var(): substitute and parse again; a shorthand's pending longhands reparse together */
    std::vector<uint8_t> shorthand_done(kPropertyCount, 0);
    for (size_t i = 0; i < kPropertyCount; i++) {
        if (!have[i])
            continue;
        ValueKind k = spec[i].kind;
        if (k != ValueKind::Unparsed && k != ValueKind::Pending)
            continue;
        PropertyId id = static_cast<PropertyId>(i);
        PropertyId target = k == ValueKind::Pending ? static_cast<PropertyId>(static_cast<int>(spec[i].number)) : id;
        std::string text = spec[i].text, out;
        std::vector<Longhand> parsed;
        bool ok = substitute_vars(text, lookup, out);
        if (ok) {
            Tokenizer tz(out);
            auto toks = tz.all();
            ok = parse_declaration(target, toks.data(), toks.size(), pctx, parsed);
        }
        if (k == ValueKind::Unparsed) {
            if (ok && !parsed.empty()) spec[i] = std::move(parsed[0].value);
            else have[i] = 0; /* invalid at computed-value time: unset */
            continue;
        }
        /* Pending: every longhand of the shorthand that still waits on this same text */
        for (Longhand &l : parsed) {
            size_t j = static_cast<size_t>(l.id);
            if (have[j] && spec[j].kind == ValueKind::Pending && spec[j].text == text && spec[j].number == spec[i].number)
                spec[j] = std::move(l.value);
        }
        if (spec[i].kind == ValueKind::Pending)
            have[i] = 0;
    }

    /* CSS-wide keywords, inheritance, initial */
    for (size_t i = 0; i < kPropertyCount; i++) {
        PropertyId id = static_cast<PropertyId>(i);
        bool inherited = property_inherited(id);
        Value v;
        if (have[i]) {
            v = std::move(spec[i]);
            if (v.kind == ValueKind::Wide) {
                V w = v.id;
                bool inherit = w == V::Inherit || ((w == V::Unset || w == V::Revert || w == V::RevertLayer || w == V::RevertRule) && inherited);
                v = inherit && parent ? parent->values[i] : initials().v[i];
            }
        } else {
            v = inherited && parent ? parent->values[i] : initials().v[i];
        }
        st->values[i] = std::move(v);
    }

    /* 2. font size first: everything in em depends on it */
    {
        double pfont = parent ? parent->font_px : cx.medium_font_px;
        Env e;
        e.font = pfont;
        e.root_font = root ? root->font_px : pfont;
        e.vw = cx.viewport_width; e.vh = cx.viewport_height;
        Value &fs = st->values[static_cast<size_t>(PropertyId::FontSize)];
        double px = -1;
        if (fs.kind == ValueKind::Keyword)
            px = font_keyword_px(fs.id, cx.medium_font_px, pfont);
        else if (fs.kind == ValueKind::Numeric && fs.unit == Unit::Percentage)
            px = pfont * fs.number / 100;
        else {
            Value t = fs;
            absolutize(t, e);
            if (t.kind == ValueKind::Numeric && t.unit == Unit::Px) px = t.number;
        }
        if (px < 0) px = pfont;
        fs = Value::numeric(px, Unit::Px);
        st->font_px = px;
    }

    /* 3. the color, then everything else against it */
    Env env;
    env.font = st->font_px;
    env.root_font = root ? root->font_px : st->font_px;
    env.vw = cx.viewport_width; env.vh = cx.viewport_height;
    env.dark = cx.dark;
    {
        Value &c = st->values[static_cast<size_t>(PropertyId::Color)];
        ColorEnv ce;
        ce.dark = cx.dark;
        ce.currentcolor = parent ? &parent->get(PropertyId::Color) : nullptr;
        if (auto r = compute_color(c, ce)) c = std::move(*r);
        else if (auto b = compute_color(Value::color(0x000000FF), ce)) c = std::move(*b);
    }
    env.current = &st->get(PropertyId::Color);
    Value current = st->get(PropertyId::Color);
    env.current = &current;
    for (size_t i = 0; i < kPropertyCount; i++) {
        PropertyId id = static_cast<PropertyId>(i);
        if (id == PropertyId::FontSize || id == PropertyId::Color)
            continue;
        Value &v = st->values[i];
        if (v.kind == ValueKind::Keyword && v.id == V::Invalid)
            continue;
        absolutize(v, env);
    }

    /* 4. a border with no style has no width */
    static const PropertyId sides[4][2] = {
        { PropertyId::BorderTopStyle, PropertyId::BorderTopWidth }, { PropertyId::BorderRightStyle, PropertyId::BorderRightWidth },
        { PropertyId::BorderBottomStyle, PropertyId::BorderBottomWidth }, { PropertyId::BorderLeftStyle, PropertyId::BorderLeftWidth },
    };
    for (auto &s : sides) {
        Value &w = st->values[static_cast<size_t>(s[1])];
        if (w.kind == ValueKind::Keyword)
            w = Value::numeric(w.id == V::Thin ? 1 : w.id == V::Thick ? 5 : 3, Unit::Px);
        const Value &style = st->get(s[0]);
        if (style.kind == ValueKind::Keyword && (style.id == V::None || style.id == V::Hidden))
            st->values[static_cast<size_t>(s[1])] = Value::numeric(0, Unit::Px);
    }
    {
        Value &w = st->values[static_cast<size_t>(PropertyId::OutlineWidth)];
        if (w.kind == ValueKind::Keyword)
            w = Value::numeric(w.id == V::Thin ? 1 : w.id == V::Thick ? 5 : 3, Unit::Px);
        const Value &style = st->get(PropertyId::OutlineStyle);
        if (style.kind == ValueKind::Keyword && style.id == V::None)
            st->values[static_cast<size_t>(PropertyId::OutlineWidth)] = Value::numeric(0, Unit::Px);
    }
    return st;
}

} // namespace veyra::css
