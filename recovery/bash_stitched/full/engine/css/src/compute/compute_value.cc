/* One longhand's computed value: see computed.h. Written from css-values-4
 * (4.5 "Computed value" of each type, 10.9 for math functions) and the
 * properties' "Computed value" lines. */
#include "compute_value.h"

#include "../values/consume.h"
#include "colors.h"

#include <cmath>
#include <cstring>
#include <limits>

namespace aperture::css {

namespace {

bool is_dimension(Category c)
{
    return c == Category::Length || c == Category::Angle || c == Category::Time || c == Category::Frequency ||
           c == Category::Resolution;
}

/* calc(75% + 0px) is 75% once the lengths are absolute: zero px terms of a
   sum go (zero percentages stay: they still say "a percentage") */
Value drop_zero_lengths(Value v)
{
    if (v.kind != ValueKind::Math || v.id != ValueId::Calc || v.items.size() != 1)
        return v;
    Value &sum = v.items[0];
    if (sum.kind != ValueKind::MathOp || static_cast<char>(sum.number) != '+')
        return v;
    std::vector<Value> kept;
    for (Value &t : sum.items)
        if (!(t.kind == ValueKind::Numeric && t.unit == Unit::Px && t.number == 0))
            kept.push_back(std::move(t));
    if (kept.empty())
        return Value::numeric(0, Unit::Px);
    if (kept.size() == 1 && kept[0].kind == ValueKind::Numeric)
        return std::move(kept[0]);
    if (kept.size() == 1) {
        sum = std::move(kept[0]);
        return v;
    }
    sum.items = std::move(kept);
    return v;
}

/* a math function's result in the range its context allows (css-values-4
   10.12 "Range checking"; integers round, half towards +infinity) */
Value clamp_to_range(Value v, ValueRange range)
{
    double &n = v.number;
    if (std::isnan(n))
        n = 0;
    switch (range) {
    case ValueRange::All: break;
    case ValueRange::NonNegative: n = std::fmax(n, 0); break;
    case ValueRange::Integer: n = std::floor(n + 0.5); break;
    case ValueRange::NonNegativeInteger: n = std::fmax(std::floor(n + 0.5), 0); break;
    case ValueRange::PositiveInteger: n = std::fmax(std::floor(n + 0.5), 1); break;
    }
    if (range == ValueRange::Integer || range == ValueRange::NonNegativeInteger ||
        range == ValueRange::PositiveInteger)
        if (v.unit == Unit::Number)
            v.unit = Unit::Integer;
    return v;
}

/* <opacity-value>s: "clamped to the range [0, 1]" at computed-value time (css-color-4 11.2) */
bool opacity_like(PropertyId id)
{
    switch (id) {
    case PropertyId::Opacity:
    case PropertyId::FillOpacity:
    case PropertyId::StrokeOpacity:
    case PropertyId::FloodOpacity:
    case PropertyId::StopOpacity:
    case PropertyId::ShapeImageThreshold: return true;
    default: return false;
    }
}

/* 100% - v, as computed: a percentage when v is one, else calc() */
Value from_far_edge(Value v)
{
    if (v.kind == ValueKind::Numeric && v.unit == Unit::Percentage)
        return Value::numeric(100 - v.number, Unit::Percentage);
    Value neg;
    if (v.kind == ValueKind::Numeric) {
        neg = Value::numeric(-v.number, v.unit);
    } else {
        Value inner = v.kind == ValueKind::Math && v.id == ValueId::Calc && v.items.size() == 1 ? v.items[0] : v;
        neg = Value::list(ValueKind::MathOp, { std::move(inner) });
        neg.number = 'n';
    }
    Value sum = Value::list(ValueKind::MathOp, { Value::numeric(100, Unit::Percentage), std::move(neg) });
    sum.number = '+';
    Value calc = Value::list(ValueKind::Math, { std::move(sum) });
    calc.id = ValueId::Calc;
    return math::simplify(std::move(calc));
}

/* one side of a <position>, computed: "a pair of offsets from the top left
   origin, each a computed <length-percentage>" (css-backgrounds-3) */
Value position_component(Value v)
{
    if (v.kind == ValueKind::Keyword) {
        switch (v.id) {
        case ValueId::Left:
        case ValueId::Top: return Value::numeric(0, Unit::Percentage);
        case ValueId::Center: return Value::numeric(50, Unit::Percentage);
        case ValueId::Right:
        case ValueId::Bottom: return Value::numeric(100, Unit::Percentage);
        default: return v;
        }
    }
    if (v.kind == ValueKind::Pair && v.items.size() == 2 && v.items[0].kind == ValueKind::Keyword) {
        ValueId edge = v.items[0].id;
        if (edge == ValueId::Left || edge == ValueId::Top)
            return std::move(v.items[1]);
        if (edge == ValueId::Right || edge == ValueId::Bottom)
            return from_far_edge(std::move(v.items[1]));
    }
    return v;
}

/* the longhands that are one side of a <position> (a list of them), and those that are a whole one */
enum class PositionKind { None, Side, Whole };
PositionKind position_kind(PropertyId id)
{
    switch (id) {
    case PropertyId::BackgroundPositionX:
    case PropertyId::BackgroundPositionY:
    case PropertyId::WebkitMaskPositionX:
    case PropertyId::WebkitMaskPositionY: return PositionKind::Side;
    case PropertyId::ObjectPosition:
    case PropertyId::OffsetPosition:
    case PropertyId::OffsetAnchor: return PositionKind::Whole;
    default: return PositionKind::None;
    }
}

Value compute_position(PropertyId id, Value v)
{
    switch (position_kind(id)) {
    case PositionKind::None: return v;
    case PositionKind::Side:
        if (v.kind == ValueKind::CommaList) {
            for (Value &item : v.items)
                item = position_component(std::move(item));
            return v;
        }
        return position_component(std::move(v));
    case PositionKind::Whole:
        if (v.kind == ValueKind::Pair && v.items.size() == 2 && v.keep_pair)
            for (Value &item : v.items)
                item = position_component(std::move(item));
        return v;
    }
    return v;
}

/* a filter function's computed value (filter-effects-1 "Computed value":
   as specified, with an omitted argument given its default, percentages
   as numbers, and drop-shadow()'s color and blur filled in) */
Value filter_function(Value f)
{
    if (f.kind != ValueKind::Function)
        return f;
    ValueId fn = f.id;
    if (fn == ValueId::DropShadow) {
        if (f.items.size() != 1 || f.items[0].kind != ValueKind::List)
            return f;
        std::vector<Value> &parts = f.items[0].items;
        if (parts.empty() || !is_color(parts[0]))
            parts.insert(parts.begin(), Value::keyword(ValueId::Currentcolor));
        if (parts.size() == 3)
            parts.push_back(Value::numeric(0, Unit::Px));
        return f;
    }
    if (f.items.empty()) {
        if (fn == ValueId::Blur)
            f.items.push_back(Value::numeric(0, Unit::Px));
        else if (fn == ValueId::HueRotate)
            f.items.push_back(Value::numeric(0, Unit::Deg));
        else
            f.items.push_back(Value::numeric(1, Unit::Number));
        return f;
    }
    if (fn == ValueId::Blur || fn == ValueId::HueRotate)
        return f;
    Value &a = f.items[0];
    if (a.kind != ValueKind::Numeric)
        return f;
    double n = a.unit == Unit::Percentage ? a.number / 100 : a.number;
    if (ident_matches(fn, ValueId::Grayscale, ValueId::Invert, ValueId::Opacity, ValueId::Sepia))
        n = std::fmin(n, 1.0);
    a = Value::numeric(std::fmax(n, 0.0), Unit::Number);
    return f;
}

Value compute_filter(PropertyId id, Value v)
{
    if (id != PropertyId::Filter && id != PropertyId::BackdropFilter)
        return v;
    if (v.kind == ValueKind::List)
        for (Value &f : v.items)
            f = filter_function(std::move(f));
    return v;
}

/* a corner shape's computed value: "the corresponding superellipse()"
   (css-borders-4 5.2) */
Value compute_corner_shape(PropertyId id, Value v)
{
    switch (id) {
    case PropertyId::CornerTopLeftShape:
    case PropertyId::CornerTopRightShape:
    case PropertyId::CornerBottomRightShape:
    case PropertyId::CornerBottomLeftShape:
    case PropertyId::CornerStartStartShape:
    case PropertyId::CornerStartEndShape:
    case PropertyId::CornerEndStartShape:
    case PropertyId::CornerEndEndShape: break;
    default: return v;
    }
    if (v.kind != ValueKind::Keyword)
        return v;
    constexpr double inf = std::numeric_limits<double>::infinity();
    double k;
    switch (v.id) {
    case ValueId::Round: k = 1; break;
    case ValueId::Scoop: k = -1; break;
    case ValueId::Bevel: k = 0; break;
    case ValueId::Notch: k = -inf; break;
    case ValueId::Squircle: k = 2; break;
    case ValueId::Square: k = inf; break;
    default: return v;
    }
    Value f = Value::list(ValueKind::Function, { Value::numeric(k, Unit::Number) });
    f.id = ValueId::Superellipse;
    return f;
}

/* the positions inside gradients and basic shapes (radial-gradient(at
   ...), circle(at ...), ray(at ...)): as <position>s compute */
Value compute_inner_positions(Value v)
{
    auto at = [&](size_t x) {
        if (v.items.size() > x + 1 && !(v.items[x].kind == ValueKind::Keyword && v.items[x].id == ValueId::Invalid)) {
            v.items[x] = position_component(std::move(v.items[x]));
            v.items[x + 1] = position_component(std::move(v.items[x + 1]));
        }
    };
    if (v.kind == ValueKind::Gradient &&
        ident_matches(v.id, ValueId::RadialGradient, ValueId::RepeatingRadialGradient, ValueId::ConicGradient,
                      ValueId::RepeatingConicGradient))
        at(6); /* images.cc's kE, kF */
    if (v.kind == ValueKind::Shape) {
        if (v.id == ValueId::Circle)
            at(1);
        else if (v.id == ValueId::Ellipse)
            at(2);
        else if (v.id == ValueId::Ray)
            at(3);
    }
    for (Value &item : v.items)
        if (item.kind == ValueKind::Gradient || item.kind == ValueKind::Shape || item.kind == ValueKind::List ||
            item.kind == ValueKind::CommaList || item.kind == ValueKind::Function)
            item = compute_inner_positions(std::move(item));
    return v;
}

/* font-weight: normal and bold as numbers, bolder and lighter from the
   parent's (css-fonts-4 2.2's table), math clamped to [1, 1000] */
Value compute_font_weight(Value v, const ComputedStyle *parent)
{
    if (v.kind == ValueKind::Numeric) {
        v.number = std::fmin(std::fmax(v.number, 1.0), 1000.0);
        v.unit = Unit::Number;
        return v;
    }
    if (v.kind != ValueKind::Keyword)
        return v;
    double inherited = 400;
    if (parent) {
        const Value &p = parent->get(PropertyId::FontWeight);
        if (p.kind == ValueKind::Numeric)
            inherited = p.number;
    }
    double w;
    switch (v.id) {
    case ValueId::Normal: w = 400; break;
    case ValueId::Bold: w = 700; break;
    case ValueId::Bolder: w = inherited < 350 ? 400 : inherited < 550 ? 700 : inherited < 900 ? 900 : inherited; break;
    case ValueId::Lighter: w = inherited < 100 ? inherited : inherited < 550 ? 100 : inherited < 750 ? 400 : 700; break;
    default: return v;
    }
    return Value::numeric(w, Unit::Number);
}

/* scale: percentages as numbers */
Value compute_scale(Value v)
{
    if (v.kind == ValueKind::Numeric && v.unit == Unit::Percentage)
        return Value::numeric(v.number / 100, Unit::Number);
    if (v.kind == ValueKind::List)
        for (Value &item : v.items)
            item = compute_scale(std::move(item));
    return v;
}

} // namespace

Value ValueComputer::absolute(Value v) const
{
    switch (v.kind) {
    case ValueKind::Numeric: {
        Category c = unit_category(v.unit);
        if (!is_dimension(c))
            return v;
        std::optional<double> f = unit_factor(v.unit, resolver);
        if (!f)
            return v;
        return Value::numeric(v.number * *f, canonical_unit(v.unit));
    }
    case ValueKind::Math: {
        /* leaves first, then the tree comes down as far as it can */
        uint8_t range = v.range;
        for (Value &item : v.items)
            item = absolute(std::move(item));
        Value s = drop_zero_lengths(math::simplify(std::move(v)));
        if (s.kind == ValueKind::Numeric)
            return clamp_to_range(std::move(s), static_cast<ValueRange>(range));
        s.range = range;
        return s;
    }
    case ValueKind::MathOp:
    case ValueKind::List:
    case ValueKind::CommaList:
    case ValueKind::SlashList:
    case ValueKind::Pair:
    case ValueKind::Function:
    case ValueKind::Gradient:
    case ValueKind::Shape:
    case ValueKind::Color:
    case ValueKind::RelativeColor:
    case ValueKind::ColorMix:
        for (Value &item : v.items)
            item = absolute(std::move(item));
        return v;
    default: return v;
    }
}

namespace {

/* the colors in v computed (css-color-4 14); color keywords count where the
   grammar takes a <color> (in_color), so `background` or `mark` elsewhere
   stay keywords. What needs currentcolor that env hasn't got stays as it is. */
Value compute_colors(Value v, const ColorEnv &env, bool in_color)
{
    if (v.kind == ValueKind::Keyword && !in_color)
        return v;
    if (is_color(v)) {
        if (std::optional<Value> c = compute_color(v, env))
            return std::move(*c);
        if (v.kind == ValueKind::Keyword)
            return v;
    }
    bool inner = in_color || v.kind == ValueKind::Gradient ||
                 (v.kind == ValueKind::Function && v.id == ValueId::DropShadow);
    for (Value &item : v.items)
        item = compute_colors(std::move(item), env, inner);
    return v;
}

bool takes_color(PropertyId id)
{
    const char *g = property_info(id).grammar;
    return g && std::strstr(g, "<color>");
}

} // namespace

Value ValueComputer::compute(PropertyId id, Value v, const ComputedStyle &self)
{
    v = absolute(std::move(v));
    if (opacity_like(id) && v.kind == ValueKind::Numeric) {
        double n = v.unit == Unit::Percentage ? v.number / 100 : v.number;
        return Value::numeric(std::isnan(n) ? 0 : std::fmin(std::fmax(n, 0.0), 1.0), Unit::Number);
    }
    v = compute_position(id, std::move(v));
    v = compute_filter(id, std::move(v));
    v = compute_corner_shape(id, std::move(v));
    v = compute_inner_positions(std::move(v));
    if (id == PropertyId::FontWeight)
        v = compute_font_weight(std::move(v), parent);
    if (id == PropertyId::Scale)
        v = compute_scale(std::move(v));
    if (id == PropertyId::LineHeight && v.kind == ValueKind::Numeric && v.unit == Unit::Percentage)
        v = Value::numeric(v.number / 100 * self.font_size(), Unit::Px);
    ColorEnv env;
    env.dark = ctx && ctx->dark;
    std::optional<Value> parent_color;
    if (id == PropertyId::Color) {
        /* currentcolor in `color` is the inherited color */
        if (parent)
            env.currentcolor = &parent->get(PropertyId::Color);
        else
            parent_color = Value::color(0x000000ff);
        if (parent_color)
            env.currentcolor = &*parent_color;
    }
    return compute_colors(std::move(v), env, takes_color(id));
}

std::string resolved_color_text(const ComputedStyle &style, const Value &v, bool dark, PropertyId id)
{
    ColorEnv env;
    env.dark = dark;
    env.currentcolor = &style.get(PropertyId::Color);
    return serialize(compute_colors(v, env, takes_color(id)));
}

} // namespace aperture::css
