/* Properties the specs have and Blink (at our revision) doesn't, listed in
 * scripts/css_spec_extras.py. Our own, from each spec's grammar (W3C
 * webref) and checked against WPT's parsing tests, which win where the two
 * differ (border-clip takes normal, not none).
 *
 * Lists of keywords keep the order they're written in, as WPT expects. */
#include "spec_only.h"

#include "color.h"
#include "consume.h"

namespace veyra::css {

namespace {

using P = PropertyId;
using V = ValueId;

template <typename F> Maybe comma_separated(Stream &s, F item)
{
    std::vector<Value> items;
    do {
        Maybe v = item(s);
        if (!v)
            return std::nullopt;
        items.push_back(std::move(*v));
    } while (consume_comma(s));
    return Value::list(ValueKind::CommaList, std::move(items));
}

Maybe keyword_list(std::vector<Value> items)
{
    if (items.empty())
        return std::nullopt;
    return Value::list(ValueKind::List, std::move(items));
}

/* none | [ first || [ force-end | allow-end ] || last ] */
Maybe hanging_punctuation(Stream &s)
{
    if (Maybe none = consume_ident_of(s, V::None))
        return none;
    bool first = false, end = false, last = false;
    std::vector<Value> items;
    for (;;) {
        ValueId id = s.peek_id();
        bool &seen = id == V::First ? first : id == V::Last ? last : end;
        if (!ident_matches(id, V::First, V::Last, V::ForceEnd, V::AllowEnd) || seen)
            break;
        seen = true;
        items.push_back(*consume_ident(s));
    }
    return keyword_list(std::move(items));
}

/* none | [ space | ideographic-space ] && auto-phrase? */
Maybe word_space_transform(Stream &s)
{
    if (Maybe none = consume_ident_of(s, V::None))
        return none;
    bool space = false, phrase = false;
    std::vector<Value> items;
    for (;;) {
        ValueId id = s.peek_id();
        bool &seen = id == V::AutoPhrase ? phrase : space;
        if (!ident_matches(id, V::Space, V::IdeographicSpace, V::AutoPhrase) || seen)
            break;
        seen = true;
        items.push_back(*consume_ident(s));
    }
    if (!space)
        return std::nullopt;
    return keyword_list(std::move(items));
}

/* [ from-image || <resolution> ] && snap? */
Maybe image_resolution(Stream &s, const Context &ctx)
{
    std::vector<Value> items;
    Maybe snap = consume_ident_of(s, V::Snap);
    if (snap)
        items.push_back(std::move(*snap));
    bool from_image = false, resolution = false;
    for (;;) {
        if (!from_image && s.peek_id() == V::FromImage) {
            items.push_back(*consume_ident(s));
            from_image = true;
        } else if (Maybe r = resolution ? std::nullopt : consume_resolution(s, ctx)) {
            items.push_back(std::move(*r));
            resolution = true;
        } else {
            break;
        }
    }
    if (!from_image && !resolution)
        return std::nullopt;
    if (!snap)
        if (Maybe after = consume_ident_of(s, V::Snap))
            items.push_back(std::move(*after));
    return keyword_list(std::move(items));
}

/* auto || <integer [1,inf]>, written integer first */
Maybe max_lines(Stream &s, const Context &ctx)
{
    Maybe automatic, count;
    for (int i = 0; i < 2; i++) {
        if (!automatic && (automatic = consume_ident_of(s, V::Auto)))
            continue;
        if (!count && (count = consume_integer(s, ctx, 1)))
            continue;
        break;
    }
    std::vector<Value> items;
    if (count)
        items.push_back(std::move(*count));
    if (automatic)
        items.push_back(std::move(*automatic));
    if (items.size() == 1)
        return std::move(items[0]);
    return keyword_list(std::move(items));
}

/* [ none | <length>{1,2} ]# */
Maybe shadow_offset(Stream &s, const Context &ctx)
{
    if (Maybe none = consume_ident_of(s, V::None))
        return none;
    Maybe x = consume_length(s, ctx, ValueRange::All);
    if (!x)
        return std::nullopt;
    Maybe y = consume_length(s, ctx, ValueRange::All);
    if (!y)
        return x;
    return Value::list(ValueKind::List, { std::move(*x), std::move(*y) });
}

/* normal | [ <length-percentage [0,inf]> | <flex> ]+ */
Maybe border_clip(Stream &s, const Context &ctx)
{
    if (Maybe normal = consume_ident_of(s, V::Normal))
        return normal;
    std::vector<Value> items;
    for (;;) {
        Maybe v = consume_flex(s, ctx, ValueRange::NonNegative);
        if (!v)
            v = consume_length_or_percent(s, ctx, ValueRange::NonNegative);
        if (!v)
            break;
        items.push_back(std::move(*v));
    }
    return keyword_list(std::move(items));
}

/* <length-percentage [0,inf]>{1,2} [ / <length-percentage [0,inf]>{1,2} ]?
   onto two corners, each a Pair of its horizontal and vertical radii */
bool side_radius(Stream &s, const Context &ctx, P shorthand, std::vector<Longhand> &out)
{
    auto radii = [&](Maybe (&r)[2]) {
        for (int i = 0; i < 2 && s.peek().type != TokenType::Delimiter; i++)
            if (!(r[i] = consume_length_or_percent(s, ctx, ValueRange::NonNegative)))
                break;
        if (!r[0])
            return false;
        if (!r[1])
            r[1] = r[0];
        return true;
    };
    Maybe h[2], v[2];
    if (!radii(h))
        return false;
    if (consume_slash(s)) {
        if (!radii(v))
            return false;
    } else {
        v[0] = h[0], v[1] = h[1];
    }
    const PropertyInfo &info = property_info(shorthand);
    for (int i = 0; i < 2; i++)
        add_longhand(out, info.longhands[i], shorthand, Value::pair(std::move(*h[i]), std::move(*v[i]), false));
    return true;
}

/* <'min-width'> <'min-height'>? (and max-): the second is the first when left out */
bool size_pair(Stream &s, const Context &ctx, P shorthand, std::vector<Longhand> &out)
{
    const PropertyInfo &info = property_info(shorthand);
    LocalContext local;
    Maybe width = parse_longhand(info.longhands[0], s, ctx, local);
    if (!width)
        return false;
    Maybe height = s.at_end() ? width : parse_longhand(info.longhands[1], s, ctx, local);
    if (!height)
        return false;
    add_longhand(out, info.longhands[0], shorthand, std::move(*width));
    add_longhand(out, info.longhands[1], shorthand, std::move(*height));
    return true;
}

/* css-text-4 text-autospace: normal | auto | no-autospace
   | [ ideograph-alpha || ideograph-numeric || punctuation ] || [ insert | replace ],
   kept in that order (as WPT reads it back) */
Maybe autospace(Stream &s, bool keywords_alone)
{
    if (keywords_alone)
        if (Maybe k = consume_ident_of(s, V::Normal, V::Auto))
            return k;
    if (Maybe k = consume_ident_of(s, V::NoAutospace))
        return k;
    bool alpha = false, numeric = false, punct = false;
    ValueId mode = V::Invalid;
    for (;;) {
        ValueId id = s.peek_id();
        if (id == V::IdeographAlpha && !alpha)
            alpha = true;
        else if (id == V::IdeographNumeric && !numeric)
            numeric = true;
        else if (id == V::Punctuation && !punct)
            punct = true;
        else if ((id == V::Insert || id == V::Replace) && mode == V::Invalid)
            mode = id;
        else
            break;
        consume_ident(s);
    }
    std::vector<Value> parts;
    if (alpha)
        parts.push_back(Value::keyword(V::IdeographAlpha));
    if (numeric)
        parts.push_back(Value::keyword(V::IdeographNumeric));
    if (punct)
        parts.push_back(Value::keyword(V::Punctuation));
    if (mode != V::Invalid)
        parts.push_back(Value::keyword(mode));
    if (parts.empty())
        return std::nullopt;
    if (parts.size() == 1)
        return std::move(parts[0]);
    return Value::list(ValueKind::List, std::move(parts));
}

/* css-text-4 <spacing-trim> */
Maybe spacing_trim(Stream &s)
{
    return consume_ident_of(s, V::SpaceAll, V::Normal, V::SpaceFirst, V::TrimStart, V::TrimBoth, V::TrimAll);
}

/* text-spacing: none | auto | <spacing-trim> || <autospace> */
bool text_spacing(Stream &s, std::vector<Longhand> &out)
{
    Value trim = Value::keyword(V::Normal), space = Value::keyword(V::Normal); /* left out: initial */
    if (Maybe k = consume_ident_of(s, V::None, V::Auto)) {
        trim = Value::keyword(k->id == V::None ? V::SpaceAll : V::Auto);
        space = Value::keyword(k->id == V::None ? V::NoAutospace : V::Auto);
    } else {
        bool have_trim = false, have_space = false;
        for (int i = 0; i < 2 && !s.at_end(); i++) {
            /* normal before a <spacing-trim> is <autospace>'s (normal trim-start) */
            if (i == 0 && s.peek_id() == V::Normal) {
                size_t save = s.save();
                consume_ident(s);
                bool trim_next = s.peek_id() != V::Normal && spacing_trim(s).has_value();
                s.restore(save);
                if (trim_next) {
                    space = *consume_ident(s);
                    have_space = true;
                    continue;
                }
            }
            if (!have_trim)
                if (Maybe t = spacing_trim(s)) {
                    trim = std::move(*t);
                    have_trim = true;
                    continue;
                }
            if (!have_space) {
                /* normal here is <spacing-trim>'s, taken above when it could be */
                Maybe a = s.peek_id() == V::Normal ? consume_ident(s) : autospace(s, false);
                if (a) {
                    space = std::move(*a);
                    have_space = true;
                    continue;
                }
            }
            return false;
        }
        if (!have_trim && !have_space)
            return false;
    }
    add_longhand(out, P::TextSpacingTrim, P::TextSpacing, std::move(trim));
    add_longhand(out, P::TextAutospace, P::TextSpacing, std::move(space));
    return true;
}


Maybe by_name(Stream &s, std::initializer_list<const char *> names)
{
    std::vector<ValueId> ids;
    for (const char *n : names) {
        ValueId v = value_by_name(n);
        if (v != ValueId::Invalid) ids.push_back(v);
    }
    return consume_ident_of_list(s, ids);
}

/* a run of the given keywords, each once, in any order */
Maybe keyword_run(Stream &s, std::initializer_list<const char *> names)
{
    std::vector<Value> items;
    for (;;) {
        Maybe k = by_name(s, names);
        if (!k) break;
        for (const Value &v : items)
            if (v.id == k->id) return std::nullopt;
        items.push_back(std::move(*k));
    }
    return keyword_list(std::move(items));
}

/* text-decoration-inset: auto | <length-percentage>{1,2} */
Maybe decoration_inset(Stream &s, const Context &ctx)
{
    if (Maybe k = consume_ident_of(s, V::Auto))
        return k;
    Maybe a = consume_length_or_percent(s, ctx, ValueRange::All, UnitlessQuirk::Allow, AllowCalcSize::Forbid);
    if (!a)
        return std::nullopt;
    Maybe b = consume_length_or_percent(s, ctx, ValueRange::All, UnitlessQuirk::Allow, AllowCalcSize::Forbid);
    if (!b)
        return a;
    return Value::pair(std::move(*a), std::move(*b), true);
}

Maybe block_step_size(Stream &s, const Context &ctx)
{
    if (Maybe k = consume_ident_of(s, V::None))
        return k;
    return consume_length(s, ctx, ValueRange::NonNegative, UnitlessQuirk::Allow);
}

/* line-clamp: none | [ <integer [1,inf]> || <'block-ellipsis'> ] -webkit-legacy? */
bool line_clamp(Stream &s, const Context &ctx, std::vector<Longhand> &out)
{
    PropertyId sh = P::LineClamp;
    if (Maybe none = consume_ident_of(s, V::None)) {
        add_longhand(out, P::MaxLines, sh, Value::keyword(V::None));
        add_longhand(out, P::BlockEllipsis, sh, Value::keyword(V::NoEllipsis));
        add_longhand(out, P::Continue, sh, Value::keyword(V::Auto));
        return true;
    }
    Maybe count, ellipsis;
    int ellipses = 0;
    for (int i = 0; i < 4; i++) {
        if (!count && (count = consume_integer(s, ctx, 1))) continue;
        if (ellipses < 2) {
            if (Maybe k = consume_ident_of(s, V::NoEllipsis, V::Ellipsis, V::Auto)) { ellipsis = std::move(k); ellipses++; continue; }
            if (Maybe str = consume_string(s)) { ellipsis = std::move(str); ellipses++; continue; }
        }
        break;
    }
    if (!count && !ellipsis)
        return false;
    bool legacy = consume_ident_of(s, V::WebkitLegacy).has_value();
    add_longhand(out, P::MaxLines, sh, count ? std::move(*count) : Value::keyword(V::None));
    add_longhand(out, P::BlockEllipsis, sh, ellipsis ? std::move(*ellipsis) : Value::keyword(V::NoEllipsis));
    add_longhand(out, P::Continue, sh, Value::keyword(legacy ? V::WebkitLegacy : V::Auto));
    return true;
}

/* block-step: <'block-step-size'> || <'block-step-insert'> || <'block-step-align'> || <'block-step-round'> */
bool block_step(Stream &s, const Context &ctx, std::vector<Longhand> &out)
{
    PropertyId sh = P::BlockStep;
    Maybe size, insert, align, round;
    for (int i = 0; i < 4; i++) {
        if (!size && (size = block_step_size(s, ctx))) continue;
        if (!insert && (insert = by_name(s, { "margin-box", "padding-box", "content-box" }))) continue;
        if (!align && (align = by_name(s, { "auto", "center", "start", "end" }))) continue;
        if (!round && (round = by_name(s, { "up", "down", "nearest" }))) continue;
        break;
    }
    if (!size && !insert && !align && !round)
        return false;
    add_longhand(out, P::BlockStepSize, sh, size ? std::move(*size) : Value::keyword(V::None));
    add_longhand(out, P::BlockStepInsert, sh, insert ? std::move(*insert) : Value::keyword(V::MarginBox));
    add_longhand(out, P::BlockStepAlign, sh, align ? std::move(*align) : Value::keyword(V::Auto));
    add_longhand(out, P::BlockStepRound, sh, round ? std::move(*round) : Value::keyword(V::Up));
    return true;
}

/* ---- properties Blink has whose grammars we hadn't written: SVG geometry, text-emphasis, corner
   shapes, gap decorations, timelines, legacy page-break-*, and a few -webkit- ones ---- */

/* <corner-shape-value> = round | scoop | bevel | notch | square | squircle | superellipse(<number> | infinity | -infinity) */
Maybe corner_shape_value(Stream &s, const Context &ctx)
{
    if (Maybe k = consume_ident_of(s, V::Round, V::Scoop, V::Bevel, V::Notch, V::Square, V::Squircle))
        return k;
    if (s.peek_function() != V::Superellipse)
        return std::nullopt;
    size_t at = s.save();
    Stream in = s.block();
    in.consume_ws();
    Maybe arg = consume_ident_of(in, V::Infinity, V::MinusInfinity);
    if (!arg)
        arg = consume_number(in, ctx, ValueRange::All);
    in.consume_ws();
    if (!arg || !in.at_end()) {
        s.restore(at);
        return std::nullopt;
    }
    s.consume_ws();
    Value f;
    f.kind = ValueKind::Function;
    f.id = V::Superellipse;
    f.items.push_back(std::move(*arg));
    return f;
}

/* text-emphasis-style: none | [ [ filled | open ] || [ dot | circle | double-circle | triangle | sesame ] ] | <string> */
Maybe emphasis_style(Stream &s)
{
    if (Maybe k = consume_ident_of(s, V::None))
        return k;
    if (Maybe str = consume_string(s))
        return str;
    Maybe fill, shape;
    for (int i = 0; i < 2; i++) {
        if (!fill && (fill = consume_ident_of(s, V::Filled, V::Open))) continue;
        if (!shape && (shape = consume_ident_of(s, V::Dot, V::Circle, V::DoubleCircle, V::Triangle, V::Sesame))) continue;
        break;
    }
    if (!fill && !shape)
        return std::nullopt;
    std::vector<Value> items;
    if (fill) items.push_back(std::move(*fill));
    if (shape) items.push_back(std::move(*shape));
    if (items.size() == 1) return std::move(items[0]);
    return Value::list(ValueKind::List, std::move(items));
}

/* math-depth: auto-add | add(<integer>) | <integer> */
Maybe math_depth(Stream &s, const Context &ctx)
{
    if (Maybe k = consume_ident_of(s, V::AutoAdd))
        return k;
    if (s.peek_function() == V::Add) {
        size_t at = s.save();
        Stream in = s.block();
        in.consume_ws();
        Maybe n = consume_integer(in, ctx);
        in.consume_ws();
        if (!n || !in.at_end()) { s.restore(at); return std::nullopt; }
        s.consume_ws();
        Value f;
        f.kind = ValueKind::Function;
        f.id = V::Add;
        f.items.push_back(std::move(*n));
        return f;
    }
    return consume_integer(s, ctx);
}

/* [ block | inline | x | y ]# */
Maybe timeline_axes(Stream &s)
{
    return comma_separated(s, [](Stream &t) { return consume_ident_of(t, V::Block, V::Inline, V::X, V::Y); });
}

/* <lp> | the axis keywords of a -webkit-*-origin-x/y */
Maybe origin_component(Stream &s, const Context &ctx, V lo, V hi)
{
    if (Maybe k = consume_ident_of(s, lo, V::Center, hi))
        return k;
    return consume_length_or_percent(s, ctx, ValueRange::All);
}

/* -webkit-box-reflect: none | [ above | below | left | right ] <length-percentage>? */
Maybe box_reflect(Stream &s, const Context &ctx)
{
    if (Maybe k = consume_ident_of(s, V::None))
        return k;
    Maybe dir = consume_ident_of(s, V::Above, V::Below, V::Left, V::Right);
    if (!dir)
        return std::nullopt;
    Maybe off = consume_length_or_percent(s, ctx, ValueRange::All);
    if (!off) return dir;
    return Value::list(ValueKind::List, { std::move(*dir), std::move(*off) });
}

/* ---- shorthands ---- */

void all_longhands(PropertyId id, const Value &v, std::vector<Longhand> &out)
{
    const PropertyInfo &info = property_info(id);
    for (size_t i = 0; i < info.n_longhands; i++)
        add_longhand(out, info.longhands[i], id, v);
}

/* corner-shape: 1 to 4 values, like border-radius' corners (tl, tr, br, bl); the two-corner shorthands: 1 or 2 */
bool corner_shapes(PropertyId id, Stream &s, const Context &ctx, std::vector<Longhand> &out)
{
    std::vector<Value> v;
    while (!s.at_end() && v.size() < 4) {
        Maybe c = corner_shape_value(s, ctx);
        if (!c) return false;
        v.push_back(std::move(*c));
    }
    const PropertyInfo &info = property_info(id);
    if (v.empty() || !s.at_end() || v.size() > info.n_longhands) return false;
    if (info.n_longhands == 4) {
        if (v.size() < 2) v.push_back(v[0]);
        if (v.size() < 3) v.push_back(v[0]);
        if (v.size() < 4) v.push_back(v[1]);
    } else if (v.size() < 2) {
        v.push_back(v[0]);
    }
    for (size_t i = 0; i < info.n_longhands; i++)
        add_longhand(out, info.longhands[i], id, v[i]);
    return true;
}

/* the rule-inset family: <length-percentage> [ <length-percentage> ]?; longhands ending in -start take
   the first value, those ending in -end the second (or the first) */
bool rule_insets(PropertyId id, Stream &s, const Context &ctx, std::vector<Longhand> &out)
{
    Maybe a = consume_length_or_percent(s, ctx, ValueRange::All);
    if (!a) return false;
    Maybe b = consume_length_or_percent(s, ctx, ValueRange::All);
    if (!s.at_end()) return false;
    const PropertyInfo &info = property_info(id);
    for (size_t i = 0; i < info.n_longhands; i++) {
        std::string_view n = property_name(info.longhands[i]);
        bool end = n.size() >= 4 && n.substr(n.size() - 4) == "-end";
        add_longhand(out, info.longhands[i], id, end && b ? *b : *a);
    }
    return true;
}

/* rule / row-rule: <width> || <style> || <color>, each to the column- and row- longhands it has */
bool rule_shorthand(PropertyId id, Stream &s, const Context &ctx, std::vector<Longhand> &out)
{
    LocalContext local;
    Maybe w, st, c;
    while (!s.at_end()) {
        size_t at = s.save();
        if (!w && (w = parse_longhand(P::ColumnRuleWidth, s, ctx, local))) continue;
        s.restore(at);
        if (!st && (st = parse_longhand(P::ColumnRuleStyle, s, ctx, local))) continue;
        s.restore(at);
        if (!c && (c = parse_longhand(P::ColumnRuleColor, s, ctx, local))) continue;
        s.restore(at);
        return false;
    }
    if (!w && !st && !c) return false;
    const PropertyInfo &info = property_info(id);
    for (size_t i = 0; i < info.n_longhands; i++) {
        std::string_view n = property_name(info.longhands[i]);
        const Maybe &v = n.ends_with("-width") ? w : n.ends_with("-style") ? st : c;
        add_longhand(out, info.longhands[i], id, v ? *v : Value::implicit_initial());
    }
    return true;
}

/* scroll-timeline: [ <name> <axis>? ]#; view-timeline: [ <name> [ <axis> || <inset> ]? ]# */
bool timeline_shorthand(PropertyId id, Stream &s, const Context &ctx, std::vector<Longhand> &out)
{
    bool view = id == P::ViewTimeline;
    std::vector<Value> names, axes, insets;
    LocalContext local;
    do {
        Maybe name = consume_ident_of(s, V::None);
        if (!name) name = consume_dashed_ident(s);
        if (!name) return false;
        Maybe axis, inset;
        for (int i = 0; i < 2; i++) {
            if (!axis && (axis = consume_ident_of(s, V::Block, V::Inline, V::X, V::Y))) continue;
            size_t at = s.save();
            if (view && !inset && s.peek().type != TokenType::Comma && !s.at_end() &&
                (inset = parse_longhand(P::ViewTimelineInset, s, ctx, local)))
                continue;
            s.restore(at);
            break;
        }
        names.push_back(std::move(*name));
        axes.push_back(axis ? std::move(*axis) : Value::keyword(V::Block));
        if (inset && inset->kind == ValueKind::CommaList && inset->items.size() == 1) inset = inset->items[0];
        insets.push_back(inset ? std::move(*inset) : Value::keyword(V::Auto));
    } while (consume_comma(s));
    if (!s.at_end()) return false;
    add_longhand(out, view ? P::ViewTimelineName : P::ScrollTimelineName, id, Value::list(ValueKind::CommaList, std::move(names)));
    add_longhand(out, view ? P::ViewTimelineAxis : P::ScrollTimelineAxis, id, Value::list(ValueKind::CommaList, std::move(axes)));
    if (view) add_longhand(out, P::ViewTimelineInset, id, Value::list(ValueKind::CommaList, std::move(insets)));
    return true;
}

} // namespace

Maybe spec_only_longhand(PropertyId id, Stream &s, const Context &ctx, bool &ported)
{
    switch (id) {
    case P::Cx: case P::Cy: case P::X: case P::Y: case P::StrokeDashoffset:
        return consume_length_or_percent(s, ctx, ValueRange::All, UnitlessQuirk::Allow);
    case P::R: return consume_length_or_percent(s, ctx, ValueRange::NonNegative, UnitlessQuirk::Allow);
    case P::StrokeMiterlimit: return consume_number(s, ctx, ValueRange::NonNegative);
    case P::MathDepth: return math_depth(s, ctx);
    case P::TextEmphasisStyle: return emphasis_style(s);
    case P::ScrollTimelineAxis: case P::ViewTimelineAxis: return timeline_axes(s);
    case P::CornerTopLeftShape: case P::CornerTopRightShape: case P::CornerBottomRightShape: case P::CornerBottomLeftShape:
    case P::CornerStartStartShape: case P::CornerStartEndShape: case P::CornerEndStartShape: case P::CornerEndEndShape:
        return corner_shape_value(s, ctx);
    case P::ColumnRuleInsetCapStart: case P::ColumnRuleInsetCapEnd: case P::ColumnRuleInsetJunctionStart:
    case P::ColumnRuleInsetJunctionEnd: case P::RowRuleInsetCapStart: case P::RowRuleInsetCapEnd:
    case P::RowRuleInsetJunctionStart: case P::RowRuleInsetJunctionEnd:
        return consume_length_or_percent(s, ctx, ValueRange::All);
    case P::RowRuleColor: case P::RowRuleStyle: case P::RowRuleWidth: {
        LocalContext local;
        return parse_longhand(id == P::RowRuleColor ? P::ColumnRuleColor : id == P::RowRuleStyle ? P::ColumnRuleStyle : P::ColumnRuleWidth,
                              s, ctx, local);
    }
    case P::InterestDelayStart: case P::InterestDelayEnd:
        if (Maybe k = consume_ident_of(s, V::Normal)) return k;
        return consume_time(s, ctx, ValueRange::NonNegative);
    case P::ReadingOrder: return consume_integer(s, ctx);
    case P::WebkitWritingMode: return consume_ident_of(s, V::HorizontalTb, V::VerticalRl, V::VerticalLr);
    case P::WebkitMaskBoxImageSlice: case P::WebkitMaskBoxImageOutset: {
        LocalContext local;
        return parse_longhand(id == P::WebkitMaskBoxImageSlice ? P::BorderImageSlice : P::BorderImageOutset, s, ctx, local);
    }
    case P::AppRegion: return consume_ident_of(s, V::None, V::Drag, V::NoDrag);
    case P::WebkitBoxFlex: return consume_number(s, ctx, ValueRange::All);
    case P::WebkitBoxOrdinalGroup: return consume_integer(s, ctx, 1);
    case P::WebkitBoxReflect: return box_reflect(s, ctx);
    case P::WebkitTransformOriginX: case P::WebkitPerspectiveOriginX: return origin_component(s, ctx, V::Left, V::Right);
    case P::WebkitTransformOriginY: case P::WebkitPerspectiveOriginY: return origin_component(s, ctx, V::Top, V::Bottom);
    case P::WebkitTransformOriginZ: return consume_length(s, ctx, ValueRange::All);
    case P::HangingPunctuation: return hanging_punctuation(s);
    case P::TextDecorationInset: return decoration_inset(s, ctx);
    case P::TextDecorationSkipSpaces: {
        if (Maybe k = by_name(s, { "none", "all" })) return k;
        return keyword_run(s, { "start", "end" });
    }
    case P::TextAutospaceSize: return consume_number(s, ctx, ValueRange::All);
    case P::WhiteSpaceTrim: {
        if (Maybe k = by_name(s, { "none" })) return k;
        return keyword_run(s, { "discard-before", "discard-after", "discard-inner" });
    }
    case P::WrapInside: return by_name(s, { "auto", "avoid" });
    case P::RubyMerge: return by_name(s, { "separate", "merge", "auto" });
    case P::BlockStepSize: return block_step_size(s, ctx);
    case P::BlockStepInsert: return by_name(s, { "margin-box", "padding-box", "content-box" });
    case P::BlockStepAlign: return by_name(s, { "auto", "center", "start", "end" });
    case P::BlockStepRound: return by_name(s, { "up", "down", "nearest" });
    case P::TextAutospace: return autospace(s, true);
    case P::ObjectFit: { /* fill | none | [contain | cover] || scale-down; contain scale-down is scale-down */
        if (Maybe k = consume_ident_of(s, V::Fill, V::None))
            return k;
        Maybe fit, scale;
        for (int i = 0; i < 2; i++) {
            if (!fit && (fit = consume_ident_of(s, V::Contain, V::Cover)))
                continue;
            if (!scale && (scale = consume_ident_of(s, V::ScaleDown)))
                continue;
            break;
        }
        if (!fit && !scale)
            return std::nullopt;
        if (!scale)
            return fit;
        if (!fit || fit->is(V::Contain))
            return scale;
        return Value::list(ValueKind::List, { std::move(*fit), std::move(*scale) });
    }
    case P::TextSpacingTrim:
        if (Maybe k = consume_ident_of(s, V::Auto))
            return k;
        return spacing_trim(s);
    case P::TextAlignAll:
        return consume_ident_of(s, V::Start, V::End, V::Left, V::Right, V::Center, V::Justify, V::MatchParent);
    case P::TextGroupAlign: return consume_ident_of(s, V::None, V::Start, V::End, V::Left, V::Right, V::Center);
    case P::WordSpaceTransform: return word_space_transform(s);
    case P::HyphenateLimitLines:
        if (Maybe k = consume_ident_of(s, V::NoLimit))
            return k;
        return consume_integer(s, ctx, 0);
    case P::MaxLines: return max_lines(s, ctx);
    case P::Continue: return consume_ident_of(s, V::Normal, V::Discard, V::Collapse, V::WebkitLegacy);
    case P::BlockEllipsis:
        if (Maybe k = consume_ident_of(s, V::NoEllipsis, V::Ellipsis))
            return k;
        return consume_string(s);
    case P::FontSynthesisPosition: return consume_ident_of(s, V::Auto, V::None);
    case P::ImageResolution: return image_resolution(s, ctx);
    case P::FitTolerance:
        if (Maybe k = consume_ident_of(s, V::Normal, V::Infinite))
            return k;
        return consume_length_or_percent(s, ctx, ValueRange::NonNegative);
    case P::BoxShadowColor: return comma_separated(s, [&](Stream &t) { return consume_color(t, ctx); });
    case P::BoxShadowOffset: return comma_separated(s, [&](Stream &t) { return shadow_offset(t, ctx); });
    case P::BoxShadowBlur:
        return comma_separated(s, [&](Stream &t) { return consume_length(t, ctx, ValueRange::NonNegative); });
    case P::BoxShadowSpread:
        return comma_separated(s, [&](Stream &t) { return consume_length(t, ctx, ValueRange::All); });
    case P::BoxShadowPosition:
        return comma_separated(s, [](Stream &t) { return consume_ident_of(t, V::Outset, V::Inset); });
    case P::BorderTopClip:
    case P::BorderRightClip:
    case P::BorderBottomClip:
    case P::BorderLeftClip: return border_clip(s, ctx);
    default: ported = false; return std::nullopt;
    }
}

bool spec_only_shorthand(PropertyId id, Stream &s, const Context &ctx, std::vector<Longhand> &out, bool &ported)
{
    switch (id) {
    case P::BorderClip: {
        Maybe v = border_clip(s, ctx);
        if (!v)
            return false;
        const PropertyInfo &info = property_info(id);
        for (size_t i = 0; i < info.n_longhands; i++)
            add_longhand(out, info.longhands[i], id, *v);
        return true;
    }
    case P::BorderTopRadius:
    case P::BorderRightRadius:
    case P::BorderBottomRadius:
    case P::BorderLeftRadius:
    case P::BorderBlockStartRadius:
    case P::BorderBlockEndRadius:
    case P::BorderInlineStartRadius:
    case P::BorderInlineEndRadius: return side_radius(s, ctx, id, out);
    case P::MinSize:
    case P::MaxSize: return size_pair(s, ctx, id, out);
    case P::TextSpacing: return text_spacing(s, out);
    case P::LineClamp: return line_clamp(s, ctx, out);
    case P::BlockStep: return block_step(s, ctx, out);
    case P::Marker: {
        Maybe v = consume_ident_of(s, V::None);
        if (!v) v = consume_url(s);
        if (!v || !s.at_end()) return false;
        all_longhands(id, *v, out);
        return true;
    }
    case P::TextEmphasis: { /* <style> || <color> */
        Maybe st, col;
        while (!s.at_end()) {
            size_t at = s.save();
            if (!st && (st = emphasis_style(s))) continue;
            s.restore(at);
            if (!col && (col = consume_color(s, ctx))) continue;
            return false;
        }
        if (!st && !col) return false;
        add_longhand(out, P::TextEmphasisStyle, id, st ? *st : Value::implicit_initial());
        add_longhand(out, P::TextEmphasisColor, id, col ? *col : Value::implicit_initial());
        return true;
    }
    case P::TextBox: { /* normal | <text-box-trim> || <text-box-edge> */
        LocalContext local;
        if (Maybe n = consume_ident_of(s, V::Normal)) {
            if (!s.at_end()) return false;
            add_longhand(out, P::TextBoxTrim, id, Value::keyword(V::None));
            add_longhand(out, P::TextBoxEdge, id, Value::keyword(V::Auto));
            return true;
        }
        Maybe trim, edge;
        while (!s.at_end()) {
            size_t at = s.save();
            if (!trim && (trim = parse_longhand(P::TextBoxTrim, s, ctx, local)) && !trim->is(V::None)) continue;
            s.restore(at);
            trim.reset();
            if (!edge && (edge = parse_longhand(P::TextBoxEdge, s, ctx, local))) continue;
            return false;
        }
        if (!trim && !edge) return false;
        add_longhand(out, P::TextBoxTrim, id, trim ? *trim : Value::keyword(V::TrimBoth));
        add_longhand(out, P::TextBoxEdge, id, edge ? *edge : Value::keyword(V::Auto));
        return true;
    }
    case P::PageBreakBefore: case P::PageBreakAfter: case P::PageBreakInside: {
        bool inside = id == P::PageBreakInside;
        Maybe k = inside ? consume_ident_of(s, V::Auto, V::Avoid) : consume_ident_of(s, V::Auto, V::Left, V::Right, V::Always, V::Avoid);
        if (!k || !s.at_end()) return false;
        Value v = k->is(V::Always) ? Value::keyword(V::Page) : *k;
        all_longhands(id, v, out);
        return true;
    }
    case P::WebkitColumnBreakBefore: case P::WebkitColumnBreakAfter: case P::WebkitColumnBreakInside: {
        bool inside = id == P::WebkitColumnBreakInside;
        Maybe k = inside ? consume_ident_of(s, V::Auto, V::Avoid) : consume_ident_of(s, V::Auto, V::Always, V::Avoid);
        if (!k || !s.at_end()) return false;
        all_longhands(id, k->is(V::Always) ? Value::keyword(V::Column) : *k, out);
        return true;
    }
    case P::ScrollTimeline: case P::ViewTimeline: return timeline_shorthand(id, s, ctx, out);
    case P::CornerShape: case P::CornerTopShape: case P::CornerRightShape: case P::CornerBottomShape: case P::CornerLeftShape:
    case P::CornerBlockStartShape: case P::CornerBlockEndShape: case P::CornerInlineStartShape: case P::CornerInlineEndShape:
        return corner_shapes(id, s, ctx, out);
    case P::Rule: case P::RowRule: return rule_shorthand(id, s, ctx, out);
    case P::RuleColor: case P::RuleStyle: case P::RuleWidth: {
        LocalContext local;
        Maybe v = parse_longhand(id == P::RuleColor ? P::ColumnRuleColor : id == P::RuleStyle ? P::ColumnRuleStyle : P::ColumnRuleWidth, s, ctx, local);
        if (!v || !s.at_end()) return false;
        all_longhands(id, *v, out);
        return true;
    }
    case P::RuleBreak: case P::RuleVisibilityItems: {
        LocalContext local;
        const PropertyInfo &info = property_info(id);
        if (!info.n_longhands) return false;
        Maybe v = parse_longhand(info.longhands[0], s, ctx, local);
        if (!v || !s.at_end()) return false;
        all_longhands(id, *v, out);
        return true;
    }
    case P::ColumnRuleInset: case P::ColumnRuleInsetCap: case P::ColumnRuleInsetJunction: case P::ColumnRuleInsetStart:
    case P::ColumnRuleInsetEnd: case P::RowRuleInset: case P::RowRuleInsetCap: case P::RowRuleInsetJunction:
    case P::RowRuleInsetStart: case P::RowRuleInsetEnd: case P::RuleInset: case P::RuleInsetCap: case P::RuleInsetJunction:
    case P::RuleInsetStart: case P::RuleInsetEnd:
        return rule_insets(id, s, ctx, out);
    case P::InterestDelay: {
        auto one = [&]() -> Maybe {
            if (Maybe k = consume_ident_of(s, V::Normal)) return k;
            return consume_time(s, ctx, ValueRange::NonNegative);
        };
        Maybe a = one();
        if (!a) return false;
        Maybe b = s.at_end() ? std::nullopt : one();
        if (!s.at_end()) return false;
        add_longhand(out, P::InterestDelayStart, id, *a);
        add_longhand(out, P::InterestDelayEnd, id, b ? *b : *a);
        return true;
    }
    default: ported = false; return false;
    }
}

} // namespace veyra::css
