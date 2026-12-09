/* See tokenizer.h. Port of Blink's CSSTokenizer, Copyright 2014 The Chromium Authors,
 * BSD-3-Clause: see engine/css/LICENSE.chromium. */
#include "tokenizer.h"

#include <charconv>
#include <cfloat>

namespace veyra::css {

namespace {

constexpr char kReplacement[] = "\xEF\xBF\xBD";

constexpr bool is_digit(int c) { return c >= '0' && c <= '9'; }
constexpr bool is_hex(int c) { return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
constexpr bool is_newline(int c) { return c == '\n' || c == '\r' || c == '\f'; }
constexpr bool is_space(int c) { return c == ' ' || c == '\t' || is_newline(c); }
constexpr int hex_value(int c) { return is_digit(c) ? c - '0' : (c | 0x20) - 'a' + 10; }

/* ASCII name code points: [A-Za-z0-9_-] */
struct NameTable {
    bool v[256] = {};
    constexpr NameTable() {
        for (int c = 0; c < 256; c++)
            v[c] = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || is_digit(c) || c == '_' || c == '-';
    }
};
constexpr NameTable kName;

void append_utf8(std::string &out, uint32_t cp)
{
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

bool iequals(std::string_view a, std::string_view lower)
{
    if (a.size() != lower.size())
        return false;
    for (size_t i = 0; i < a.size(); i++) {
        char c = a[i];
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c | 0x20);
        if (c != lower[i])
            return false;
    }
    return true;
}

} // namespace

bool Token::is_ident(std::string_view lower) const { return type == TokenType::Ident && iequals(value, lower); }
bool Token::is_function(std::string_view lower) const { return type == TokenType::Function && iequals(value, lower); }

Tokenizer::Tokenizer(std::string_view source, size_t offset)
    : src_(source), s_(reinterpret_cast<const unsigned char *>(source.data())), n_(source.size()),
      pos_(offset > source.size() ? source.size() : offset)
{
}

/* ---- character classes (k is an absolute index; past the end is -1) ---- */

static inline int at(const unsigned char *s, size_t n, size_t k) { return k < n ? s[k] : -1; }
#define AT(k) at(s_, n_, (k))

/* length of the well-formed UTF-8 sequence at k (the lead byte is >= 0x80), else 0 */
static size_t utf8_len(const unsigned char *s, size_t n, size_t k)
{
    unsigned c = s[k];
    if (c < 0xC2 || c > 0xF4)
        return 0;
    size_t len = c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    if (k + len > n)
        return 0;
    for (size_t i = 1; i < len; i++)
        if ((s[k + i] & 0xC0) != 0x80)
            return 0;
    if (c == 0xE0 && s[k + 1] < 0xA0) return 0;
    if (c == 0xED && s[k + 1] > 0x9F) return 0; /* surrogate */
    if (c == 0xF0 && s[k + 1] < 0x90) return 0;
    if (c == 0xF4 && s[k + 1] > 0x8F) return 0;
    return len;
}

/* an encoded lone surrogate counts as one bad unit, as in UTF-16 input */
static size_t bad_len(const unsigned char *s, size_t n, size_t k)
{
    if (s[k] == 0xED && k + 2 < n && (s[k + 1] & 0xE0) == 0xA0 && (s[k + 2] & 0xC0) == 0x80)
        return 3;
    return 1;
}

bool Tokenizer::name_start_at(size_t k) const
{
    int c = AT(k);
    return (c >= 0 && kName.v[c] && !is_digit(c) && c != '-') || c >= 0x80 || c == 0;
}
bool Tokenizer::name_cp_at(size_t k) const
{
    int c = AT(k);
    return (c >= 0 && kName.v[c]) || c >= 0x80 || c == 0;
}
bool Tokenizer::valid_escape_at(size_t k) const { return AT(k) == '\\' && !is_newline(AT(k + 1)); }
bool Tokenizer::ident_start_at(size_t k) const
{
    int first = AT(k);
    if (name_start_at(k) || valid_escape_at(k))
        return true;
    if (first == '-')
        return name_start_at(k + 1) || AT(k + 1) == '-' || valid_escape_at(k + 1);
    return false;
}
bool Tokenizer::number_start_at(size_t k) const
{
    int first = AT(k), second = AT(k + 1);
    if (is_digit(first))
        return true;
    if (first == '+' || first == '-')
        return is_digit(second) || (second == '.' && is_digit(AT(k + 2)));
    if (first == '.')
        return is_digit(second);
    return false;
}

/* ---- blocks ---- */

Token Tokenizer::block_start(TokenType type)
{
    blocks_.push_back(type);
    return Token(type, BlockType::Start);
}

Token Tokenizer::block_start(TokenType block_type, TokenType type, std::string_view name)
{
    blocks_.push_back(block_type);
    Token t(type, BlockType::Start);
    t.value = name;
    t.id = value_by_name(name);
    return t;
}

Token Tokenizer::block_end(TokenType type, TokenType start_type)
{
    if (!blocks_.empty() && blocks_.back() == start_type) {
        blocks_.pop_back();
        return Token(type, BlockType::End);
    }
    return Token(type);
}

/* ---- helpers ---- */

void Tokenizer::skip_whitespace()
{
    while (pos_ < n_ && is_space(s_[pos_]))
        pos_++;
}

bool Tokenizer::consume_if_next(char c)
{
    if (pos_ < n_ && s_[pos_] == static_cast<unsigned char>(c)) {
        pos_++;
        return true;
    }
    return false;
}

void Tokenizer::consume_single_whitespace_if_next()
{
    if (pos_ >= n_)
        return;
    if (s_[pos_] == '\r' && pos_ + 1 < n_ && s_[pos_ + 1] == '\n')
        pos_ += 2;
    else if (is_space(s_[pos_]))
        pos_++;
}

void Tokenizer::consume_comment()
{
    /* after the opening slash-star */
    while (pos_ < n_) {
        if (s_[pos_] == '*' && pos_ + 1 < n_ && s_[pos_ + 1] == '/') {
            pos_ += 2;
            return;
        }
        pos_++;
    }
}

std::string_view Tokenizer::keep(std::string &&s)
{
    pool_.push_back(std::move(s));
    return pool_.back();
}

/* After the backslash. https://drafts.csswg.org/css-syntax/#consume-an-escaped-code-point */
void Tokenizer::append_escape(std::string &out)
{
    if (pos_ >= n_) {
        out += kReplacement;
        return;
    }
    int c = s_[pos_];
    if (is_hex(c)) {
        uint32_t cp = 0;
        int digits = 0;
        while (digits < 6 && pos_ < n_ && is_hex(s_[pos_])) {
            cp = cp * 16 + static_cast<uint32_t>(hex_value(s_[pos_]));
            pos_++;
            digits++;
        }
        consume_single_whitespace_if_next();
        if (cp == 0 || (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF)
            cp = 0xFFFD;
        append_utf8(out, cp);
        return;
    }
    if (c == 0) {
        pos_++;
        out += kReplacement;
    } else if (c >= 0x80) {
        size_t len = utf8_len(s_, n_, pos_);
        if (len) {
            out.append(src_.substr(pos_, len));
            pos_ += len;
        } else {
            out += kReplacement;
            pos_ += bad_len(s_, n_, pos_);
        }
    } else {
        out.push_back(static_cast<char>(c));
        pos_++;
    }
}

/* the slow path: escapes, NULs and invalid UTF-8 */
std::string Tokenizer::consume_name_slow()
{
    std::string out;
    for (;;) {
        int c = AT(pos_);
        if (c < 0)
            break;
        if (c == 0) {
            out += kReplacement;
            pos_++;
        } else if (c >= 0x80) {
            size_t len = utf8_len(s_, n_, pos_);
            if (len) {
                out.append(src_.substr(pos_, len));
                pos_ += len;
            } else {
                out += kReplacement;
                pos_ += bad_len(s_, n_, pos_);
            }
        } else if (kName.v[c]) {
            out.push_back(static_cast<char>(c));
            pos_++;
        } else if (c == '\\' && valid_escape_at(pos_)) {
            pos_++;
            append_escape(out);
        } else {
            break;
        }
    }
    return out;
}

/* A name with no escapes, NULs or bad UTF-8 is a view into the source: no allocation. */
std::string_view Tokenizer::consume_name()
{
    size_t k = pos_;
    for (; k < n_; k++) {
        unsigned c = s_[k];
        if (kName.v[c])
            continue;
        if (c >= 0x80) {
            size_t len = utf8_len(s_, n_, k);
            if (!len)
                return keep(consume_name_slow());
            k += len - 1;
            continue;
        }
        if (c == 0 || c == '\\')
            return keep(consume_name_slow());
        break;
    }
    std::string_view v = src_.substr(pos_, k - pos_);
    pos_ = k;
    return v;
}

/* ---- tokens ---- */

Token Tokenizer::hyphen_minus()
{
    /* pos_ is after the '-' */
    if (number_start_at(pos_ - 1)) {
        pos_--;
        return consume_numeric();
    }
    if (AT(pos_) == '-' && AT(pos_ + 1) == '>') {
        pos_ += 2;
        return Token(TokenType::CDC);
    }
    if (ident_start_at(pos_ - 1)) {
        pos_--;
        return consume_ident_like();
    }
    Token t(TokenType::Delimiter);
    t.delim = '-';
    return t;
}

Token Tokenizer::hash()
{
    if (name_cp_at(pos_) || valid_escape_at(pos_)) {
        Token t(TokenType::Hash);
        t.hash = ident_start_at(pos_) ? HashType::Id : HashType::Unrestricted;
        t.value = consume_name();
        return t;
    }
    Token t(TokenType::Delimiter);
    t.delim = '#';
    return t;
}

Token Tokenizer::letter_u()
{
    /* pos_ is after the 'u' */
    if (unicode_ranges_ && AT(pos_) == '+' && (is_hex(AT(pos_ + 1)) || AT(pos_ + 1) == '?')) {
        pos_++;
        return consume_unicode_range();
    }
    pos_--;
    return consume_ident_like();
}

Token Tokenizer::consume_number()
{
    NumericType type = NumericType::Integer;
    Sign sign = Sign::None;
    size_t p = pos_;
    if (AT(p) == '+') {
        sign = Sign::Plus;
        p++;
    } else if (AT(p) == '-') {
        sign = Sign::Minus;
        p++;
    }
    size_t digits_at = p;
    while (is_digit(AT(p)))
        p++;
    size_t int_end = p;
    if (AT(p) == '.' && is_digit(AT(p + 1))) {
        type = NumericType::Number;
        p += 2;
        while (is_digit(AT(p)))
            p++;
    }
    int e = AT(p);
    if (e == 'E' || e == 'e') {
        int nx = AT(p + 1);
        if (is_digit(nx)) {
            type = NumericType::Number;
            p += 2;
            while (is_digit(AT(p)))
                p++;
        } else if ((nx == '+' || nx == '-') && is_digit(AT(p + 2))) {
            type = NumericType::Number;
            p += 3;
            while (is_digit(AT(p)))
                p++;
        }
    }

    double value;
    if (type == NumericType::Integer && int_end - digits_at <= 15) {
        uint64_t v = 0;
        for (size_t i = digits_at; i < int_end; i++)
            v = v * 10 + static_cast<uint64_t>(s_[i] - '0');
        value = static_cast<double>(v);
    } else {
        const char *b = src_.data() + digits_at, *en = src_.data() + p;
        value = 0;
        auto r = std::from_chars(b, en, value);
        if (r.ec == std::errc::result_out_of_range) {
            /* huge: clamp to the largest double; tiny (negative exponent): 0 */
            bool tiny = false;
            for (const char *q = b; q + 1 < en; q++)
                if ((*q == 'e' || *q == 'E') && q[1] == '-')
                    tiny = true;
            value = tiny ? 0 : DBL_MAX;
        }
    }
    if (sign == Sign::Minus)
        value = -value;
    pos_ = p;
    Token t(TokenType::Number);
    t.numeric_type = type;
    t.sign = sign;
    t.number = value;
    return t;
}

Token Tokenizer::consume_numeric()
{
    Token t = consume_number();
    if (ident_start_at(pos_)) {
        t.type = TokenType::Dimension;
        t.value = consume_name();
    } else if (consume_if_next('%')) {
        t.type = TokenType::Percentage;
    }
    return t;
}

Token Tokenizer::consume_ident_like()
{
    std::string_view name = consume_name();
    if (consume_if_next('(')) {
        if (iequals(name, "url")) {
            skip_whitespace();
            int next = AT(pos_);
            if (next != '"' && next != '\'')
                return consume_url();
        }
        return block_start(TokenType::LeftParen, TokenType::Function, name);
    }
    Token t(TokenType::Ident);
    t.value = name;
    return t;
}

Token Tokenizer::consume_string(char ending)
{
    /* no escapes, NULs or bad UTF-8: a view into the source */
    for (size_t k = pos_;; k++) {
        int c = AT(k);
        if (c == static_cast<unsigned char>(ending)) {
            Token t(TokenType::String);
            t.value = src_.substr(pos_, k - pos_);
            pos_ = k + 1;
            return t;
        }
        if (c < 0 || c == 0 || c == '\\')
            break;
        if (is_newline(c)) {
            pos_ = k;
            return Token(TokenType::BadString);
        }
        if (c >= 0x80) {
            size_t len = utf8_len(s_, n_, k);
            if (!len)
                break;
            k += len - 1;
        }
    }

    std::string out;
    for (;;) {
        if (pos_ >= n_) {
            Token t(TokenType::String);
            t.value = keep(std::move(out));
            return t;
        }
        unsigned c = s_[pos_++];
        if (c == static_cast<unsigned char>(ending)) {
            Token t(TokenType::String);
            t.value = keep(std::move(out));
            return t;
        }
        if (is_newline(static_cast<int>(c))) {
            pos_--;
            return Token(TokenType::BadString);
        }
        if (c == '\\') {
            if (pos_ >= n_)
                continue;
            if (is_newline(s_[pos_]))
                consume_single_whitespace_if_next();
            else
                append_escape(out);
        } else if (c == 0) {
            out += kReplacement;
        } else if (c >= 0x80) {
            pos_--;
            size_t len = utf8_len(s_, n_, pos_);
            if (len) {
                out.append(src_.substr(pos_, len));
                pos_ += len;
            } else {
                out += kReplacement;
                pos_ += bad_len(s_, n_, pos_);
            }
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
}

Token Tokenizer::consume_unicode_range()
{
    int remaining = 6;
    uint32_t start = 0;
    while (remaining && is_hex(AT(pos_))) {
        start = start * 16 + static_cast<uint32_t>(hex_value(s_[pos_++]));
        --remaining;
    }
    uint32_t end = start;
    if (remaining && consume_if_next('?')) {
        do {
            start *= 16;
            end = end * 16 + 0xF;
            --remaining;
        } while (remaining && consume_if_next('?'));
    } else if (AT(pos_) == '-' && is_hex(AT(pos_ + 1))) {
        pos_++;
        remaining = 6;
        end = 0;
        do {
            end = end * 16 + static_cast<uint32_t>(hex_value(s_[pos_++]));
            --remaining;
        } while (remaining && is_hex(AT(pos_)));
    }
    Token t(TokenType::UnicodeRange);
    t.range.start = start;
    t.range.end = end;
    return t;
}

static bool non_printable(int c) { return c <= 8 || c == 0xB || (c >= 0xE && c <= 0x1F) || c == 0x7F; }

Token Tokenizer::consume_url()
{
    skip_whitespace();
    for (size_t k = pos_;; k++) {
        int c = AT(k);
        if (c == ')') {
            Token t(TokenType::Url);
            t.value = src_.substr(pos_, k - pos_);
            pos_ = k + 1;
            return t;
        }
        if (c < 0 || c <= ' ' || c == '\\' || c == '"' || c == '\'' || c == '(' || c == 0x7F)
            break;
        if (c >= 0x80) {
            size_t len = utf8_len(s_, n_, k);
            if (!len)
                break;
            k += len - 1;
        }
    }

    std::string out;
    for (;;) {
        if (pos_ >= n_) {
            Token t(TokenType::Url);
            t.value = keep(std::move(out));
            return t;
        }
        unsigned c = s_[pos_++];
        if (c == ')') {
            Token t(TokenType::Url);
            t.value = keep(std::move(out));
            return t;
        }
        if (is_space(static_cast<int>(c))) {
            skip_whitespace();
            if (consume_if_next(')') || pos_ >= n_) {
                Token t(TokenType::Url);
                t.value = keep(std::move(out));
                return t;
            }
            break;
        }
        if (c == '"' || c == '\'' || c == '(' || (c != 0 && non_printable(static_cast<int>(c))))
            break;
        if (c == '\\') {
            if (valid_escape_at(pos_ - 1)) {
                append_escape(out);
                continue;
            }
            break;
        }
        if (c == 0) {
            out += kReplacement;
        } else if (c >= 0x80) {
            pos_--;
            size_t len = utf8_len(s_, n_, pos_);
            if (len) {
                out.append(src_.substr(pos_, len));
                pos_ += len;
            } else {
                out += kReplacement;
                pos_ += bad_len(s_, n_, pos_);
            }
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    consume_bad_url_remnants();
    return Token(TokenType::BadUrl);
}

void Tokenizer::consume_bad_url_remnants()
{
    for (;;) {
        if (pos_ >= n_)
            return;
        unsigned c = s_[pos_++];
        if (c == ')')
            return;
        if (c == '\\' && !is_newline(AT(pos_))) {
            std::string scratch;
            append_escape(scratch);
        }
    }
}

template <bool SkipComments> Token Tokenizer::next_token()
{
    for (;;) {
        prev_ = pos_;
        if (pos_ >= n_)
            return Token(TokenType::End);
        unsigned c = s_[pos_++];
        ++count_;
        auto delim = [](char32_t d) {
            Token t(TokenType::Delimiter);
            t.delim = d;
            return t;
        };
        switch (c) {
        case '\t': case '\n': case '\f': case '\r': case ' ':
            skip_whitespace();
            return Token(TokenType::Whitespace);
        case '\'': case '"':
            return consume_string(static_cast<char>(c));
        case '0': case '1': case '2': case '3': case '4':
        case '5': case '6': case '7': case '8': case '9':
            pos_--;
            return consume_numeric();
        case '(': return block_start(TokenType::LeftParen);
        case ')': return block_end(TokenType::RightParen, TokenType::LeftParen);
        case '[': return block_start(TokenType::LeftBracket);
        case ']': return block_end(TokenType::RightBracket, TokenType::LeftBracket);
        case '{': return block_start(TokenType::LeftBrace);
        case '}': return block_end(TokenType::RightBrace, TokenType::LeftBrace);
        case '+': case '.':
            if (number_start_at(pos_ - 1)) {
                pos_--;
                return consume_numeric();
            }
            return delim(c);
        case '-': return hyphen_minus();
        case '*':
            if (consume_if_next('='))
                return Token(TokenType::SubstringMatch);
            return delim('*');
        case '<':
            if (AT(pos_) == '!' && AT(pos_ + 1) == '-' && AT(pos_ + 2) == '-') {
                pos_ += 3;
                return Token(TokenType::CDO);
            }
            return delim('<');
        case ',': return Token(TokenType::Comma);
        case '/':
            if (consume_if_next('*')) {
                consume_comment();
                if (SkipComments)
                    break;
                return Token(TokenType::Comment);
            }
            return delim('/');
        case '\\':
            if (valid_escape_at(pos_ - 1)) {
                pos_--;
                return consume_ident_like();
            }
            return delim('\\');
        case ':': return Token(TokenType::Colon);
        case ';': return Token(TokenType::Semicolon);
        case '#': return hash();
        case '^':
            if (consume_if_next('='))
                return Token(TokenType::PrefixMatch);
            return delim('^');
        case '$':
            if (consume_if_next('='))
                return Token(TokenType::SuffixMatch);
            return delim('$');
        case '|':
            if (consume_if_next('='))
                return Token(TokenType::DashMatch);
            if (consume_if_next('|'))
                return Token(TokenType::Column);
            return delim('|');
        case '~':
            if (consume_if_next('='))
                return Token(TokenType::IncludeMatch);
            return delim('~');
        case '@':
            if (ident_start_at(pos_)) {
                Token t(TokenType::AtKeyword);
                t.value = consume_name();
                return t;
            }
            return delim('@');
        case 'u': case 'U':
            return letter_u();
        case 1: case 2: case 3: case 4: case 5: case 6: case 7: case 8: case 11:
        case 14: case 15: case 16: case 17: case 18: case 19: case 20: case 21: case 22: case 23:
        case 24: case 25: case 26: case 27: case 28: case 29: case 30: case 31:
        case '!': case '%': case '&': case '=': case '>': case '?': case '`': case 127:
            return delim(c);
        default: /* letters, '_', NUL and everything non-ASCII start an identifier */
            pos_--;
            return consume_ident_like();
        }
        if (!SkipComments)
            return Token(TokenType::End); /* unreachable */
    }
}

Token Tokenizer::next() { return next_token<true>(); }
Token Tokenizer::next_with_comments() { return next_token<false>(); }

std::vector<Token> Tokenizer::all()
{
    std::vector<Token> out;
    for (;;) {
        Token t = next();
        if (t.type == TokenType::End)
            return out;
        out.push_back(t);
    }
}

} // namespace veyra::css
