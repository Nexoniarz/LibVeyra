/* CSS tokens: flat, 32 bytes, text is a view into the source (or into the tokenizer's
 * string pool when escapes or replacements forced a copy).
 *
 * Token kinds follow Blink's CSSParserTokenType
 * (third_party/blink/renderer/core/css/parser/css_parser_token.h at 281b1cd8e528),
 * Copyright 2014 The Chromium Authors, BSD-3-Clause: see engine/css/LICENSE.chromium. */
#pragma once

#include "../values/keywords.gen.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace veyra::css {

enum class TokenType : uint8_t {
    Ident,
    Function,
    AtKeyword,
    Hash,
    Url,
    BadUrl,
    Delimiter,
    Number,
    Percentage,
    Dimension,
    IncludeMatch,   /* ~= */
    DashMatch,      /* |= */
    PrefixMatch,    /* ^= */
    SuffixMatch,    /* $= */
    SubstringMatch, /* *= */
    Column,         /* || */
    UnicodeRange,
    Whitespace,
    CDO,
    CDC,
    Colon,
    Semicolon,
    Comma,
    LeftParen,
    RightParen,
    LeftBracket,
    RightBracket,
    LeftBrace,
    RightBrace,
    String,
    BadString,
    End,
    Comment,
};

/* Start: opens a ( [ { or function; End: closes a block that is open */
enum class BlockType : uint8_t { None, Start, End };
enum class HashType : uint8_t { Id, Unrestricted };
enum class NumericType : uint8_t { Integer, Number };
enum class Sign : uint8_t { None, Plus, Minus };

struct Token {
    TokenType type = TokenType::End;
    BlockType block = BlockType::None;
    HashType hash = HashType::Id;       /* Hash */
    NumericType numeric_type = NumericType::Integer; /* Number, Percentage, Dimension */
    Sign sign = Sign::None;             /* Number */
    ValueId id = ValueId::Invalid;      /* Function: the keyword id of its name, if it is one */
    /* Ident, Function, AtKeyword, Hash, String, Url: the text; Dimension: the unit */
    std::string_view value;
    union {
        double number;                  /* Number, Percentage, Dimension */
        struct {
            uint32_t start, end;        /* UnicodeRange */
        } range;
        char32_t delim;                 /* Delim */
    };

    Token() : number(0) {}
    explicit Token(TokenType t, BlockType b = BlockType::None) : type(t), block(b), number(0) {}

    bool is_delim(char32_t c) const { return type == TokenType::Delimiter && delim == c; }
    /* case-insensitive against a lowercase ASCII name */
    bool is_ident(std::string_view lower) const;
    bool is_function(std::string_view lower) const;
    /* CSSOM-style text (Blink's CSSParserToken::Serialize); never End or Comment */
    void serialize(std::string &out) const;
};

} // namespace veyra::css
