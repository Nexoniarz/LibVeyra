/* One longhand's computed value: see computed.h. Written from css-values-4
 * (4.5 "Computed value" of each type, 10.9 for math functions) and the
 * properties' "Computed value" lines. */
#include "compute_value.h"

#include "../values/consume.h"
#include "colors.h"

#include <algorithm>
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
    /* simplify() may hand back the sum bare, without its calc() */
    bool wrapped = v.kind == ValueKind::Math && v.id == ValueId::Calc && v.items.size() == 1;
    Value &sum = wrapped ? v.items[0] : v;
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
    /* -x, with a sum's terms each negated (as Blink does), so that
       100% - (1% + 20px) comes down to 99% - 20px */
    auto negate = [](Value x) {
        if (x.kind == ValueKind::Numeric)
            return Value::numeric(-x.number, x.unit);
        if (x.kind == ValueKind::MathOp && static_cast<char>(x.number) == 'n' && x.items.size() == 1)
            return std::move(x.items[0]);
        Value n = Value::list(ValueKind::MathOp, { std::move(x) });
        n.number = 'n';
        return n;
    };
    Value inner = v.kind == ValueKind::Math && v.id == ValueId::Calc && v.items.size() == 1 ? v.items[0] : v;
    std::vector<Value> terms { Value::numeric(100, Unit::Percentage) };
    if (inner.kind == ValueKind::MathOp && static_cast<char>(inner.number) == '+')
        for (Value &t : inner.items)
            terms.push_back(negate(std::move(t)));
    else
        terms.push_back(negate(std::move(inner)));
    Value sum = Value::list(ValueKind::MathOp, std::move(terms));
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

/* a + b as a computed <length-percentage> */
Value add_lengths(Value a, Value b)
{
    auto inner = [](Value v) {
        return v.kind == ValueKind::Math && v.id == ValueId::Calc && v.items.size() == 1 ? std::move(v.items[0])
                                                                                          : std::move(v);
    };
    Value sum = Value::list(ValueKind::MathOp, { inner(std::move(a)), inner(std::move(b)) });
    sum.number = '+';
    Value calc = Value::list(ValueKind::Math, { std::move(sum) });
    calc.id = ValueId::Calc;
    return drop_zero_lengths(math::simplify(std::move(calc)));
}

/* rect() and xywh() compute to the equivalent inset() (css-shapes-1 3.1.1:
   "the computed value ... is the equivalent inset()"); auto in rect() is
   0% on its side */
Value rect_to_inset(Value v)
{
    std::vector<Value> &it = v.items;
    Value sides[4];
    if (v.id == ValueId::Rect) {
        auto edge = [](Value x, bool far) {
            if (x.is(ValueId::Auto))
                return Value::numeric(0, Unit::Percentage);
            return far ? drop_zero_lengths(from_far_edge(std::move(x))) : std::move(x);
        };
        sides[0] = edge(std::move(it[0]), false);
        sides[1] = edge(std::move(it[1]), true);
        sides[2] = edge(std::move(it[2]), true);
        sides[3] = edge(std::move(it[3]), false);
    } else { /* xywh(x y w h): top y, right 100% - x - w, bottom 100% - y - h, left x */
        sides[0] = it[1];
        sides[1] = drop_zero_lengths(from_far_edge(add_lengths(it[0], it[2])));
        sides[2] = drop_zero_lengths(from_far_edge(add_lengths(it[1], it[3])));
        sides[3] = it[0];
    }
    for (int i = 0; i < 4; i++)
        it[i] = std::move(sides[i]);
    v.id = ValueId::Inset;
    return v;
}

/* a shape() point's keywords as percentages (a computed <position>);
   hline/vline's x-start, y-end... too */
Value shape_coordinate(Value v)
{
    if (v.kind == ValueKind::Keyword) {
        if (v.id == ValueId::XStart || v.id == ValueId::YStart)
            return Value::numeric(0, Unit::Percentage);
        if (v.id == ValueId::XEnd || v.id == ValueId::YEnd)
            return Value::numeric(100, Unit::Percentage);
    }
    return position_component(std::move(v));
}

Value shape_point(Value p)
{
    if (p.kind == ValueKind::Pair && p.items.size() == 2)
        for (Value &x : p.items)
            x = shape_coordinate(std::move(x));
    return p;
}

Value compute_shape_function(Value v)
{
    if (v.id == ValueId::Shape && v.items.size() >= 2) {
        v.items[1] = shape_point(std::move(v.items[1]));
        for (size_t i = 2; i < v.items.size(); i++) {
            Value &c = v.items[i];
            if (c.kind != ValueKind::List || c.number != 0 || c.items.empty()) /* "by" stays as written */
                continue;
            if (c.id == ValueId::Hline || c.id == ValueId::Vline)
                c.items[0] = shape_coordinate(std::move(c.items[0]));
            else
                c.items[0] = shape_point(std::move(c.items[0]));
            if (c.id == ValueId::Curve || c.id == ValueId::Smooth)
                for (size_t k = 1; k < c.items.size(); k++)
                    if (c.items[k].kind == ValueKind::List && !c.items[k].items.empty())
                        c.items[k].items[0] = shape_point(std::move(c.items[k].items[0]));
        }
        return v;
    }
    if ((v.id == ValueId::Rect || v.id == ValueId::Xywh) && v.items.size() == 12)
        return rect_to_inset(std::move(v));
    return v;
}

Value compute_shapes(Value v)
{
    if (v.kind == ValueKind::Shape)
        return compute_shape_function(std::move(v));
    if (v.kind == ValueKind::List || v.kind == ValueKind::CommaList)
        for (Value &item : v.items)
            item = compute_shapes(std::move(item));
    return v;
}

/* a + b as a computed <length-percentage> */
Value add_lengths(Value a, Value b)
{
    auto inner = [](Value v) {
        return v.kind == ValueKind::Math && v.id == ValueId::Calc && v.items.size() == 1 ? std::move(v.items[0])
                                                                                          : std::move(v);
    };
    Value sum = Value::list(ValueKind::MathOp, { inner(std::move(a)), inner(std::move(b)) });
    sum.number = '+';
    Value calc = Value::list(ValueKind::Math, { std::move(sum) });
    calc.id = ValueId::Calc;
    return drop_zero_lengths(math::simplify(std::move(calc)));
}

/* rect() and xywh() compute to the equivalent inset() (css-shapes-1 3.1.1:
   "the computed value ... is the equivalent inset()"); auto in rect() is
   0% on its side */
Value rect_to_inset(Value v)
{
    std::vector<Value> &it = v.items;
    Value sides[4];
    if (v.id == ValueId::Rect) {
        auto edge = [](Value x, bool far) {
            if (x.is(ValueId::Auto))
                return Value::numeric(0, Unit::Percentage);
            return far ? drop_zero_lengths(from_far_edge(std::move(x))) : std::move(x);
        };
        sides[0] = edge(std::move(it[0]), false);
        sides[1] = edge(std::move(it[1]), true);
        sides[2] = edge(std::move(it[2]), true);
        sides[3] = edge(std::move(it[3]), false);
    } else { /* xywh(x y w h): top y, right 100% - x - w, bottom 100% - y - h, left x */
        sides[0] = it[1];
        sides[1] = drop_zero_lengths(from_far_edge(add_lengths(it[0], it[2])));
        sides[2] = drop_zero_lengths(from_far_edge(add_lengths(it[1], it[3])));
        sides[3] = it[0];
    }
    for (int i = 0; i < 4; i++)
        it[i] = std::move(sides[i]);
    v.id = ValueId::Inset;
    return v;
}

/* a shape() point's keywords as percentages (a computed <position>);
   hline/vline's x-start, y-end... too */
Value shape_coordinate(Value v)
{
    if (v.kind == ValueKind::Keyword) {
        if (v.id == ValueId::XStart || v.id == ValueId::YStart)
            return Value::numeric(0, Unit::Percentage);
        if (v.id == ValueId::XEnd || v.id == ValueId::YEnd)
            return Value::numeric(100, Unit::Percentage);
    }
    return position_component(std::move(v));
}

Value shape_point(Value p)
{
    if (p.kind == ValueKind::Pair && p.items.size() == 2)
        for (Value &x : p.items)
            x = shape_coordinate(std::move(x));
    return p;
}

Value compute_shape_function(Value v)
{
    if (v.id == ValueId::Shape && v.items.size() >= 2) {
        v.items[1] = shape_point(std::move(v.items[1]));
        for (size_t i = 2; i < v.items.size(); i++) {
            Value &c = v.items[i];
            if (c.kind != ValueKind::List || c.number != 0 || c.items.empty()) /* "by" stays as written */
                continue;
            if (c.id == ValueId::Hline || c.id == ValueId::Vline)
                c.items[0] = shape_coordinate(std::move(c.items[0]));
            else
                c.items[0] = shape_point(std::move(c.items[0]));
            if (c.id == ValueId::Curve || c.id == ValueId::Smooth)
                for (size_t k = 1; k < c.items.size(); k++)
                    if (c.items[k].kind == ValueKind::List && !c.items[k].items.empty())
                        c.items[k].items[0] = shape_point(std::move(c.items[k].items[0]));
        }
        return v;
    }
    if ((v.id == ValueId::Rect || v.id == ValueId::Xywh) && v.items.size() == 12)
        return rect_to_inset(std::move(v));
    return v;
}

Value compute_shapes(Value v)
{
    if (v.kind == ValueKind::Shape)
        return compute_shape_function(std::move(v));
    if (v.kind == ValueKind::List || v.kind == ValueKind::CommaList)
        for (Value &item : v.items)
            item = compute_shapes(std::move(item));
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

/* font-style: an oblique angle from math clamped to [-90deg, 90deg]
   (css-fonts-4 2.4), and oblique 0deg is normal, as when written so */
Value compute_font_style(Value v)
{
    if (v.kind != ValueKind::List || v.items.size() != 2 || !v.items[0].is(ValueId::Oblique))
        return v;
    Value &a = v.items[1];
    if (a.kind != ValueKind::Numeric || a.unit != Unit::Deg)
        return v;
    a.number = std::fmin(std::fmax(std::isnan(a.number) ? 0 : a.number, -90.0), 90.0);
    if (a.number == 0)
        return Value::keyword(ValueId::Normal);
    return v;
}

/* vertical-align: a zero shift is baseline (css-inline-3's shorthand,
   whose baseline-shift 0 is its initial value) */
Value compute_vertical_align(Value v)
{
    if (v.kind == ValueKind::Numeric && v.number == 0 && v.unit != Unit::Percentage)
        return Value::keyword(ValueId::Baseline);
    return v;
}

/* grid-lanes-direction: the axis, then fill-reverse before track-reverse
   (the order WPT's computed values read back; specified keeps the author's) */
Value compute_grid_lanes_direction(Value v)
{
    if (v.kind != ValueKind::List)
        return v;
    auto rank = [](const Value &k) { return k.is(ValueId::TrackReverse) ? 2 : k.is(ValueId::FillReverse) ? 1 : 0; };
    std::stable_sort(v.items.begin(), v.items.end(),
                     [&](const Value &a, const Value &b) { return rank(a) < rank(b); });
    return v;
}

/* cross-fade()s anywhere in v: their percentages from math clamped to [0%, 100%] */
Value compute_cross_fades(Value v)
{
    if (v.kind == ValueKind::Function && v.id == ValueId::CrossFade)
        for (Value &item : v.items)
            if (item.kind == ValueKind::List && item.items.size() == 2 && item.items[1].is_numeric())
                item.items[1].number = std::fmin(std::fmax(item.items[1].number, 0.0), 100.0);
    for (Value &item : v.items)
        item = compute_cross_fades(std::move(item));
    return v;
}

/* font-size's keywords (css-fonts-4 2.5): the absolute sizes as Chrome
   has them for a 16px medium, larger and smaller a ratio of 1.2 from the
   parent's (Chrome's); math waits for math-depth */
Value compute_font_size_keyword(Value v, double parent_px)
{
    if (v.kind != ValueKind::Keyword)
        return v;
    double px;
    switch (v.id) {
    case ValueId::XxSmall: px = 9; break;
    case ValueId::XSmall: px = 10; break;
    case ValueId::Small: px = 13; break;
    case ValueId::Medium: px = 16; break;
    case ValueId::Large: px = 18; break;
    case ValueId::XLarge: px = 24; break;
    case ValueId::XxLarge: px = 32; break;
    case ValueId::XxxLarge:
    case ValueId::WebkitXxxLarge: px = 48; break;
    case ValueId::Larger: px = parent_px * 1.2; break;
    case ValueId::Smaller: px = parent_px / 1.2; break;
    default: return v;
    }
    return Value::numeric(px, Unit::Px);
}

/* small rules from the properties' "Computed value" lines and WPT's
   computed-value tests, one property each */

/* line widths snap as border widths do (css-backgrounds-4 3.4): to whole
   device pixels, down, but never from above 0 to 0 */
Value snap_line_width(Value v, double dpr)
{
    if (v.kind != ValueKind::Numeric || v.unit != Unit::Px || v.number <= 0)
        return v;
    double d = v.number * dpr;
    v.number = (d < 1 ? 1 : std::floor(d)) / dpr;
    return v;
}

bool line_width_property(PropertyId id)
{
    switch (id) {
    case PropertyId::BorderTopWidth:
    case PropertyId::BorderRightWidth:
    case PropertyId::BorderBottomWidth:
    case PropertyId::BorderLeftWidth:
    case PropertyId::OutlineWidth:
    case PropertyId::ColumnRuleWidth: return true;
    default: return false;
    }
}

/* font-feature-settings, font-variation-settings: a tag set more than once
   keeps its last value, and the tags are sorted (as WPT reads them back) */
Value compute_font_settings(Value v)
{
    if (v.kind != ValueKind::CommaList)
        return v;
    auto tag = [](const Value &x) -> const std::string & {
        return x.kind == ValueKind::List && !x.items.empty() ? x.items[0].text : x.text;
    };
    std::vector<Value> kept;
    for (auto it = v.items.rbegin(); it != v.items.rend(); ++it)
        if (std::none_of(kept.begin(), kept.end(), [&](const Value &k) { return tag(k) == tag(*it); }))
            kept.push_back(std::move(*it));
    std::stable_sort(kept.begin(), kept.end(), [&](const Value &a, const Value &b) { return tag(a) < tag(b); });
    v.items = std::move(kept);
    return v;
}

/* linear()'s computed value: every stop with its input (css-easing-2 3.1.2:
   the first at 0%, the last at 100% or the largest before it, inputs never
   going back, those left out spread evenly between their neighbours) */
Value linear_points(Value f)
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    auto pct = [&](const Value &x) {
        Value s = x.kind == ValueKind::Math ? math::simplify(x) : x;
        return s.kind == ValueKind::Numeric ? s.number : nan;
    };
    std::vector<std::pair<double, double>> points; /* input, output */
    double largest = std::numeric_limits<double>::lowest();
    size_t n = f.items.size();
    for (size_t i = 0; i < n; i++) {
        const Value &stop = f.items[i];
        if (stop.kind != ValueKind::List || stop.items.empty())
            return f;
        double output = stop.items[0].number;
        points.push_back({ nan, output });
        if (stop.items.size() > 1) {
            points.back().first = largest = std::max(largest, pct(stop.items[1]));
            if (stop.items.size() > 2) {
                largest = std::max(largest, pct(stop.items[2]));
                points.push_back({ largest, output });
            }
        } else if (i == 0) {
            points.back().first = largest = 0;
        } else if (i == n - 1) {
            points.back().first = std::max(100.0, largest);
        }
    }
    size_t upper = 0;
    for (size_t i = 1; i < points.size(); i++) {
        if (!std::isnan(points[i].first))
            continue;
        if (i > upper) {
            upper = i + 1;
            while (upper < points.size() && std::isnan(points[upper].first))
                upper++;
        }
        points[i].first = points[i - 1].first + (points[upper].first - points[i - 1].first) / double(upper - (i - 1));
    }
    std::vector<Value> items;
    for (auto &[input, output] : points)
        items.push_back(Value::list(ValueKind::List,
                                    { Value::numeric(output, Unit::Number), Value::numeric(input, Unit::Percentage) }));
    f.items = std::move(items);
    return f;
}

/* step-start and step-end are steps(1, start) and steps(1) */
Value compute_easing(Value v)
{
    if (v.kind == ValueKind::CommaList) {
        for (Value &item : v.items)
            item = compute_easing(std::move(item));
        return v;
    }
    if (v.kind == ValueKind::Function && v.id == ValueId::Linear)
        return linear_points(std::move(v));
    if (v.is(ValueId::StepStart) || v.is(ValueId::StepEnd)) {
        std::vector<Value> items { Value::numeric(1, Unit::Integer) };
        if (v.id == ValueId::StepStart)
            items.push_back(Value::keyword(ValueId::Start));
        Value f = Value::list(ValueKind::Function, std::move(items));
        f.id = ValueId::Steps;
        return f;
    }
    return v;
}

/* contain: size layout style paint is strict, layout style paint content */
Value compute_contain(Value v)
{
    if (v.kind != ValueKind::List)
        return v;
    bool size = false, layout = false, style = false, paint = false;
    for (const Value &k : v.items) {
        if (k.is(ValueId::Size))
            size = true;
        else if (k.is(ValueId::Layout))
            layout = true;
        else if (k.is(ValueId::Style))
            style = true;
        else if (k.is(ValueId::Paint))
            paint = true;
        else
            return v;
    }
    if (layout && style && paint)
        return Value::keyword(size ? ValueId::Strict : ValueId::Content);
    return v;
}

/* offset-rotate: reverse is auto turned 180deg (motion-1) */
Value compute_offset_rotate(Value v)
{
    if (v.is(ValueId::Reverse))
        return Value::list(ValueKind::List, { Value::keyword(ValueId::Auto), Value::numeric(180, Unit::Deg) });
    if (v.kind == ValueKind::List && v.items.size() == 2 && v.items[0].is(ValueId::Reverse) &&
        v.items[1].kind == ValueKind::Numeric && v.items[1].unit == Unit::Deg) {
        v.items[0] = Value::keyword(ValueId::Auto);
        v.items[1].number += 180;
    }
    return v;
}

/* a List less the keyword that goes without saying; one left is itself */
Value drop_default(Value v, ValueId keyword)
{
    if (v.kind != ValueKind::List)
        return v;
    std::erase_if(v.items, [&](const Value &k) { return k.is(keyword); });
    if (v.items.size() == 1)
        return std::move(v.items[0]);
    return v;
}

/* hyphenate-limit-chars: a third value equal to the second, then a second
   that is auto, go without saying */
Value compute_hyphenate_limit_chars(Value v)
{
    if (v.kind != ValueKind::List)
        return v;
    if (v.items.size() == 3 && v.items[2] == v.items[1])
        v.items.pop_back();
    if (v.items.size() == 2 && v.items[1].is(ValueId::Auto))
        v.items.pop_back();
    if (v.items.size() == 1)
        return std::move(v.items[0]);
    return v;
}

/* the keyword in v (alone or in a List) replaced by r */
Value replace_keyword(Value v, ValueId keyword, const Value &r)
{
    if (v.is(keyword))
        return r;
    for (Value &item : v.items)
        if (item.is(keyword))
            item = r;
    return v;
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
        if (c == Category::Percent && percent_px)
            return Value::numeric(v.number / 100 * *percent_px, Unit::Px);
        if (!is_dimension(c))
            return v;
        std::optional<double> f = unit_factor(v.unit, resolver);
        if (!f)
            return v;
        return Value::numeric(v.number * *f, canonical_unit(v.unit));
    }
    case ValueKind::Math: {
        if (v.id == ValueId::SiblingIndex)
            return Value::numeric(sibling_index, Unit::Integer);
        if (v.id == ValueId::SiblingCount)
            return Value::numeric(sibling_count, Unit::Integer);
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
                 (v.kind == ValueKind::Function &&
                  ident_matches(v.id, ValueId::DropShadow, ValueId::Image, ValueId::CrossFade));
    for (Value &item : v.items)
        item = compute_colors(std::move(item), env, inner);
    return v;
}

/* whether the property's grammar takes a <color> somewhere, directly or
   through a type made of one (<paint>, shadows, gap rule colors) */
bool takes_color(PropertyId id)
{
    const PropertyInfo &info = property_info(id);
    const char *g = info.grammar;
    if (!g) { /* no spec data (-webkit-text-fill-color...): by its name */
        return info.name.size() > 6 && info.name.ends_with("-color");
    }
    for (const char *t : { "<color>", "<paint>", "<shadow>", "<spread-shadow>", "<line-color-list>",
                           "<auto-line-color-list>", "<gap-rule-list>", "<gap-auto-rule-list>", "<'color'>",
                           "<'border-top-color'>" })
        if (std::strstr(g, t))
            return true;
    return false;
}

} // namespace

Value ValueComputer::compute(PropertyId id, Value v, const ComputedStyle &self)
{
    double parent_font = parent ? parent->font_size() : 16;
    if (id == PropertyId::FontSize)
        percent_px = parent_font;
    else if (id == PropertyId::LineHeight)
        percent_px = self.font_size();
    else
        percent_px.reset();
    v = absolute(std::move(v));
    percent_px.reset();
    if (id == PropertyId::FontSize)
        v = compute_font_size_keyword(std::move(v), parent_font);
    if (opacity_like(id) && v.kind == ValueKind::Numeric) {
        double n = v.unit == Unit::Percentage ? v.number / 100 : v.number;
        return Value::numeric(std::isnan(n) ? 0 : std::fmin(std::fmax(n, 0.0), 1.0), Unit::Number);
    }
    v = compute_position(id, std::move(v));
    v = compute_filter(id, std::move(v));
    v = compute_corner_shape(id, std::move(v));
    v = compute_inner_positions(std::move(v));
    v = compute_shapes(std::move(v));
    v = compute_cross_fades(std::move(v));
    if (id == PropertyId::FontWeight)
        v = compute_font_weight(std::move(v), parent);
    if (id == PropertyId::Scale)
        v = compute_scale(std::move(v));
    if (id == PropertyId::FontStyle)
        v = compute_font_style(std::move(v));
    if (id == PropertyId::VerticalAlign)
        v = compute_vertical_align(std::move(v));
    if (id == PropertyId::GridLanesDirection)
        v = compute_grid_lanes_direction(std::move(v));
    switch (id) {
    case PropertyId::FontFeatureSettings:
    case PropertyId::FontVariationSettings: v = compute_font_settings(std::move(v)); break;
    case PropertyId::TransitionTimingFunction:
    case PropertyId::AnimationTimingFunction: v = compute_easing(std::move(v)); break;
    case PropertyId::Contain: v = compute_contain(std::move(v)); break;
    case PropertyId::OffsetRotate: v = compute_offset_rotate(std::move(v)); break;
    case PropertyId::CaretColor: v = drop_default(std::move(v), ValueId::Auto); break;
    case PropertyId::TextFit: v = drop_default(std::move(v), ValueId::Consistent); break;
    case PropertyId::TextEmphasisPosition: v = drop_default(std::move(v), ValueId::Right); break;
    case PropertyId::HyphenateLimitChars: v = compute_hyphenate_limit_chars(std::move(v)); break;
    case PropertyId::ScrollMarkerGroup: /* before and after mean their links mode */
        if (v.is(ValueId::Before) || v.is(ValueId::After))
            v = Value::list(ValueKind::List, { std::move(v), Value::keyword(ValueId::Links) });
        break;
    case PropertyId::FontSizeAdjust: { /* from-font: the font's own aspect; without metrics, the
                                          fallbacks' (ic 1em, the others 0.5em as WPT has them) */
        bool ic = v.kind == ValueKind::Pair && !v.items.empty() &&
                  (v.items[0].is(ValueId::IcWidth) || v.items[0].is(ValueId::IcHeight));
        v = replace_keyword(std::move(v), ValueId::FromFont, Value::numeric(ic ? 1 : 0.5, Unit::Number));
        break;
    }
    case PropertyId::LetterSpacing: /* 0 is normal (css-text-4) */
        if (v.kind == ValueKind::Numeric && v.number == 0 && v.unit == Unit::Px)
            v = Value::keyword(ValueId::Normal);
        break;
    case PropertyId::WordSpacing: /* normal is 0 */
        if (v.is(ValueId::Normal))
            v = Value::numeric(0, Unit::Px);
        break;
    case PropertyId::TextAlign: /* match-parent: the parent's, start and end by its direction */
        if (v.is(ValueId::MatchParent)) {
            Value p = parent ? parent->get(PropertyId::TextAlign) : Value::keyword(ValueId::Start);
            bool rtl = parent && parent->direction().rtl;
            if (p.is(ValueId::Start))
                p = Value::keyword(rtl ? ValueId::Right : ValueId::Left);
            else if (p.is(ValueId::End))
                p = Value::keyword(rtl ? ValueId::Left : ValueId::Right);
            v = std::move(p);
        }
        break;
    default:
        if (line_width_property(id))
            v = snap_line_width(std::move(v), ctx ? ctx->device_pixel_ratio : 1);
        break;
    }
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

Value resolved_colors(const ComputedStyle &style, const Value &v, bool dark, PropertyId id)
{
    ColorEnv env;
    env.dark = dark;
    env.currentcolor = &style.get(PropertyId::Color);
    return compute_colors(v, env, takes_color(id));
}

std::string resolved_color_text(const ComputedStyle &style, const Value &v, bool dark, PropertyId id)
{
    return serialize(resolved_colors(style, v, dark, id));
}

} // namespace aperture::css
