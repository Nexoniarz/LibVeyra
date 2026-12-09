/* The CSS tokenizer (CSS Syntax 3), a port of Blink's CSSTokenizer
 * (third_party/blink/renderer/core/css/parser/css_tokenizer.cc and
 * css_parser_idioms.cc at 281b1cd8e528), Copyright 2014 The Chromium Authors,
 * BSD-3-Clause: see engine/css/LICENSE.chromium.
 *
 * Differences from Blink: the input is UTF-8 bytes, not UTF-16; a NUL byte, invalid
 * UTF-8 and an encoded surrogate (one unit) become U+FFFD; tokens are flat; no SIMD
 * (a table lookup does the job). */
#pragma once

#include "token.h"

#include <cstddef>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

namespace veyra::css {

class Tokenizer {
public:
    /* The source must outlive the tokenizer and every token it returns. */
    explicit Tokenizer(std::string_view source, size_t offset = 0);

    Token next();               /* skips comments */
    Token next_with_comments();
    std::vector<Token> all();   /* until End; End is not included */

    size_t offset() const { return pos_; }          /* after the last token */
    size_t previous_offset() const { return prev_; } /* where the last token began */
    size_t token_count() const { return count_; }

    /* u+1F600 style tokens; off by default, as in Blink's stream */
    void set_unicode_ranges_allowed(bool on) { unicode_ranges_ = on; }

private:
    template <bool SkipComments> Token next_token();

    /* byte-level predicates; k is an absolute index, past the end is "no character" */
    bool name_start_at(size_t k) const;
    bool name_cp_at(size_t k) const;
    bool valid_escape_at(size_t k) const;
    bool ident_start_at(size_t k) const;
    bool number_start_at(size_t k) const;

    Token block_start(TokenType type);
    Token block_start(TokenType block_type, TokenType type, std::string_view name);
    Token block_end(TokenType type, TokenType start_type);
    Token hyphen_minus();
    Token hash();
    Token letter_u();
    Token consume_number();
    Token consume_numeric();
    Token consume_ident_like();
    Token consume_string(char ending);
    Token consume_unicode_range();
    Token consume_url();
    void consume_bad_url_remnants();
    void consume_single_whitespace_if_next();
    void consume_comment();
    bool consume_if_next(char c);
    void skip_whitespace();
    std::string_view consume_name();
    std::string consume_name_slow();
    void append_escape(std::string &out); /* after the backslash */
    std::string_view keep(std::string &&s);

    std::string_view src_;
    const unsigned char *s_;
    size_t n_;
    size_t pos_ = 0;
    size_t prev_ = 0;
    size_t count_ = 0;
    bool unicode_ranges_ = false;
    std::vector<TokenType> blocks_;
    std::deque<std::string> pool_; /* stable addresses */
};

} // namespace veyra::css
