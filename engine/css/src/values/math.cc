/* Math functions: calc(), min(), max(), clamp(), round(), mod(), rem(),
 * the trigonometric and exponential functions, abs() and sign().
 *
 * The grammar (which functions, how many arguments, terms, the whitespace
 * rule around + and -, the depth limit) is ported from Chromium's Blink,
 * third_party/blink/renderer/core/css/css_math_expression_node.cc at
 * 281b1cd8e528 (branch 8078), CSSMathExpressionNodeParser. Copyright 2011,
 * 2012 Google Inc., BSD-3-Clause: engine/css/LICENSE.webkit.
 *
 * Types, simplification and serialization are written from css-values-4
 * (10.7 "Type checking", 10.10 "Simplification", 10.11 "Serialization"),
 * which Blink implements across its node classes.
 *
 * calc-size() is Blink's ParseCalcSize and DetermineCalcSizeCategory, its
 * `size` a Keyword leaf (a length); a calc-size() stands at the top or as
 * another's basis, never inside other math.
 *
 * anchor() and anchor-size() are Blink's ParseAnchorQuery (allowed where
 * the property says: math::AllowAnchor, AllowAnchorSize): a Math node whose
 * items are the anchor name (CustomIdent), the side or size (a Keyword or
 * a percentage) and the fallback (a <length-percentage>), each a Keyword
 * Invalid when left out. Their type is a length. */
#include "consume.h"

#include <algorithm>
#include <cmath>

namespace aperture::css {

namespace {

constexpr int kMaxDepth = 100; /* Blink's kMaxExpressionDepth */

/* css-values-4 types: an exponent per base type, and a percent hint */
enum Base { kLength, kAngle, kTime, kFrequency, kResolution, kFlex, kPercent, kBases };

struct Type {
    int8_t e[kBases] = {};
    int8_t hint = -1; /* the base percentages resolve against, once known */
    bool valid = true;

    bool operator==(const Type &o) const
    {
        return std::equal(e, e + kBases, o.e) && hint == o.hint && valid == o.valid;
    }
    bool has_non_percent() const
    {
        for (int i = 0; i < kPercent; i++)
            if (e[i])
                return true;
        return false;
    }
    bool empty() const
    {
        for (int8_t x : e)
            if (x)
                return false;
        return true;
    }
    void apply_hint(int8_t h)
    {
        e[h] = static_cast<int8_t>(e[h] + e[kPercent]);
        e[kPercent] = 0;
        hint = h;
    }
};

Type invalid_type()
{
    Type t;
    t.valid = false;
    return t;
}

Type unit_type(Unit u)
{
    Type t;
    switch (unit_category(u)) {
    case Category::Number: break;
    case Category::Percent: t.e[kPercent] = 1; break;
    case Category::Length: t.e[kLength] = 1; break;
    case Category::Angle: t.e[kAngle] = 1; break;
    case Category::Time: t.e[kTime] = 1; break;
    case Category::Frequency: t.e[kFrequency] = 1; break;
    case Category::Resolution: t.e[kResolution] = 1; break;
    case Category::Flex: t.e[kFlex] = 1; break;
    case Category::Other: return invalid_type();
    }
    return t;
}

/* "add two types" */
Type add(Type a, Type b)
{
    if (!a.valid || !b.valid)
        return invalid_type();
    if (a.hint >= 0 && b.hint >= 0 && a.hint != b.hint)
        return invalid_type();
    if (a.hint >= 0 && b.hint < 0)
        b.apply_hint(a.hint);
    else if (b.hint >= 0 && a.hint < 0)
        a.apply_hint(b.hint);
    if (std::equal(a.e, a.e + kBases, b.e))
        return a;
    if ((a.e[kPercent] || b.e[kPercent]) && (a.has_non_percent() || b.has_non_percent())) {
        for (int8_t h = 0; h < kPercent; h++) {
            if (!a.e[h] && !b.e[h])
                continue;
            Type x = a, y = b;
            x.apply_hint(h);
            y.apply_hint(h);
            if (std::equal(x.e, x.e + kBases, y.e))
                return x;
        }
    }
    return invalid_type();
}

/* "multiply two types" */
Type multiply(Type a, Type b)
{
    if (!a.valid || !b.valid)
        return invalid_type();
    if (a.hint >= 0 && b.hint >= 0 && a.hint != b.hint)
        return invalid_type();
    if (a.hint >= 0 && b.hint < 0)
        b.apply_hint(a.hint);
    else if (b.hint >= 0 && a.hint < 0)
        a.apply_hint(b.hint);
    for (int i = 0; i < kBases; i++)
        a.e[i] = static_cast<int8_t>(a.e[i] + b.e[i]);
    return a;
}

Type invert(Type t)
{
    for (int8_t &x : t.e)
        x = static_cast<int8_t>(-x);
    return t;
}

CalcCategory category_of(const Type &t)
{
    if (!t.valid)
        return CalcCategory::Invalid;
    int found = -1;
    for (int i = 0; i < kBases; i++) {
        if (!t.e[i])
            continue;
        if (found >= 0 || t.e[i] != 1)
            return CalcCategory::Other; /* an intermediate type: px*px and the like */
        found = i;
    }
    switch (found) {
    case -1: return CalcCategory::Number;
    case kLength: return t.hint == kLength ? CalcCategory::LengthPercent : CalcCategory::Length;
    case kPercent: return CalcCategory::Percent;
    case kAngle: /* a percentage of an angle: conic-gradient() stops */
        return t.hint < 0 ? CalcCategory::Angle : t.hint == kAngle ? CalcCategory::AnglePercent : CalcCategory::Other;
    case kTime: return t.hint < 0 ? CalcCategory::Time : CalcCategory::Other;
    case kFrequency: return t.hint < 0 ? CalcCategory::Frequency : CalcCategory::Other;
    case kResolution: return t.hint < 0 ? CalcCategory::Resolution : CalcCategory::Other;
    case kFlex: return CalcCategory::Flex;
    default: return CalcCategory::Other;
    }
}

/* Tree nodes are Values: Numeric leaves; MathOp with number '+' (a Sum),
   '*' (a Product), 'n' (Negate), 'i' (Invert); Math for functions (id),
   with Keyword items for clamp()'s none and round()'s strategy. */
Value op_node(char op, std::vector<Value> items)
{
    Value v = Value::list(ValueKind::MathOp, std::move(items));
    v.number = op;
    return v;
}
char op_of(const Value &v) { return v.kind == ValueKind::MathOp ? static_cast<char>(v.number) : 0; }

Value fn_node(ValueId id, std::vector<Value> items)
{
    Value v = Value::list(ValueKind::Math, std::move(items));
    v.id = id;
    return v;
}

Type type_of(const Value &v);

Type type_sum(const std::vector<Value> &items, size_t from = 0)
{
    Type t;
    bool first = true;
    for (size_t i = from; i < items.size(); i++) {
        if (items[i].kind == ValueKind::Keyword) /* clamp(none, ...) */
            continue;
        t = first ? type_of(items[i]) : add(t, type_of(items[i]));
        first = false;
    }
    return first ? invalid_type() : t;
}

bool is_number_type(const Type &t) { return t.valid && t.empty(); }

bool is_calc_size(const Value &v) { return v.kind == ValueKind::Math && v.id == ValueId::CalcSize; }

Type type_of(const Value &v)
{
    if (v.kind == ValueKind::Numeric)
        return unit_type(v.unit);
    if (v.is(ValueId::Size)) /* calc-size()'s size */
        return unit_type(Unit::Px);
    /* calc-size() only at the top, or as another's basis */
    if (v.kind == ValueKind::MathOp || (v.kind == ValueKind::Math && !is_calc_size(v)))
        for (const Value &c : v.items)
            if (is_calc_size(c))
                return invalid_type();
    if (v.kind == ValueKind::CustomIdent) /* a relative color's channel keyword */
        return Type();
    switch (op_of(v)) {
    case '+': return type_sum(v.items);
    case 'n': return type_of(v.items[0]);
    case 'i': return invert(type_of(v.items[0]));
    case '*': {
        Type t = type_of(v.items[0]);
        for (size_t i = 1; i < v.items.size(); i++)
            t = multiply(t, type_of(v.items[i]));
        return t;
    }
    default: break;
    }
    if (v.kind != ValueKind::Math)
        return invalid_type();
    Type angle;
    angle.e[kAngle] = 1;
    switch (v.id) {
    case ValueId::Calc:
    case ValueId::WebkitCalc:
    case ValueId::Abs: return type_of(v.items[0]);
    case ValueId::Min:
    case ValueId::Max:
    case ValueId::Clamp:
    case ValueId::Hypot:
    case ValueId::Mod:
    case ValueId::Rem: return type_sum(v.items);
    case ValueId::Round: {
        size_t from = v.items[0].kind == ValueKind::Keyword ? 1 : 0;
        return type_sum(v.items, from);
    }
    case ValueId::Sin:
    case ValueId::Cos:
    case ValueId::Tan: {
        Type t = type_of(v.items[0]);
        return is_number_type(t) || t == angle ? Type() : invalid_type();
    }
    case ValueId::Asin:
    case ValueId::Acos:
    case ValueId::Atan: return is_number_type(type_of(v.items[0])) ? angle : invalid_type();
    case ValueId::Atan2: return type_sum(v.items).valid ? angle : invalid_type();
    case ValueId::Pow:
    case ValueId::Sqrt:
    case ValueId::Exp:
    case ValueId::Log:
        for (const Value &a : v.items)
            if (!is_number_type(type_of(a)))
                return invalid_type();
        return Type();
    case ValueId::Sign: return type_of(v.items[0]).valid ? Type() : invalid_type();
    case ValueId::SiblingIndex:
    case ValueId::SiblingCount: return Type(); /* tree-counting functions: integers */
    case ValueId::Anchor:
    case ValueId::AnchorSize: return unit_type(Unit::Px);
    case ValueId::CalcSize: { /* DetermineCalcSizeCategory: a <length-percentage> of a basis that is one, a keyword or a calc-size() */
        const Value &basis = v.items[0];
        if (basis.kind != ValueKind::Keyword && !is_calc_size(basis)) {
            CalcCategory c = category_of(type_of(basis));
            if (c != CalcCategory::Length && c != CalcCategory::Percent && c != CalcCategory::LengthPercent)
                return invalid_type();
        }
        if (is_calc_size(v.items[1]))
            return invalid_type();
        Type t = type_of(v.items[1]);
        CalcCategory c = category_of(t);
        return c == CalcCategory::Length || c == CalcCategory::Percent || c == CalcCategory::LengthPercent
                   ? t
                   : invalid_type();
    }
    default: return invalid_type();
    }
}

/* --- simplification (css-values-4 10.10) --- */

/* the canonical unit of a unit, and how many of it one of the unit is */
bool canonical(Unit u, Unit &to, double &factor)
{
    constexpr double kPi = 3.14159265358979323846;
    switch (u) {
    case Unit::Px: to = Unit::Px; factor = 1; return true;
    case Unit::Cm: to = Unit::Px; factor = 96 / 2.54; return true;
    case Unit::Mm: to = Unit::Px; factor = 96 / 25.4; return true;
    case Unit::Q: to = Unit::Px; factor = 96 / 101.6; return true;
    case Unit::In: to = Unit::Px; factor = 96; return true;
    case Unit::Pt: to = Unit::Px; factor = 96.0 / 72; return true;
    case Unit::Pc: to = Unit::Px; factor = 16; return true;
    case Unit::Deg: to = Unit::Deg; factor = 1; return true;
    case Unit::Rad: to = Unit::Deg; factor = 180 / kPi; return true;
    case Unit::Grad: to = Unit::Deg; factor = 0.9; return true;
    case Unit::Turn: to = Unit::Deg; factor = 360; return true;
    case Unit::S: to = Unit::S; factor = 1; return true;
    case Unit::Ms: to = Unit::S; factor = 0.001; return true;
    case Unit::Hz: to = Unit::Hz; factor = 1; return true;
    case Unit::Khz: to = Unit::Hz; factor = 1000; return true;
    case Unit::Dppx:
    case Unit::X: to = Unit::Dppx; factor = 1; return true;
    case Unit::Dpi: to = Unit::Dppx; factor = 1.0 / 96; return true;
    case Unit::Dpcm: to = Unit::Dppx; factor = 2.54 / 96; return true;
    default: return false;
    }
}

/* As Blink's CanEagerlySimplify, for abs() and sign(): a number or an
   absolute dimension. A relative length or a percentage may resolve to 0, or
   to anything, so its sign waits until it's resolved. */
static bool eagerly_simplified(const Value &x)
{
    Unit to;
    double f;
    return x.kind == ValueKind::Numeric &&
           (x.unit == Unit::Number || x.unit == Unit::Integer || canonical(x.unit, to, f));
}

bool is_plain_number(const Value &v) { return v.kind == ValueKind::Numeric && unit_category(v.unit) == Category::Number; }

Value number(double n) { return Value::numeric(n, Unit::Number); }

/* numeric values in one unit: their numbers, or false */
bool same_unit(const std::vector<Value> &items, size_t from, Unit &unit)
{
    bool first = true;
    for (size_t i = from; i < items.size(); i++) {
        const Value &x = items[i];
        if (x.kind == ValueKind::Keyword)
            continue;
        if (x.kind != ValueKind::Numeric)
            return false;
        Unit u = x.unit == Unit::Integer ? Unit::Number : x.unit;
        if (first)
            unit = u;
        else if (u != unit)
            return false;
        first = false;
    }
    return !first;
}

double to_radians(const Value &v)
{
    constexpr double kPi = 3.14159265358979323846;
    return v.unit == Unit::Deg ? v.number * kPi / 180 : v.number; /* canonical: deg, or a plain number (radians) */
}

Value degrees(double rad)
{
    constexpr double kPi = 3.14159265358979323846;
    return Value::numeric(rad * 180 / kPi, Unit::Deg);
}

/* the order of a Sum's (and Product's) children: numbers, percentages, dimensions by unit, the rest */
int sort_rank(const Value &v)
{
    if (v.kind != ValueKind::Numeric)
        return 3;
    Category c = unit_category(v.unit);
    return c == Category::Number ? 0 : c == Category::Percent ? 1 : 2;
}

void sort_children(std::vector<Value> &items)
{
    std::stable_sort(items.begin(), items.end(), [](const Value &a, const Value &b) {
        int ra = sort_rank(a), rb = sort_rank(b);
        if (ra != rb)
            return ra < rb;
        return ra == 2 && unit_name(a.unit) < unit_name(b.unit);
    });
}

Value simplify(Value v);

Value simplify_sum(Value v)
{
    std::vector<Value> flat;
    for (Value &c : v.items) {
        if (op_of(c) == '+')
            for (Value &cc : c.items)
                flat.push_back(std::move(cc));
        else
            flat.push_back(std::move(c));
    }
    /* numeric children with identical units become one */
    std::vector<Value> out;
    for (Value &c : flat) {
        if (c.kind == ValueKind::Numeric) {
            Unit u = c.unit == Unit::Integer ? Unit::Number : c.unit;
            auto same = std::find_if(out.begin(), out.end(), [&](const Value &o) {
                return o.kind == ValueKind::Numeric && (o.unit == Unit::Integer ? Unit::Number : o.unit) == u;
            });
            if (same != out.end()) {
                same->number += c.number;
                if (same->unit == Unit::Integer && c.unit != Unit::Integer)
                    same->unit = Unit::Number;
                continue;
            }
        }
        out.push_back(std::move(c));
    }
    if (out.size() == 1)
        return std::move(out[0]);
    sort_children(out);
    return op_node('+', std::move(out));
}

Value simplify_product(Value v)
{
    std::vector<Value> flat;
    for (Value &c : v.items) {
        if (op_of(c) == '*')
            for (Value &cc : c.items)
                flat.push_back(std::move(cc));
        else
            flat.push_back(std::move(c));
    }
    /* the plain numbers (and inverted ones) multiplied together */
    double factor = 1;
    bool any_number = false;
    std::vector<Value> rest;
    for (Value &c : flat) {
        if (is_plain_number(c)) {
            factor *= c.number;
            any_number = true;
        } else if (op_of(c) == 'i' && is_plain_number(c.items[0])) {
            factor /= c.items[0].number;
            any_number = true;
        } else {
            rest.push_back(std::move(c));
        }
    }
    if (rest.empty())
        return number(factor);
    if (any_number && rest.size() == 1) {
        Value &only = rest[0];
        if (only.kind == ValueKind::Numeric) { /* 2 * 3px = 6px */
            only.number *= factor;
            return std::move(only);
        }
        if (op_of(only) == '+') {
            bool all_numeric = std::all_of(only.items.begin(), only.items.end(),
                                           [](const Value &x) { return x.kind == ValueKind::Numeric; });
            if (all_numeric) { /* 2 * (1px + 1%) = 2px + 2% */
                for (Value &x : only.items)
                    x.number *= factor;
                return std::move(only);
            }
        }
    }
    /* the numbers go into a dimension or percentage beside other factors, as
       Chrome does: sibling-index() * 2rad * pi is 360deg * sibling-index() */
    if (any_number) {
        auto dim = std::find_if(rest.begin(), rest.end(), [](const Value &x) { return x.kind == ValueKind::Numeric; });
        if (dim != rest.end()) {
            dim->number *= factor;
            factor = 1;
        }
    }
    /* the numbers go into a dimension or percentage beside other factors, as
       Chrome does: sibling-index() * 2rad * pi is 360deg * sibling-index() */
    if (any_number) {
        auto dim = std::find_if(rest.begin(), rest.end(), [](const Value &x) { return x.kind == ValueKind::Numeric; });
        if (dim != rest.end()) {
            dim->number *= factor;
            factor = 1;
        }
    }
    std::vector<Value> out;
    if (any_number && factor != 1)
        out.push_back(number(factor));
    for (Value &c : rest)
        out.push_back(std::move(c));
    if (out.size() == 1)
        return std::move(out[0]);
    sort_children(out); /* Chrome sorts a product's terms as a sum's: 5deg * sign(...) */
    return op_node('*', std::move(out));
}

Value simplify_function(Value v)
{
    Unit u = Unit::Number;
    switch (v.id) {
    case ValueId::Calc:
    case ValueId::WebkitCalc: return std::move(v.items[0]);
    case ValueId::Min:
    case ValueId::Max:
        if (same_unit(v.items, 0, u)) {
            double r = v.items[0].number;
            for (const Value &x : v.items)
                r = v.id == ValueId::Min ? std::min(r, x.number) : std::max(r, x.number);
            return Value::numeric(r, u);
        }
        return v;
    case ValueId::Clamp:
        if (same_unit(v.items, 0, u)) {
            const Value &lo = v.items[0], &val = v.items[1], &hi = v.items[2];
            double r = val.number;
            if (hi.kind == ValueKind::Numeric)
                r = std::min(r, hi.number);
            if (lo.kind == ValueKind::Numeric)
                r = std::max(r, lo.number);
            return Value::numeric(r, u);
        }
        return v;
    case ValueId::Round: {
        size_t from = v.items[0].kind == ValueKind::Keyword ? 1 : 0;
        ValueId strategy = from ? v.items[0].id : ValueId::Nearest;
        if (strategy == ValueId::Nearest && from) /* the default isn't serialized */
            v.items.erase(v.items.begin()), from = 0;
        if (v.items.size() - from == 1) /* round(x): the step is 1, x a number */
            v.items.push_back(number(1));
        if (!same_unit(v.items, from, u))
            return v;
        double a = v.items[from].number, b = v.items[from + 1].number, r;
        if (b == 0)
            r = std::nan("");
        else if (std::isinf(a))
            r = std::isinf(b) ? std::nan("") : a;
        else if (std::isinf(b))
            r = strategy == ValueId::Up ? (a > 0 ? b : -0.0) : strategy == ValueId::Down ? (a < 0 ? -b : 0.0) : 0.0;
        else {
            double q = a / b;
            switch (strategy) {
            case ValueId::Up: r = std::ceil(q) * b; break;
            case ValueId::Down: r = std::floor(q) * b; break;
            case ValueId::ToZero: r = std::trunc(q) * b; break;
            default: r = std::floor(q + 0.5) * b; break; /* nearest: halves go up */
            }
        }
        return Value::numeric(r, u);
    }
    case ValueId::Mod:
    case ValueId::Rem:
        if (same_unit(v.items, 0, u)) {
            double a = v.items[0].number, b = v.items[1].number;
            double r = std::fmod(a, b); /* rem: the sign of a */
            if (v.id == ValueId::Mod && r != 0 && (r < 0) != (b < 0))
                r += b; /* mod: the sign of b */
            if (v.id == ValueId::Mod && std::isinf(b) && !std::isinf(a) && a != 0 && (a < 0) != (b < 0))
                r = std::nan("");
            return Value::numeric(r, u);
        }
        return v;
    case ValueId::Sin:
    case ValueId::Cos:
    case ValueId::Tan:
        if (v.items[0].kind == ValueKind::Numeric) {
            double x = to_radians(v.items[0]);
            return number(v.id == ValueId::Sin ? std::sin(x) : v.id == ValueId::Cos ? std::cos(x) : std::tan(x));
        }
        return v;
    case ValueId::Asin:
    case ValueId::Acos:
    case ValueId::Atan:
        if (is_plain_number(v.items[0])) {
            double x = v.items[0].number;
            return degrees(v.id == ValueId::Asin ? std::asin(x) : v.id == ValueId::Acos ? std::acos(x) : std::atan(x));
        }
        return v;
    case ValueId::Atan2:
        if (same_unit(v.items, 0, u))
            return degrees(std::atan2(v.items[0].number, v.items[1].number));
        return v;
    case ValueId::Pow:
        if (is_plain_number(v.items[0]) && is_plain_number(v.items[1]))
            return number(std::pow(v.items[0].number, v.items[1].number));
        return v;
    case ValueId::Sqrt:
        if (is_plain_number(v.items[0]))
            return number(std::sqrt(v.items[0].number));
        return v;
    case ValueId::Exp:
        if (is_plain_number(v.items[0]))
            return number(std::exp(v.items[0].number));
        return v;
    case ValueId::Log:
        if (std::all_of(v.items.begin(), v.items.end(), is_plain_number)) {
            double r = std::log(v.items[0].number);
            if (v.items.size() == 2)
                r /= std::log(v.items[1].number);
            return number(r);
        }
        return v;
    case ValueId::Hypot:
        if (same_unit(v.items, 0, u)) {
            double sum = 0;
            for (const Value &x : v.items)
                sum += x.number * x.number;
            return Value::numeric(std::sqrt(sum), u);
        }
        return v;
    case ValueId::Abs:
        if (eagerly_simplified(v.items[0])) {
            Value r = std::move(v.items[0]);
            r.number = std::fabs(r.number);
            return r;
        }
        return v;
    case ValueId::Sign: {
        if (eagerly_simplified(v.items[0])) {
            double x = v.items[0].number;
            return number(std::isnan(x) ? x : x > 0 ? 1 : x < 0 ? -1 : x); /* keeps -0 */
        }
        return v;
    }
    default: return v;
    }
}

Value simplify(Value v)
{
    if (v.kind == ValueKind::Numeric) {
        Unit to;
        double f;
        if (canonical(v.unit, to, f) && to != v.unit) {
            v.number *= f;
            v.unit = to;
        }
        return v;
    }
    for (Value &c : v.items)
        c = simplify(std::move(c));
    switch (op_of(v)) {
    case '+': return simplify_sum(std::move(v));
    case '*': return simplify_product(std::move(v));
    case 'n': {
        Value &c = v.items[0];
        if (c.kind == ValueKind::Numeric) {
            c.number = -c.number;
            return std::move(c);
        }
        if (op_of(c) == 'n')
            return std::move(c.items[0]);
        return v;
    }
    case 'i': {
        Value &c = v.items[0];
        if (is_plain_number(c))
            return number(1 / c.number);
        if (op_of(c) == 'i')
            return std::move(c.items[0]);
        return v;
    }
    default: break;
    }
    if (v.kind == ValueKind::Math)
        return simplify_function(std::move(v));
    return v;
}

/* --- parsing (Blink's CSSMathExpressionNodeParser) --- */

struct State {
    int depth = 0;
    bool allow_clamp_none = false;
    bool allow_size_keyword = false; /* in a calc-size()'s calculation, but for calc-size(any, ...) */
};

/* Blink's ValidWidthOrHeightKeyword */
bool width_or_height_keyword(ValueId id)
{
    return id == ValueId::WebkitMinContent || id == ValueId::WebkitMaxContent || id == ValueId::WebkitFillAvailable ||
           id == ValueId::WebkitFitContent || id == ValueId::MinContent || id == ValueId::MaxContent ||
           id == ValueId::FitContent || id == ValueId::Stretch;
}

class MathParser {
  public:
    MathParser(const Context &ctx, uint8_t flags, std::span<const ValueId> channels)
        : ctx_(ctx), flags_(flags), channels_(channels)
    {
    }

    bool supported(ValueId fn) const
    {
        switch (fn) {
        case ValueId::Min:
        case ValueId::Max:
        case ValueId::Clamp:
        case ValueId::Calc:
        case ValueId::WebkitCalc:
        case ValueId::Sin:
        case ValueId::Cos:
        case ValueId::Tan:
        case ValueId::Asin:
        case ValueId::Acos:
        case ValueId::Atan:
        case ValueId::Atan2:
        case ValueId::Round:
        case ValueId::Mod:
        case ValueId::Rem:
        case ValueId::Pow:
        case ValueId::Sqrt:
        case ValueId::Hypot:
        case ValueId::Log:
        case ValueId::Exp:
        case ValueId::Abs:
        case ValueId::Sign: return true;
        case ValueId::CalcSize: return (flags_ & math::AllowCalcSize) != 0;
        case ValueId::SiblingIndex:
        case ValueId::SiblingCount: return true; /* css-values-5 tree counting (shipped in Chrome) */
        case ValueId::Anchor: return (flags_ & math::AllowAnchor) != 0;
        case ValueId::AnchorSize: return (flags_ & math::AllowAnchorSize) != 0;
        default: return false; /* (progress(), random(), sibling-index() aren't shipped for author sheets) */
        }
    }

    bool function(ValueId fn, Stream &s, State state, Value &out)
    {
        state.allow_clamp_none = false;
        if (!supported(fn))
            return false;
        if (fn == ValueId::CalcSize)
            return calc_size(s, state, out);
        if (fn == ValueId::Anchor || fn == ValueId::AnchorSize)
            return anchor_query(fn, s, out);
        if (fn == ValueId::SiblingIndex || fn == ValueId::SiblingCount) { /* ParseSiblingIndexOrCount: no arguments */
            if (!s.at_end())
                return false;
            out = fn_node(fn, {});
            return true;
        }
        size_t min_args = 1, max_args = SIZE_MAX;
        switch (fn) {
        case ValueId::Calc:
        case ValueId::WebkitCalc:
        case ValueId::Sin:
        case ValueId::Cos:
        case ValueId::Tan:
        case ValueId::Asin:
        case ValueId::Acos:
        case ValueId::Atan:
        case ValueId::Exp:
        case ValueId::Sqrt:
        case ValueId::Abs:
        case ValueId::Sign: max_args = 1; break;
        case ValueId::Clamp:
            min_args = max_args = 3;
            state.allow_clamp_none = true;
            break;
        case ValueId::Pow:
        case ValueId::Mod:
        case ValueId::Rem:
        case ValueId::Atan2: min_args = max_args = 2; break;
        case ValueId::Hypot: max_args = kMaxDepth; break;
        case ValueId::Log:
        case ValueId::Round: max_args = 2; break;
        default: break;
        }
        std::vector<Value> nodes;
        Value strategy;
        bool has_strategy = false;
        if (fn == ValueId::Round) {
            ValueId id = s.peek_id();
            if (id == ValueId::Nearest || id == ValueId::Up || id == ValueId::Down || id == ValueId::ToZero) {
                s.consume_including_ws();
                if (!consume_comma(s))
                    return false;
                strategy = Value::keyword(id);
                has_strategy = true;
            }
        }
        while (!s.at_end() && nodes.size() < max_args) {
            if (!nodes.empty() && !consume_comma(s))
                return false;
            s.consume_ws();
            Value node;
            /* clamp(): none only as its first or last argument */
            State arg = state;
            if (fn == ValueId::Clamp)
                arg.allow_clamp_none = nodes.size() != 1;
            if (!expression(s, arg, node))
                return false;
            nodes.push_back(std::move(node));
        }
        if (!s.at_end() || nodes.size() < min_args)
            return false;
        /* round(A): B may be left out only when A is a number (css-values-4 10.6) */
        if (fn == ValueId::Round && nodes.size() == 1 && !is_number_type(type_of(nodes[0])))
            return false;
        if (has_strategy)
            nodes.insert(nodes.begin(), std::move(strategy));
        out = fn_node(fn, std::move(nodes));
        return true;
    }

  private:
    /* Blink's ParseAnchorQuery: anchor( <anchor-name>? && <anchor-side>, <length-percentage>? ),
       anchor-size( [ <anchor-name> || <anchor-size> ]? , <length-percentage>? ) */
    bool anchor_query(ValueId fn, Stream &s, Value &out)
    {
        Value none = Value::keyword(ValueId::Invalid);
        Maybe name = consume_dashed_ident(s);
        s.consume_ws();
        Maybe side;
        if (fn == ValueId::Anchor) {
            side = consume_ident_of(s, ValueId::Inside, ValueId::Outside, ValueId::Top, ValueId::Left, ValueId::Right,
                                    ValueId::Bottom, ValueId::Start, ValueId::End, ValueId::SelfStart,
                                    ValueId::SelfEnd, ValueId::Center);
            if (!side)
                side = consume_percent(s, ctx_, ValueRange::All);
            if (!side)
                return false;
        } else {
            side = consume_ident_of(s, ValueId::Width, ValueId::Height, ValueId::Block, ValueId::Inline,
                                    ValueId::SelfBlock, ValueId::SelfInline);
        }
        s.consume_ws();
        if (!name)
            name = consume_dashed_ident(s);
        bool expect_comma = name || side;
        Maybe fallback;
        if (!expect_comma || consume_comma(s)) {
            fallback = consume_length_or_percent(s, ctx_, ValueRange::All, UnitlessQuirk::Forbid,
                                                 AllowCalcSize::Forbid,
                                                 flags_ & (math::AllowAnchor | math::AllowAnchorSize));
            if (expect_comma && !fallback)
                return false;
        }
        s.consume_ws();
        if (!s.at_end())
            return false;
        out = fn_node(fn, { name ? std::move(*name) : none, side ? std::move(*side) : none,
                            fallback ? std::move(*fallback) : none });
        return true;
    }

    /* Blink's ParseCalcSize: calc-size( <basis>, <calculation> ) */
    bool calc_size(Stream &s, State state, Value &out)
    {
        Value basis;
        ValueId id = s.peek_id();
        bool any = id == ValueId::Any;
        bool content_flag = (flags_ & math::AllowContentInCalcSize) != 0;
        if (id != ValueId::Invalid &&
            (any || (id == ValueId::Auto && (flags_ & math::AllowAutoInCalcSize)) ||
             (id == ValueId::Content && content_flag) || width_or_height_keyword(id))) {
            /* flex-basis takes fewer keywords than the sizes */
            if (content_flag && !(any || id == ValueId::Auto || id == ValueId::Content || id == ValueId::MinContent ||
                                  id == ValueId::MaxContent || id == ValueId::FitContent || id == ValueId::Stretch))
                return false;
            s.consume_including_ws();
            basis = Value::keyword(id);
        } else if (!expression(s, state, basis)) {
            return false;
        }
        if (!consume_comma(s))
            return false;
        state.allow_size_keyword = !any;
        Value calculation;
        if (!expression(s, state, calculation) || !s.at_end())
            return false;
        out = fn_node(ValueId::CalcSize, { std::move(basis), std::move(calculation) });
        return true;
    }

    /* a number, percentage, dimension or constant */
    bool value(Stream &s, State state, bool &ws_after, Value &out)
    {
        const Token tok = s.consume();
        ws_after = s.peek().type == TokenType::Whitespace;
        s.consume_ws();
        if (tok.type == TokenType::Ident) {
            ValueId id = value_by_name(tok.value);
            constexpr double kPi = 3.14159265358979323846, kE = 2.71828182845904523536;
            switch (id) {
            case ValueId::Infinity: out = number(HUGE_VAL); return true;
            case ValueId::NegativeInfinity: out = number(-HUGE_VAL); return true;
            case ValueId::Nan: out = number(std::nan("")); return true;
            case ValueId::Pi: out = number(kPi); return true;
            case ValueId::E: out = number(kE); return true;
            case ValueId::Size:
                if (state.allow_size_keyword) {
                    out = Value::keyword(ValueId::Size);
                    return true;
                }
                return false;
            case ValueId::None:
                if (state.allow_clamp_none) {
                    out = Value::keyword(ValueId::None);
                    return true;
                }
                return false;
            default:
                if (std::find(channels_.begin(), channels_.end(), id) != channels_.end()) {
                    out = Value::custom_ident(value_name(id));
                    return true;
                }
                return false;
            }
        }
        if (tok.type == TokenType::Number) {
            out = Value::numeric(tok.number, tok.numeric_type == NumericType::Integer ? Unit::Integer : Unit::Number);
            return true;
        }
        if (tok.type == TokenType::Percentage && (flags_ & math::AllowPercent)) {
            out = Value::numeric(tok.number, Unit::Percentage);
            return true;
        }
        if (tok.type == TokenType::Dimension) {
            Unit u = unit_by_name(tok.value);
            if (u == Unit::Unknown || u == Unit::UserUnits || (u == Unit::QuirkyEm && ctx_.mode != ParserMode::UASheet))
                return false;
            out = Value::numeric(tok.number, u);
            return true;
        }
        return false;
    }

    bool term(Stream &s, State state, bool &ws_after, Value &out)
    {
        if (s.at_end())
            return false;
        const Token &tok = s.peek();
        if (tok.type == TokenType::LeftParen || (tok.type == TokenType::Function && s.peek_function() == ValueId::Calc)) {
            Stream inner = s.block();
            inner.consume_ws();
            if (!expression(inner, state, out) || !inner.at_end() || out.kind == ValueKind::Keyword)
                return false; /* (clamp's none only stands alone) */
            ws_after = s.peek().type == TokenType::Whitespace;
            s.consume_ws();
            return true;
        }
        if (tok.type == TokenType::Function) {
            ValueId fn = s.peek_function();
            Stream inner = s.block();
            inner.consume_ws();
            if (!function(fn, inner, state, out))
                return false;
            ws_after = s.peek().type == TokenType::Whitespace;
            s.consume_ws();
            return true;
        }
        if (tok.block != BlockType::None)
            return false;
        return value(s, state, ws_after, out);
    }

    bool product(Stream &s, State state, bool &ws_after, Value &out)
    {
        Value first;
        if (!term(s, state, ws_after, first))
            return false;
        std::vector<Value> factors;
        factors.push_back(std::move(first));
        while (!s.at_end()) {
            const Token &op = s.peek();
            bool mul = op.is_delim('*'), div = op.is_delim('/');
            if (!mul && !div)
                break;
            s.consume_including_ws();
            Value rhs;
            if (!term(s, state, ws_after, rhs))
                return false;
            factors.push_back(div ? op_node('i', { std::move(rhs) }) : std::move(rhs));
            if (factors.size() > kMaxDepth)
                return false;
        }
        if (factors.size() > 1)
            for (const Value &f : factors)
                if (f.is(ValueId::None) || (op_of(f) == 'i' && f.items[0].is(ValueId::None)))
                    return false; /* clamp()'s none stands alone */
        out = factors.size() == 1 ? std::move(factors[0]) : op_node('*', std::move(factors));
        return true;
    }

    bool sum(Stream &s, State state, Value &out)
    {
        bool ws_after = false;
        Value first;
        if (!product(s, state, ws_after, first))
            return false;
        std::vector<Value> terms;
        terms.push_back(std::move(first));
        while (!s.at_end()) {
            const Token &op = s.peek();
            bool plus = op.is_delim('+'), minus = op.is_delim('-');
            if (!plus && !minus)
                break;
            if (!ws_after)
                return false; /* calc(1px+ 2px) is invalid */
            s.consume();
            if (s.peek().type != TokenType::Whitespace)
                return false; /* calc(1px +2px) too */
            s.consume_ws();
            Value rhs;
            if (!product(s, state, ws_after, rhs))
                return false;
            terms.push_back(minus ? op_node('n', { std::move(rhs) }) : std::move(rhs));
            if (terms.size() > kMaxDepth)
                return false;
        }
        if (terms.size() > 1)
            for (const Value &t : terms)
                if (t.is(ValueId::None) || (op_of(t) == 'n' && t.items[0].is(ValueId::None)))
                    return false; /* clamp()'s none stands alone */
        out = terms.size() == 1 ? std::move(terms[0]) : op_node('+', std::move(terms));
        return true;
    }

    bool expression(Stream &s, State state, Value &out)
    {
        if (++state.depth > kMaxDepth)
            return false;
        return sum(s, state, out);
    }

    const Context &ctx_;
    uint8_t flags_;
    std::span<const ValueId> channels_;
};

/* --- serialization (css-values-4 10.11) --- */

void serialize_node(const Value &v, std::string &out, bool nested);
} // namespace
void serialize_math(const Value &v, std::string &out); /* below */
namespace {

void serialize_numeric(const Value &v, std::string &out)
{
    if (!std::isfinite(v.number) && unit_category(v.unit) != Category::Number) {
        serialize_number(v.number, out); /* calc(infinity * 1px) */
        out += " * 1";
        out += unit_name(v.unit);
        return;
    }
    serialize_number(v.number, out);
    out += unit_name(v.unit);
}

void serialize_node(const Value &v, std::string &out, bool nested)
{
    switch (op_of(v)) {
    case '+':
        if (nested)
            out += '(';
        for (size_t i = 0; i < v.items.size(); i++) {
            const Value &c = v.items[i];
            if (i == 0) {
                serialize_node(c, out, true);
            } else if (op_of(c) == 'n') {
                out += " - ";
                serialize_node(c.items[0], out, true);
            } else if (c.kind == ValueKind::Numeric && c.number < 0) {
                out += " - ";
                Value pos = c;
                pos.number = -pos.number;
                serialize_numeric(pos, out);
            } else {
                out += " + ";
                serialize_node(c, out, true);
            }
        }
        if (nested)
            out += ')';
        return;
    case '*':
        if (nested)
            out += '(';
        for (size_t i = 0; i < v.items.size(); i++) {
            const Value &c = v.items[i];
            if (op_of(c) == 'i') {
                out += i ? " / " : "1 / ";
                serialize_node(c.items[0], out, true);
            } else {
                if (i)
                    out += " * ";
                serialize_node(c, out, true);
            }
        }
        if (nested)
            out += ')';
        return;
    case 'n':
        out += nested ? "(-1 * " : "-1 * ";
        serialize_node(v.items[0], out, true);
        if (nested)
            out += ')';
        return;
    case 'i':
        out += nested ? "(1 / " : "1 / ";
        serialize_node(v.items[0], out, true);
        if (nested)
            out += ')';
        return;
    default: break;
    }
    if (v.kind == ValueKind::Numeric) {
        serialize_numeric(v, out);
        return;
    }
    if (v.kind == ValueKind::Math && (v.id == ValueId::Anchor || v.id == ValueId::AnchorSize) && v.items.size() == 3) {
        /* CSSMathExpressionAnchorQuery::CustomCSSText */
        out += value_name(v.id);
        out += '(';
        bool any = false;
        for (size_t i = 0; i < 2; i++) {
            const Value &x = v.items[i];
            if (x.is(ValueId::Invalid))
                continue;
            if (any)
                out += ' ';
            serialize(x, out);
            any = true;
        }
        const Value &fallback = v.items[2];
        if (!fallback.is(ValueId::Invalid)) {
            if (any)
                out += ", ";
            if (fallback.kind == ValueKind::Numeric)
                serialize_numeric(fallback, out);
            else
                serialize_math(fallback, out);
        }
        out += ')';
        return;
    }
    if (v.kind == ValueKind::Math) {
        out += value_name(v.id);
        out += '(';
        for (size_t i = 0; i < v.items.size(); i++) {
            if (i)
                out += ", ";
            serialize_node(v.items[i], out, false);
        }
        out += ')';
        return;
    }
    serialize(v, out); /* none, a rounding strategy */
}

} // namespace

Value math::simplify(Value tree) { return aperture::css::simplify(std::move(tree)); }

/* the root of a parsed math function: Math(calc) around a simplified tree, or the
   function the tree simplified to */
void serialize_math(const Value &v, std::string &out)
{
    if (v.kind == ValueKind::Math && v.id != ValueId::Calc) {
        serialize_node(v, out, false);
        return;
    }
    out += "calc(";
    serialize_node(v.kind == ValueKind::Math ? v.items[0] : v, out, false);
    out += ')';
}

bool consume_math_function(Stream &s, const Context &ctx, uint8_t flags, Value &out, CalcCategory &category,
                           std::span<const ValueId> channels)
{
    if (s.peek().type != TokenType::Function)
        return false;
    ValueId fn = s.peek_function();
    size_t save = s.save();
    MathParser p(ctx, flags, channels);
    Stream inner = s.block();
    inner.consume_ws();
    Value tree;
    if (!p.function(fn, inner, State{}, tree)) {
        s.restore(save);
        return false;
    }
    Type t = type_of(tree);
    category = category_of(t);
    if (category == CalcCategory::Invalid || category == CalcCategory::Other) {
        s.restore(save);
        return false;
    }
    tree = simplify(std::move(tree));
    if (tree.kind == ValueKind::Math)
        out = std::move(tree);
    else
        out = fn_node(ValueId::Calc, { std::move(tree) });
    s.consume_ws();
    return true;
}

} // namespace aperture::css
