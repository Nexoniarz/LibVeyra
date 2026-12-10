/* Grammars written against the specs and checked with WPT's parsing pages (see docs/wpt.md):
   sizing keywords, multi-keyword display, the alignment family, text-transform, font-synthesis. */
#include "longhands.h"
#include "consume.h"
#include "shapes.h"
#include "gradient.h"
#include "color.h"
#include <algorithm>
#include <cctype>

namespace veyra::css {

namespace {

using P = PropertyId;
using V = ValueId;

std::string lower(std::string_view v)
{
    std::string w;
    for (char ch : v) w.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    return w;
}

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

bool palette_mix(Stream &s, const Context &c);

/* <palette> = normal | light | dark | <dashed-ident> | palette-mix() */
bool palette(Stream &s, const Context &c)
{
    if (take(s, { "normal", "light", "dark" })) return true;
    if (consume_dashed_ident(s)) return true;
    return s.peek().is_function("palette-mix") && palette_mix(s, c);
}

/* palette-mix( [ in <space> [ <hue> hue ]? , ]? [ <palette> <pct>? | <pct> <palette> ]# ) */
bool palette_mix(Stream &s, const Context &c)
{
    Stream in = s.block();
    in.consume_ws();
    if (word(in) == "in") {
        if (!valid_interpolation(in) || !consume_comma(in)) return false;
    }
    int n = 0;
    do {
        Maybe lead = consume_percent(in, c, ValueRange::NonNegative);
        if (lead && lead->number > 100) return false;
        if (!palette(in, c)) return false;
        if (!lead) {
            Maybe tail = consume_percent(in, c, ValueRange::NonNegative);
            if (tail && tail->number > 100) return false;
        }
        n++;
    } while (consume_comma(in));
    s.consume_ws();
    return n >= 1 && in.at_end();
}

Maybe list_of(std::vector<Value> items)
{
    if (items.empty()) return std::nullopt;
    return items.size() == 1 ? std::move(items[0]) : Value::list(ValueKind::List, std::move(items));
}

/* the CSS-wide keywords and `default` can't be custom identifiers */
bool reserved(const std::string &w)
{
    return is_one_of(w, { "initial", "inherit", "unset", "default", "revert", "revert-layer", "revert-rule" });
}

/* a run of keywords from a set, each at most once, in any order; `groups` limits a group to one of its members */
Maybe keyword_set(Stream &s, std::initializer_list<const char *> set, size_t min = 1)
{
    std::vector<Value> items;
    std::vector<std::string> seen;
    for (;;) {
        std::string w = word(s);
        if (!is_one_of(w, set) || std::find(seen.begin(), seen.end(), w) != seen.end()) break;
        seen.push_back(w);
        items.push_back(std::move(*consume_ident(s)));
    }
    if (items.size() < min) return std::nullopt;
    return list_of(std::move(items));
}

Maybe range_offset(Stream &s, const Context &c, bool &named)
{
    named = false;
    if (Maybe k = take(s, { "normal" })) return k;
    Maybe name = take(s, { "cover", "contain", "entry", "exit", "entry-crossing", "exit-crossing" });
    Maybe off = consume_length_or_percent(s, c, ValueRange::All, UnitlessQuirk::Forbid, AllowCalcSize::Forbid);
    if (!name) return off;
    named = true;
    if (!off) return name;
    return Value::list(ValueKind::List, { std::move(*name), std::move(*off) });
}

/* a dashed ident or a try-tactic run or a position-area, comma separated */
Maybe position_try_fallbacks(Stream &s)
{
    if (Maybe k = take(s, { "none" })) return k;
    std::vector<Value> alts;
    do {
        std::vector<Value> parts;
        bool dashed = false, tactic = false, area = false;
        for (;;) {
            const Token &t = s.peek();
            std::string w = word(s);
            if (t.type == TokenType::Ident && t.value.size() > 2 && t.value[0] == '-' && t.value[1] == '-') {
                if (dashed || tactic || area) return std::nullopt;
                dashed = true;
                parts.push_back(std::move(*consume_dashed_ident(s)));
            } else if (is_one_of(w, { "flip-block", "flip-inline", "flip-start", "flip-x", "flip-y" })) {
                if (area) return std::nullopt;
                tactic = true;
                for (const Value &v : parts) if (v.kind == ValueKind::Keyword && value_name(v.id) == w) return std::nullopt;
                parts.push_back(std::move(*consume_ident(s)));
            } else if (is_one_of(w, { "left", "right", "top", "bottom", "center", "span-left", "span-right", "span-top", "span-bottom",
                                      "x-start", "x-end", "y-start", "y-end", "span-x-start", "span-x-end", "span-y-start", "span-y-end",
                                      "block-start", "block-end", "inline-start", "inline-end", "span-block-start", "span-block-end",
                                      "span-inline-start", "span-inline-end", "start", "end", "span-start", "span-end", "self-start",
                                      "self-end", "span-self-start", "span-self-end", "x-self-start", "x-self-end", "y-self-start",
                                      "y-self-end", "span-x-self-start", "span-x-self-end", "span-y-self-start", "span-y-self-end",
                                      "block-self-start", "block-self-end", "inline-self-start", "inline-self-end", "span-all" })) {
                if (dashed || tactic || parts.size() >= 2) return std::nullopt;
                area = true;
                parts.push_back(std::move(*consume_ident(s)));
            } else break;
            if (tactic && parts.size() > 3) return std::nullopt;
        }
        if (parts.empty()) return std::nullopt;
        alts.push_back(*list_of(std::move(parts)));
    } while (consume_comma(s));
    return Value::list(ValueKind::CommaList, std::move(alts));
}

Maybe rotate_value(Stream &s, const Context &c)
{
    if (Maybe k = take(s, { "none" })) return k;
    Maybe axis;
    std::vector<Value> items;
    {   /* x y z <angle> */
        size_t at = s.save();
        std::vector<Value> xyz;
        for (int i = 0; i < 3; i++)
            if (Maybe n = consume_number(s, c, ValueRange::All)) xyz.push_back(std::move(*n));
        if (xyz.size() == 3) {
            if (Maybe a = consume_angle(s, c, UnitlessQuirk::Allow)) {
                xyz.push_back(std::move(*a));
                return Value::list(ValueKind::List, std::move(xyz));
            }
            return std::nullopt;
        }
        s.restore(at);
    }
    Maybe ang = consume_angle(s, c, UnitlessQuirk::Allow);
    if (!ang) {
        if ((axis = take(s, { "x", "y", "z" }))) {
            items.push_back(std::move(*axis));
        } else {
            for (int i = 0; i < 3; i++) {
                Maybe n = consume_number(s, c, ValueRange::All);
                if (!n) { if (i == 0) break; return std::nullopt; }
                items.push_back(std::move(*n));
            }
        }
        ang = consume_angle(s, c, UnitlessQuirk::Allow);
        if (!ang) return std::nullopt;
    } else {
        if ((axis = take(s, { "x", "y", "z" }))) items.push_back(std::move(*axis));
        else {
            for (int i = 0; i < 3; i++) {
                Maybe n = consume_number(s, c, ValueRange::All);
                if (!n) { if (i == 0) break; return std::nullopt; }
                items.push_back(std::move(*n));
            }
        }
    }
    items.push_back(std::move(*ang));
    return list_of(std::move(items));
}

Maybe font_variation_settings(Stream &s, const Context &c)
{
    if (Maybe k = take(s, { "normal" })) return k;
    std::vector<Value> items;
    do {
        const Token &t = s.peek();
        if (t.type != TokenType::String || t.value.size() != 4) return std::nullopt;
        for (char ch : t.value) if (ch < 0x20 || ch > 0x7e) return std::nullopt;
        Maybe tag = consume_string(s);
        Maybe n = consume_number(s, c, ValueRange::All);
        if (!tag || !n) return std::nullopt;
        items.push_back(Value::pair(std::move(*tag), std::move(*n), true));
    } while (consume_comma(s));
    return Value::list(ValueKind::CommaList, std::move(items));
}

/* normal | [ stylistic(<ident>) || historical-forms || styleset(<ident>#) || character-variant(<ident>#) || swash(<ident>)
   || ornaments(<ident>) || annotation(<ident>) ] */
Maybe font_variant_alternates(Stream &s)
{
    if (Maybe k = take(s, { "normal" })) return k;
    std::vector<Value> items;
    std::vector<std::string> seen;
    for (;;) {
        const Token &t = s.peek();
        std::string name;
        if (t.type == TokenType::Function) name = lower(t.value);
        else name = word(s);
        bool one = name == "stylistic" || name == "swash" || name == "ornaments" || name == "annotation";
        bool many = name == "styleset" || name == "character-variant";
        if (name != "historical-forms" && !one && !many) break;
        if (std::find(seen.begin(), seen.end(), name) != seen.end()) return std::nullopt;
        seen.push_back(name);
        if (name == "historical-forms") { items.push_back(std::move(*consume_ident(s))); continue; }
        if (t.type != TokenType::Function) return std::nullopt;
        Stream in = s.block();
        in.consume_ws();
        Value v;
        v.kind = ValueKind::Function;
        v.text = name;
        do {
            Maybe id = consume_ident(in);
            if (!id) return std::nullopt;
            v.items.push_back(std::move(*id));
        } while (many && consume_comma(in));
        if (!in.at_end()) return std::nullopt;
        s.consume_ws();
        items.push_back(std::move(v));
    }
    return list_of(std::move(items));
}

/* [ auto | <integer> ]{1,3} */
Maybe hyphenate_limit_chars(Stream &s, const Context &c)
{
    std::vector<Value> items;
    while (items.size() < 3) {
        if (Maybe k = take(s, { "auto" })) { items.push_back(std::move(*k)); continue; }
        if (Maybe n = consume_integer(s, c, 1)) { items.push_back(std::move(*n)); continue; }
        break;
    }
    return list_of(std::move(items));
}

/* vertical-align as css-inline-3 has it: [ first | last ]? || <alignment-baseline> || <baseline-shift> */
Maybe vertical_align(Stream &s, const Context &c)
{
    std::vector<Value> items;
    bool source = false, kw = false, kw2 = false, shift = false;
    for (int i = 0; i < 3; i++) {
        std::string w = word(s);
        if (!source && (w == "first" || w == "last")) { source = true; items.push_back(std::move(*consume_ident(s))); continue; }
        if (is_one_of(w, { "baseline", "sub", "super", "text-top", "text-bottom", "middle", "top", "center", "bottom", "alphabetic",
                           "ideographic", "central", "mathematical" })) {
            if (kw && kw2) break;
            (kw ? kw2 : kw) = true;
            items.push_back(std::move(*consume_ident(s)));
            continue;
        }
        if (!shift) {
            if (Maybe l = consume_length_or_percent(s, c, ValueRange::All, UnitlessQuirk::Allow, AllowCalcSize::Forbid)) {
                shift = true;
                items.push_back(std::move(*l));
                continue;
            }
        }
        break;
    }
    return list_of(std::move(items));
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
    case P::FloodColor: case P::LightingColor: return consume_color(s, c);
    case P::AnimationRangeStart: case P::AnimationRangeEnd: {
        bool named;
        return range_offset(s, c, named);
    }
    case P::PositionTryFallbacks: return position_try_fallbacks(s);
    case P::PositionTryOrder: return take(s, { "normal", "most-width", "most-height", "most-block-size", "most-inline-size" });
    case P::PositionVisibility: {
        if (Maybe k = take(s, { "always" })) return k;
        return keyword_set(s, { "anchors-valid", "anchor-valid", "anchors-visible", "anchor-visible", "no-overflow" });
    }
    case P::AnchorScope: {
        if (Maybe k = take(s, { "none", "all" })) return k;
        std::vector<Value> items;
        do {
            Maybe d = consume_dashed_ident(s);
            if (!d) return std::nullopt;
            items.push_back(std::move(*d));
        } while (consume_comma(s));
        return Value::list(ValueKind::CommaList, std::move(items));
    }
    case P::ViewTransitionClass: {
        if (Maybe k = take(s, { "none" })) return k;
        std::vector<Value> items;
        while (!word(s).empty() && !reserved(word(s)) && word(s) != "none") items.push_back(std::move(*consume_ident(s)));
        return list_of(std::move(items));
    }
    case P::ViewTransitionGroup: {
        if (Maybe k = take(s, { "normal", "contain", "nearest" })) return k;
        if (reserved(word(s)) || word(s).empty()) return std::nullopt;
        return consume_ident(s);
    }
    case P::TextSizeAdjust: {
        if (Maybe k = take(s, { "none", "auto" })) return k;
        return consume_percent(s, c, ValueRange::NonNegative);
    }
    case P::TextEmphasisPosition: {
        /* [ over | under ] && [ right | left ]? , or auto */
        if (Maybe k = take(s, { "auto" })) return k;
        Maybe v = take(s, { "over", "under" });
        Maybe h = take(s, { "left", "right" });
        if (!v) v = take(s, { "over", "under" });
        if (!v && h) return std::nullopt;
        if (!v) return std::nullopt;
        if (!h) return v;
        return Value::list(ValueKind::List, { std::move(*v), std::move(*h) });
    }
    case P::TextUnderlinePosition: {
        if (Maybe k = take(s, { "auto" })) return k;
        Maybe a = take(s, { "from-font", "under" });
        Maybe b = take(s, { "left", "right" });
        if (!a) a = take(s, { "from-font", "under" });
        if (!a && !b) return std::nullopt;
        std::vector<Value> items;
        if (a) items.push_back(std::move(*a));
        if (b) items.push_back(std::move(*b));
        return list_of(std::move(items));
    }
    case P::HyphenateCharacter: {
        if (Maybe k = take(s, { "auto" })) return k;
        return consume_string(s);
    }
    case P::ScrollSnapAlign: {
        std::vector<Value> items;
        for (int i = 0; i < 2; i++) {
            Maybe k = take(s, { "none", "start", "end", "center" });
            if (!k) break;
            items.push_back(std::move(*k));
        }
        return list_of(std::move(items));
    }
    case P::LetterSpacing: case P::WordSpacing: {
        if (Maybe k = take(s, { "normal" })) return k;
        return consume_length_or_percent(s, c, ValueRange::All, UnitlessQuirk::Forbid, AllowCalcSize::Forbid);
    }
    case P::BaselineShift: {
        if (Maybe k = take(s, { "baseline", "sub", "super", "top", "center", "bottom" })) return k;
        return consume_length_or_percent(s, c, ValueRange::All, UnitlessQuirk::Allow, AllowCalcSize::Forbid);
    }
    case P::FontPalette: {
        if (Maybe k = take(s, { "normal", "light", "dark" })) return k;
        if (Maybe d = consume_dashed_ident(s)) return d;
        const Token &t = s.peek();
        if (t.type == TokenType::Function && t.is_function("palette-mix")) {
            size_t at = s.save();
            Stream probe = s;
            if (!palette_mix(probe, c)) return std::nullopt;
            s.block();
            Value v; v.kind = ValueKind::Shape; v.text = s.text_since(at);
            s.consume_ws();
            return v;
        }
        return std::nullopt;
    }
    case P::Rotate: return rotate_value(s, c);
    case P::FontVariantAlternates: return font_variant_alternates(s);
    case P::TextOverflow: {
        std::vector<Value> items;
        for (int i = 0; i < 2; i++) {
            Maybe k = take(s, { "clip", "ellipsis" });
            if (!k) k = consume_string(s);
            if (!k) break;
            items.push_back(std::move(*k));
        }
        return list_of(std::move(items));
    }
    case P::Size: {
        if (Maybe k = take(s, { "auto" })) return k;
        std::vector<Value> items;
        for (int i = 0; i < 2; i++) {
            Maybe l = consume_length(s, c, ValueRange::NonNegative);
            if (!l) break;
            items.push_back(std::move(*l));
        }
        if (!items.empty()) return list_of(std::move(items));
        /* <page-size> || [ portrait | landscape ], either first; serialized size first */
        auto page_name = [&] { return take(s, { "a5", "a4", "a3", "b5", "b4", "jis-b5", "jis-b4", "letter", "legal", "ledger" }); };
        Maybe name = page_name();
        Maybe orient = take(s, { "portrait", "landscape" });
        if (!name && orient) name = page_name();
        if (!name) return orient;
        if (!orient) return name;
        return Value::list(ValueKind::List, { std::move(*name), std::move(*orient) });
    }
    case P::HyphenateLimitChars: return hyphenate_limit_chars(s, c);
    case P::VerticalAlign: return vertical_align(s, c);
    case P::FontVariationSettings: return font_variation_settings(s, c);
    case P::MarginTrim: {
        if (Maybe k = take(s, { "none" })) return k;
        Maybe v = keyword_set(s, { "block", "block-start", "block-end" });
        if (v && v->kind == ValueKind::List && v->items.size() > 2) return std::nullopt;
        return v;
    }
    case P::Orphans: case P::Widows: return consume_integer(s, c, 1);
    case P::FontSynthesis: return font_synthesis(s);
    case P::FontLanguageOverride: return font_language_override(s);
    default: handled = false; return std::nullopt;
    }
}

} // namespace veyra::css
