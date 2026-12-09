/* Grammars written against the specs and checked with WPT's parsing pages (see docs/wpt.md):
   sizing keywords, multi-keyword display, the alignment family, text-transform, font-synthesis. */
#include "longhands.h"
#include "consume.h"
#include "shapes.h"
#include <algorithm>
#include <cctype>

namespace veyra::css {

namespace {

using P = PropertyId;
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

bool is_one_of(const std::string &w, std::initializer_list<const char *> set)
{
    for (const char *x : set)
        if (w == x) return true;
    return false;
}

Maybe take(Stream &s, std::initializer_list<const char *> set)
{
    if (!is_one_of(word(s), set))
        return std::nullopt;
    return consume_ident(s);
}

/* none | auto | min-content | max-content | fit-content | stretch, then the lengths: handled = false for those */
Maybe sizing(PropertyId id, Stream &s, bool &handled)
{
    bool max = id == P::MaxWidth || id == P::MaxHeight || id == P::MaxInlineSize || id == P::MaxBlockSize;
    bool min = id == P::MinWidth || id == P::MinHeight || id == P::MinInlineSize || id == P::MinBlockSize;
    handled = false;
    if (max) {
        if (Maybe k = take(s, { "none", "min-content", "max-content", "fit-content", "stretch", "-webkit-fill-available", "-moz-available" }))
            { handled = true; return k; }
    } else if (min) {
        if (Maybe k = take(s, { "auto", "min-content", "max-content", "fit-content", "stretch", "-webkit-fill-available", "-moz-available" }))
            { handled = true; return k; }
    } else {
        if (Maybe k = take(s, { "auto", "min-content", "max-content", "fit-content", "stretch", "-webkit-fill-available", "-moz-available" }))
            { handled = true; return k; }
    }
    return std::nullopt;
}

/* [ <display-outside> || <display-inside> ] | <display-listitem> | <display-internal> | <display-box> | <display-legacy>,
   the pairs written as the one keyword they mean */
Maybe display_pair(Stream &s, bool &handled)
{
    size_t at = s.save();
    std::string outside, inside;
    bool list_item = false;
    int n = 0;
    for (; n < 4; n++) {
        std::string w = word(s);
        if (is_one_of(w, { "block", "inline", "run-in" })) {
            if (!outside.empty()) return std::nullopt;
            outside = w;
        } else if (is_one_of(w, { "flow", "flow-root", "table", "flex", "grid", "ruby" })) {
            if (!inside.empty()) return std::nullopt;
            inside = w;
        } else if (w == "list-item") {
            if (list_item) return std::nullopt;
            list_item = true;
        } else break;
        consume_ident(s);
    }
    if (n < 2) { s.restore(at); handled = false; return std::nullopt; }
    handled = true;
    if (list_item && !inside.empty() && inside != "flow" && inside != "flow-root") return std::nullopt;
    if (outside.empty()) outside = "block";
    if (inside.empty()) inside = "flow";
    const char *out = nullptr;
    if (list_item) out = outside == "inline" ? "inline-list-item" : "list-item"; /* inline flow list-item has no keyword of its own */
    else if (outside == "block") out = inside == "flow" ? "block" : inside.c_str();
    else if (outside == "inline") {
        if (inside == "flow") out = "inline";
        else if (inside == "flow-root") out = "inline-block";
        else if (inside == "table") out = "inline-table";
        else if (inside == "flex") out = "inline-flex";
        else if (inside == "grid") out = "inline-grid";
        else out = "ruby";
    } else out = "run-in";
    if (std::string(out) == "inline-list-item") out = "list-item";
    V id = value_by_name(out);
    if (id == V::Invalid) return std::nullopt;
    return Value::keyword(id);
}

Maybe baseline_position(Stream &s)
{
    size_t at = s.save();
    std::string w = word(s);
    if (w == "first" || w == "last") {
        consume_ident(s);
        if (word(s) != "baseline") { s.restore(at); return std::nullopt; }
        consume_ident(s);
        if (w == "first") return Value::keyword(V::Baseline);
        return Value::list(ValueKind::List, { Value::keyword(V::Last), Value::keyword(V::Baseline) });
    }
    if (w == "baseline") { consume_ident(s); return Value::keyword(V::Baseline); }
    return std::nullopt;
}

enum class Align { ContentA, ContentJ, SelfA, SelfJ, ItemsA, ItemsJ };

Maybe alignment(Stream &s, Align kind)
{
    bool j = kind == Align::ContentJ || kind == Align::SelfJ || kind == Align::ItemsJ;
    bool content = kind == Align::ContentA || kind == Align::ContentJ;
    bool self = kind == Align::SelfA || kind == Align::SelfJ;
    if (Maybe k = take(s, { "normal" }))
        return k;
    if (!content && !(kind == Align::ItemsA || kind == Align::ItemsJ ? false : false))
        if (Maybe k = take(s, { "stretch" }))
            return k;
    if (self)
        if (Maybe k = take(s, { "auto" }))
            return k;
    if (content)
        if (Maybe k = take(s, { "stretch", "space-between", "space-around", "space-evenly" }))
            return k;
    if (!(kind == Align::ContentJ))
        if (Maybe b = baseline_position(s))
            return b;
    if (kind == Align::ItemsJ || kind == Align::ItemsA) {
        if (Maybe k = take(s, { "anchor-center" })) return k;
    }
    if (kind == Align::ItemsJ) {
        /* legacy && [ left | right | center ]? */
        size_t at = s.save();
        if (take(s, { "legacy" })) {
            if (Maybe d = take(s, { "left", "right", "center" }))
                return Value::list(ValueKind::List, { Value::keyword(V::Legacy), std::move(*d) });
            return Value::keyword(V::Legacy);
        }
        if (Maybe d = take(s, { "left", "right", "center" })) {
            if (take(s, { "legacy" }))
                return Value::list(ValueKind::List, { Value::keyword(V::Legacy), std::move(*d) });
            s.restore(at);
        }
    }
    Maybe overflow = take(s, { "safe", "unsafe" });
    Maybe pos;
    if (content)
        pos = take(s, { "center", "start", "end", "flex-start", "flex-end", "flow-start", "flow-end" });
    else
        pos = take(s, { "center", "start", "end", "self-start", "self-end", "flex-start", "flex-end", "flow-start", "flow-end", "anchor-center" });
    if (!pos && j)
        pos = take(s, { "left", "right" });
    if (!pos && overflow && self)
        pos = take(s, { "normal", "stretch" });
    if (!pos)
        return std::nullopt;
    if (overflow)
        return Value::list(ValueKind::List, { std::move(*overflow), std::move(*pos) });
    return pos;
}

/* none | [ capitalize | uppercase | lowercase ] || full-width || full-size-kana */
Maybe text_transform(Stream &s)
{
    if (Maybe k = take(s, { "none" }))
        return k;
    std::vector<Value> items;
    bool casing = false, width = false, kana = false;
    for (;;) {
        std::string w = word(s);
        if (is_one_of(w, { "capitalize", "uppercase", "lowercase" })) { if (casing) return std::nullopt; casing = true; }
        else if (w == "full-width") { if (width) return std::nullopt; width = true; }
        else if (w == "full-size-kana") { if (kana) return std::nullopt; kana = true; }
        else break;
        items.push_back(std::move(*consume_ident(s)));
    }
    if (items.empty())
        return std::nullopt;
    return items.size() == 1 ? std::move(items[0]) : Value::list(ValueKind::List, std::move(items));
}

/* none | [ weight || style || small-caps || position ] (oblique-only goes with style) */
Maybe font_synthesis(Stream &s)
{
    if (Maybe k = take(s, { "none" }))
        return k;
    std::vector<Value> items;
    std::vector<std::string> seen;
    for (;;) {
        std::string w = word(s);
        if (!is_one_of(w, { "weight", "style", "small-caps", "position", "oblique-only" }))
            break;
        if (std::find(seen.begin(), seen.end(), w) != seen.end()) return std::nullopt;
        seen.push_back(w);
        items.push_back(std::move(*consume_ident(s)));
    }
    if (items.empty())
        return std::nullopt;
    return items.size() == 1 ? std::move(items[0]) : Value::list(ValueKind::List, std::move(items));
}

/* normal | <string> (an OpenType language tag: one to four characters) */
Maybe font_language_override(Stream &s)
{
    if (Maybe k = take(s, { "normal" }))
        return k;
    const Token &t = s.peek();
    if (t.type != TokenType::String || t.value.empty() || t.value.size() > 4)
        return std::nullopt;
    return consume_string(s);
}

bool position_at(Stream &s, const Context &c)
{
    return position_value(s, c, false).has_value();
}

Maybe coord_box(Stream &s)
{
    return take(s, { "content-box", "padding-box", "border-box", "fill-box", "stroke-box", "view-box" });
}

Maybe ray_value(Stream &s, const Context &c)
{
    if (!s.peek().is_function("ray"))
        return std::nullopt;
    size_t at = s.save();
    Stream probe = s;
    Stream inner = probe.block();
    s.block();
    std::string src = s.text_since(at);
    s.consume_ws();
    return ray_function(inner, c, position_at, src);
}

/* none | [ <ray()> | <url> | <basic-shape> ] || <coord-box> */
Maybe offset_path(Stream &s, const Context &c)
{
    if (Maybe k = take(s, { "none" }))
        return k;
    Maybe shape, box;
    for (int i = 0; i < 2; i++) {
        if (!shape) {
            if ((shape = ray_value(s, c))) continue;
            if ((shape = consume_url(s))) continue;
            if ((shape = basic_shape_value(s, c))) continue;
        }
        if (!box && (box = coord_box(s))) continue;
        break;
    }
    if (!shape && !box) return std::nullopt;
    if (!shape) return box;
    if (!box) return shape;
    return Value::list(ValueKind::List, { std::move(*shape), std::move(*box) });
}

/* none | [ <basic-shape> || <shape-box> ] | <image> */
Maybe shape_outside(Stream &s, const Context &c)
{
    if (Maybe k = take(s, { "none" }))
        return k;
    if (Maybe img = consume_image_or_none(s, c))
        return img;
    Maybe shape, box;
    for (int i = 0; i < 2; i++) {
        if (!shape && (shape = basic_shape_value(s, c))) continue;
        if (!box && (box = take(s, { "margin-box", "border-box", "padding-box", "content-box", "half-border-box" }))) continue;
        break;
    }
    if (!shape && !box) return std::nullopt;
    if (!shape) return box;
    if (!box) return shape;
    return Value::list(ValueKind::List, { std::move(*shape), std::move(*box) });
}

/* [ auto | reverse ] || <angle> */
Maybe offset_rotate(Stream &s, const Context &c)
{
    Maybe kw = take(s, { "auto", "reverse" });
    Maybe ang = consume_angle(s, c, UnitlessQuirk::Allow);
    if (!kw) kw = take(s, { "auto", "reverse" });
    if (!kw && !ang) return std::nullopt;
    if (!kw) return ang;
    if (!ang) return kw;
    return Value::list(ValueKind::List, { std::move(*kw), std::move(*ang) });
}

} // namespace

Maybe more_longhand(PropertyId id, Stream &s, const Context &c, bool &handled)
{
    handled = true;
    switch (id) {
    case P::Width: case P::Height: case P::MinWidth: case P::MinHeight: case P::MaxWidth: case P::MaxHeight:
    case P::InlineSize: case P::BlockSize: case P::MinInlineSize: case P::MinBlockSize: case P::MaxInlineSize:
    case P::MaxBlockSize: {
        bool h = false;
        Maybe k = sizing(id, s, h);
        if (h) return k;
        handled = false;
        return std::nullopt;
    }
    case P::Display: {
        bool h = true;
        Maybe v = display_pair(s, h);
        if (h) return v;
        handled = false;
        return std::nullopt;
    }
    case P::AlignContent: return alignment(s, Align::ContentA);
    case P::JustifyContent: return alignment(s, Align::ContentJ);
    case P::AlignSelf: return alignment(s, Align::SelfA);
    case P::JustifySelf: return alignment(s, Align::SelfJ);
    case P::AlignItems: return alignment(s, Align::ItemsA);
    case P::JustifyItems: return alignment(s, Align::ItemsJ);
    case P::OffsetPath: return offset_path(s, c);
    case P::ShapeOutside: return shape_outside(s, c);
    case P::OffsetRotate: return offset_rotate(s, c);
    case P::OffsetDistance: return consume_length_or_percent(s, c, ValueRange::All, UnitlessQuirk::Forbid, AllowCalcSize::Forbid);
    case P::OffsetPosition: {
        if (Maybe k = take(s, { "normal", "auto" })) return k;
        return position_value(s, c, false);
    }
    case P::OffsetAnchor: {
        if (Maybe k = take(s, { "auto" })) return k;
        return position_value(s, c, false);
    }
    case P::TextTransform: return text_transform(s);
    case P::FontSynthesis: return font_synthesis(s);
    case P::FontLanguageOverride: return font_language_override(s);
    default: handled = false; return std::nullopt;
    }
}

} // namespace veyra::css
