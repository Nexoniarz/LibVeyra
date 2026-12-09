/* Consuming values from a token stream: the helpers every property's value parser is
 * made of (Blink's css_parsing_utils, on this engine's Value). Each Consume* either
 * takes its value, and the whitespace after it, and returns it, or leaves the stream
 * where it was and returns nothing. */
#pragma once

#include "../parser/token.h"
#include "keywords.gen.h"
#include "value.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace veyra::css {

using Maybe = std::optional<Value>;

/* What the parser is parsing, for the few things that differ */
struct Context {
    ParserMode mode = ParserMode::Standard;
};

/* A cursor over tokens [pos, end). Past the end, peek() is an End token. */
class Stream {
public:
    Stream() = default;
    Stream(const Token *tokens, size_t count) : p_(tokens), end_(count) {}

    const Token &peek() const;
    bool at_end() const { return pos_ >= end_; }
    /* the keyword id of an identifier, or of a function's name; Invalid for anything else */
    ValueId peek_id() const;
    ValueId peek_function() const;

    Token consume();
    void consume_ws();
    void consume_including_ws() { consume(); consume_ws(); }

    /* at a block opener: a stream of what is inside, and move past the whole block */
    Stream block();

    /* the tokens from a saved position to here, written out as CSS */
    std::string text_since(size_t at) const;

    size_t save() const { return pos_; }
    void restore(size_t at) { pos_ = at; }

private:
    const Token *p_ = nullptr;
    size_t pos_ = 0, end_ = 0;
};

enum class ValueRange : uint8_t { All, NonNegative, Integer, NonNegativeInteger, PositiveInteger };
enum class UnitlessQuirk : uint8_t { Forbid, Allow };
enum class AllowCalcSize : uint8_t { Forbid, WithoutAuto, WithAuto, WithAutoAndContent };

/* what a math function's expression computes to (css-values-4 "type checking") */
enum class CalcCategory : uint8_t {
    Invalid, Number, Percent, Length, LengthPercent, Angle, AnglePercent, Time, Frequency, Resolution, Flex, Other,
};

namespace math {
/* what a math function may contain */
constexpr uint8_t AllowPercent = 1, AllowCalcSize = 2, AllowAutoInCalcSize = 4, AllowContentInCalcSize = 8,
                  AllowAnchor = 16, AllowAnchorSize = 32;
/* a tree as simplified as its types allow */
Value simplify(Value tree);
} // namespace math

/* a math function at the stream: its tree and what it computes to; channels are the
   names a relative color allows as numbers */
bool consume_math_function(Stream &s, const Context &ctx, uint8_t flags, Value &out, CalcCategory &category,
                           std::span<const ValueId> channels = {});

/* --- punctuation and identifiers --- */
bool consume_comma(Stream &s);
bool consume_slash(Stream &s);

template <typename... Ids> constexpr bool ident_matches(ValueId id, Ids... ids) { return ((id == ids) || ...); }

Maybe consume_ident(Stream &s); /* a keyword, or a custom ident when it isn't one */
Maybe consume_dashed_ident(Stream &s);
Maybe consume_string(Stream &s);
Maybe consume_url(Stream &s); /* url(...) or url("..."), as a Url value */
Maybe consume_ident_of_list(Stream &s, std::span<const ValueId> ids);
template <typename... Ids> Maybe consume_ident_of(Stream &s, Ids... ids)
{
    const ValueId list[] = { ids... };
    return consume_ident_of_list(s, list);
}

/* --- numbers and dimensions --- */
Maybe consume_number(Stream &s, const Context &ctx, ValueRange range);
Maybe consume_integer(Stream &s, const Context &ctx, int minimum = INT32_MIN);
Maybe consume_percent(Stream &s, const Context &ctx, ValueRange range);
Maybe consume_length(Stream &s, const Context &ctx, ValueRange range, UnitlessQuirk quirk = UnitlessQuirk::Forbid,
                     AllowCalcSize calc_size = AllowCalcSize::Forbid, uint8_t math_flags = 0);
Maybe consume_length_or_percent(Stream &s, const Context &ctx, ValueRange range,
                                UnitlessQuirk quirk = UnitlessQuirk::Forbid,
                                AllowCalcSize calc_size = AllowCalcSize::Forbid, uint8_t math_flags = 0);
Maybe consume_angle(Stream &s, const Context &ctx, UnitlessQuirk quirk = UnitlessQuirk::Forbid);
Maybe consume_time(Stream &s, const Context &ctx, ValueRange range);
Maybe consume_resolution(Stream &s, const Context &ctx);
Maybe consume_flex(Stream &s, const Context &ctx, ValueRange range);

} // namespace veyra::css
