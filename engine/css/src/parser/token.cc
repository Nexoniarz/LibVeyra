/* Token serialization: a port of CSSParserToken::Serialize, SerializeIdentifier and
 * SerializeString (third_party/blink/renderer/core/css/parser/css_parser_token.cc and
 * css_markup.cc at 281b1cd8e528), Copyright 2014 The Chromium Authors, BSD-3-Clause:
 * see engine/css/LICENSE.chromium. */
#include "token.h"

#include <charconv>
#include <cmath>
#include <cstdio>

namespace veyra::css {

namespace {

void append_hex_escape(std::string &out, uint32_t c)
{
    char buf[16];
    auto r = std::to_chars(buf, buf + sizeof buf, c, 16);
    out.push_back('\\');
    out.append(buf, r.ptr);
    out.push_back(' ');
}

/* decodes one UTF-8 code point at i (the tokenizer only produces valid UTF-8) */
uint32_t decode(std::string_view s, size_t &i)
{
    unsigned char c = static_cast<unsigned char>(s[i]);
    size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    uint32_t cp = len == 1 ? c : c & (0x7F >> len);
    for (size_t k = 1; k < len && i + k < s.size(); k++)
        cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    i += len;
    return cp;
}

void append_cp(std::string &out, std::string_view s, size_t from, size_t to) { out.append(s.substr(from, to - from)); }

void serialize_identifier(std::string_view id, std::string &out, bool skip_start_checks = false)
{
    bool first = !skip_start_checks, second = false, first_hyphen = false;
    size_t i = 0;
    while (i < id.size()) {
        size_t at = i;
        uint32_t c = decode(id, i);
        if (c == 0) {
            out += "\xEF\xBF\xBD";
        } else if (c <= 0x1f || c == 0x7f || (c >= '0' && c <= '9' && (first || (second && first_hyphen)))) {
            append_hex_escape(out, c);
        } else if (c == '-' && first && i == id.size()) {
            out += "\\-";
        } else if (c >= 0x80 || c == '-' || c == '_' || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
                   (c >= 'a' && c <= 'z')) {
            append_cp(out, id, at, i);
        } else {
            out.push_back('\\');
            append_cp(out, id, at, i);
        }
        if (first) {
            first = false;
            second = true;
            first_hyphen = c == '-';
        } else if (second) {
            second = false;
        }
    }
}

void serialize_string(std::string_view s, std::string &out)
{
    out.push_back('"');
    size_t i = 0;
    while (i < s.size()) {
        size_t at = i;
        uint32_t c = decode(s, i);
        if (c <= 0x1f || c == 0x7f) {
            append_hex_escape(out, c);
        } else if (c == '"' || c == '\\') {
            out.push_back('\\');
            out.push_back(static_cast<char>(c));
        } else {
            append_cp(out, s, at, i);
        }
    }
    out.push_back('"');
}

/* shortest text that reads back as the same double */
std::string number_text(double v)
{
    char buf[64];
    auto r = std::to_chars(buf, buf + sizeof buf, v);
    return std::string(buf, r.ptr);
}

} // namespace

void Token::serialize(std::string &out) const
{
    switch (type) {
    case TokenType::Ident: serialize_identifier(value, out); break;
    case TokenType::Function:
        serialize_identifier(value, out);
        out.push_back('(');
        break;
    case TokenType::AtKeyword:
        out.push_back('@');
        serialize_identifier(value, out);
        break;
    case TokenType::Hash:
        out.push_back('#');
        serialize_identifier(value, out, hash == HashType::Unrestricted);
        break;
    case TokenType::Url:
        out += "url(";
        serialize_identifier(value, out);
        out.push_back(')');
        break;
    case TokenType::Delimiter:
        if (delim == '\\') {
            out += "\\\n";
        } else if (delim < 0x80) {
            out.push_back(static_cast<char>(delim));
        }
        break;
    case TokenType::Number:
        if (numeric_type == NumericType::Integer) {
            double c = std::fmax(-9.2e18, std::fmin(9.2e18, number)); /* clamp to int64 */
            out += std::to_string(static_cast<long long>(c));
        } else {
            std::string s = number_text(number);
            out += s;
            /* not parsed as an integer, so it must not read back as one */
            if (s.find('.') == std::string::npos && s.find('e') == std::string::npos)
                out += ".0";
        }
        break;
    case TokenType::Percentage:
        out += number_text(number);
        out.push_back('%');
        break;
    case TokenType::Dimension:
        out += number_text(number);
        serialize_identifier(value, out);
        break;
    case TokenType::UnicodeRange: {
        char buf[40];
        std::snprintf(buf, sizeof buf, "U+%X-%X", range.start, range.end);
        out += buf;
        break;
    }
    case TokenType::String: serialize_string(value, out); break;
    case TokenType::IncludeMatch: out += "~="; break;
    case TokenType::DashMatch: out += "|="; break;
    case TokenType::PrefixMatch: out += "^="; break;
    case TokenType::SuffixMatch: out += "$="; break;
    case TokenType::SubstringMatch: out += "*="; break;
    case TokenType::Column: out += "||"; break;
    case TokenType::CDO: out += "<!--"; break;
    case TokenType::CDC: out += "-->"; break;
    case TokenType::BadString: out += "'\n"; break;
    case TokenType::BadUrl: out += "url(()"; break;
    case TokenType::Whitespace: out.push_back(' '); break;
    case TokenType::Colon: out.push_back(':'); break;
    case TokenType::Semicolon: out.push_back(';'); break;
    case TokenType::Comma: out.push_back(','); break;
    case TokenType::LeftParen: out.push_back('('); break;
    case TokenType::RightParen: out.push_back(')'); break;
    case TokenType::LeftBracket: out.push_back('['); break;
    case TokenType::RightBracket: out.push_back(']'); break;
    case TokenType::LeftBrace: out.push_back('{'); break;
    case TokenType::RightBrace: out.push_back('}'); break;
    case TokenType::End:
    case TokenType::Comment: break;
    }
}

} // namespace veyra::css
