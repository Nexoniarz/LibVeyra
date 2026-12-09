/* Value consumers: see consume.h. The shapes follow Blink's css_parsing_utils
 * (third_party/blink/renderer/core/css/properties/css_parsing_utils.cc at 281b1cd8e528),
 * Copyright 2014 The Chromium Authors, BSD-3-Clause: see engine/css/LICENSE.chromium. */
#include "consume.h"

#include <algorithm>

namespace veyra::css {

/* ---- Stream ---- */

const Token &Stream::peek() const
{
    static const Token end;
    return pos_ < end_ ? p_[pos_] : end;
}

ValueId Stream::peek_id() const
{
    const Token &t = peek();
    if (t.type == TokenType::Ident)
        return value_by_name(t.value);
    if (t.type == TokenType::Function)
        return t.id;
    return ValueId::Invalid;
}

ValueId Stream::peek_function() const
{
    const Token &t = peek();
    return t.type == TokenType::Function ? t.id : ValueId::Invalid;
}

Token Stream::consume()
{
    if (pos_ >= end_)
        return Token();
    return p_[pos_++];
}

void Stream::consume_ws()
{
    while (pos_ < end_ && p_[pos_].type == TokenType::Whitespace)
        pos_++;
}

std::string Stream::text_since(size_t at) const
{
    std::string out;
    size_t end = pos_;
    while (end > at && p_[end - 1].type == TokenType::Whitespace)
        end--;
    for (size_t i = at; i < end; i++)
        p_[i].serialize(out);
    return out;
}

Stream Stream::block()
{
    size_t open = pos_;
    if (open >= end_ || p_[open].block != BlockType::Start) {
        return Stream();
    }
    size_t depth = 1, i = open + 1;
    for (; i < end_; i++) {
        if (p_[i].block == BlockType::Start)
            depth++;
        else if (p_[i].block == BlockType::End && --depth == 0)
            break;
    }
    Stream inner(p_ + open + 1, i - (open + 1)); /* an unclosed block runs to the end */
    pos_ = i < end_ ? i + 1 : end_;
    return inner;
}

/* ---- punctuation and identifiers ---- */

bool consume_comma(Stream &s)
{
    if (s.peek().type != TokenType::Comma)
        return false;
    s.consume_including_ws();
    return true;
}

bool consume_slash(Stream &s)
{
    if (!s.peek().is_delim('/'))
        return false;
    s.consume_including_ws();
    return true;
}

Maybe consume_ident(Stream &s)
{
    const Token &t = s.peek();
    if (t.type != TokenType::Ident)
        return std::nullopt;
    ValueId id = value_by_name(t.value);
    Value v = id != ValueId::Invalid ? Value::keyword(id) : Value::custom_ident(t.value);
    s.consume_including_ws();
    return v;
}

Maybe consume_dashed_ident(Stream &s)
{
    const Token &t = s.peek();
    if (t.type != TokenType::Ident || t.value.size() < 2 || t.value[0] != '-' || t.value[1] != '-')
        return std::nullopt;
    Value v = Value::custom_ident(t.value);
    s.consume_including_ws();
    return v;
}

Maybe consume_string(Stream &s)
{
    const Token &t = s.peek();
    if (t.type != TokenType::String)
        return std::nullopt;
    Value v = Value::string(t.value);
    s.consume_including_ws();
    return v;
}

Maybe consume_url(Stream &s)
{
    const Token &t = s.peek();
    if (t.type == TokenType::Url) {
        Value v = Value::url(t.value);
        s.consume_including_ws();
        return v;
    }
    if (t.is_function("url")) { /* url("...") */
        size_t at = s.save();
        Stream inner = s.block();
        inner.consume_ws();
        if (inner.peek().type == TokenType::String) {
            Value v = Value::url(inner.peek().value);
            inner.consume_including_ws();
            if (inner.at_end()) {
                s.consume_ws();
                return v;
            }
        }
        s.restore(at);
    }
    return std::nullopt;
}

Maybe consume_ident_of_list(Stream &s, std::span<const ValueId> ids)
{
    if (s.peek().type != TokenType::Ident)
        return std::nullopt;
    ValueId id = s.peek_id();
    if (id == ValueId::Invalid || std::find(ids.begin(), ids.end(), id) == ids.end())
        return std::nullopt;
    s.consume_including_ws();
    return Value::keyword(id);
}

/* ---- numbers and dimensions ---- */

namespace {

bool is_integer_range(ValueRange r)
{
    return r == ValueRange::Integer || r == ValueRange::NonNegativeInteger || r == ValueRange::PositiveInteger;
}

bool in_range(double n, ValueRange r)
{
    switch (r) {
    case ValueRange::All:
    case ValueRange::Integer: return true;
    case ValueRange::NonNegative:
    case ValueRange::NonNegativeInteger: return n >= 0;
    case ValueRange::PositiveInteger: return n >= 1;
    }
    return true;
}

/* a math function that computes to one of the wanted categories */
Maybe math_value(Stream &s, const Context &ctx, uint8_t flags, ValueRange range,
                 std::initializer_list<CalcCategory> wanted)
{
    if (s.peek().type != TokenType::Function)
        return std::nullopt;
    size_t at = s.save();
    Value out;
    CalcCategory cat = CalcCategory::Invalid;
    if (!consume_math_function(s, ctx, flags, out, cat))
        return std::nullopt;
    if (std::find(wanted.begin(), wanted.end(), cat) == wanted.end()) {
        s.restore(at);
        return std::nullopt;
    }
    out.range = static_cast<uint8_t>(range);
    return out;
}

uint8_t calc_size_flags(AllowCalcSize a)
{
    switch (a) {
    case AllowCalcSize::WithAutoAndContent: return math::AllowCalcSize | math::AllowAutoInCalcSize | math::AllowContentInCalcSize;
    case AllowCalcSize::WithAuto: return math::AllowCalcSize | math::AllowAutoInCalcSize;
    case AllowCalcSize::WithoutAuto: return math::AllowCalcSize;
    case AllowCalcSize::Forbid: break;
    }
    return 0;
}

/* a dimension of a category, with its range, taking its whitespace */
Maybe dimension(Stream &s, const Context &ctx, Category category, ValueRange range)
{
    const Token &t = s.peek();
    if (t.type != TokenType::Dimension)
        return std::nullopt;
    Unit u = unit_by_name(t.value);
    if (u == Unit::Unknown || unit_category(u) != category)
        return std::nullopt;
    if (u == Unit::QuirkyEm && ctx.mode != ParserMode::UASheet)
        return std::nullopt;
    if (!in_range(t.number, range))
        return std::nullopt;
    Value v = Value::numeric(t.number, u);
    s.consume_including_ws();
    return v;
}

} // namespace

Maybe consume_number(Stream &s, const Context &ctx, ValueRange range)
{
    const Token &t = s.peek();
    if (t.type == TokenType::Number) {
        if (!in_range(t.number, range) || (is_integer_range(range) && t.numeric_type != NumericType::Integer))
            return std::nullopt;
        Value v = Value::numeric(t.number, t.numeric_type == NumericType::Integer ? Unit::Integer : Unit::Number);
        s.consume_including_ws();
        return v;
    }
    return math_value(s, ctx, 0, range, { CalcCategory::Number });
}

Maybe consume_integer(Stream &s, const Context &ctx, int minimum)
{
    const Token &t = s.peek();
    if (t.type == TokenType::Number) {
        if (t.numeric_type != NumericType::Integer || t.number < minimum)
            return std::nullopt;
        Value v = Value::numeric(t.number, Unit::Integer);
        s.consume_including_ws();
        return v;
    }
    return math_value(s, ctx, 0, ValueRange::Integer, { CalcCategory::Number });
}

Maybe consume_percent(Stream &s, const Context &ctx, ValueRange range)
{
    const Token &t = s.peek();
    if (t.type == TokenType::Percentage) {
        if (!in_range(t.number, range))
            return std::nullopt;
        Value v = Value::numeric(t.number, Unit::Percentage);
        s.consume_including_ws();
        return v;
    }
    return math_value(s, ctx, math::AllowPercent, range, { CalcCategory::Percent });
}

Maybe consume_length(Stream &s, const Context &ctx, ValueRange range, UnitlessQuirk quirk, AllowCalcSize calc_size,
                     uint8_t math_flags)
{
    const Token &t = s.peek();
    if (t.type == TokenType::Dimension)
        return dimension(s, ctx, Category::Length, range);
    if (t.type == TokenType::Number) {
        /* a bare zero is a length; in quirks mode where the property allows it, any number is px */
        bool quirky = quirk == UnitlessQuirk::Allow && ctx.mode == ParserMode::Quirks;
        if ((t.number == 0 || quirky) && in_range(t.number, range)) {
            Value v = Value::numeric(t.number, Unit::Px);
            s.consume_including_ws();
            return v;
        }
        return std::nullopt;
    }
    return math_value(s, ctx, static_cast<uint8_t>(math_flags | calc_size_flags(calc_size)), range,
                      { CalcCategory::Length });
}

Maybe consume_length_or_percent(Stream &s, const Context &ctx, ValueRange range, UnitlessQuirk quirk,
                                AllowCalcSize calc_size, uint8_t math_flags)
{
    if (s.peek().type == TokenType::Percentage)
        return consume_percent(s, ctx, range);
    if (s.peek().type == TokenType::Function)
        return math_value(s, ctx, static_cast<uint8_t>(math_flags | calc_size_flags(calc_size) | math::AllowPercent),
                          range, { CalcCategory::Length, CalcCategory::Percent, CalcCategory::LengthPercent });
    return consume_length(s, ctx, range, quirk, calc_size, math_flags);
}

Maybe consume_angle(Stream &s, const Context &ctx, UnitlessQuirk quirk)
{
    const Token &t = s.peek();
    if (t.type == TokenType::Dimension)
        return dimension(s, ctx, Category::Angle, ValueRange::All);
    if (t.type == TokenType::Number) {
        if (t.number == 0 && quirk == UnitlessQuirk::Allow) {
            Value v = Value::numeric(0, Unit::Deg);
            s.consume_including_ws();
            return v;
        }
        return std::nullopt;
    }
    return math_value(s, ctx, 0, ValueRange::All, { CalcCategory::Angle });
}

Maybe consume_time(Stream &s, const Context &ctx, ValueRange range)
{
    if (s.peek().type == TokenType::Dimension)
        return dimension(s, ctx, Category::Time, range);
    return math_value(s, ctx, 0, range, { CalcCategory::Time });
}

Maybe consume_resolution(Stream &s, const Context &ctx)
{
    if (s.peek().type == TokenType::Dimension) {
        const Token &t = s.peek();
        if (t.number < 0)
            return std::nullopt;
        return dimension(s, ctx, Category::Resolution, ValueRange::NonNegative);
    }
    return math_value(s, ctx, 0, ValueRange::NonNegative, { CalcCategory::Resolution });
}

Maybe consume_flex(Stream &s, const Context &ctx, ValueRange range)
{
    if (s.peek().type == TokenType::Dimension)
        return dimension(s, ctx, Category::Flex, range);
    return math_value(s, ctx, 0, range, { CalcCategory::Flex });
}

} // namespace veyra::css
