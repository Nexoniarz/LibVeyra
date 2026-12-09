/* Port of Blink's css_tokenizer_test.cc (Copyright 2014 The Chromium Authors, BSD-3-Clause)
 * onto veyra::css::Tokenizer. Input is UTF-8; "16-bit" duplicates are not needed. */
#include "../src/parser/tokenizer.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace veyra::css;
using namespace std::string_literals;

namespace {

int g_cases = 0, g_fail = 0;

struct E {
    TokenType type;
    std::string value;
    double num = 0;
    NumericType nt = NumericType::Integer;
    Sign sign = Sign::None;
    HashType hash = HashType::Id;
    uint32_t a = 0, b = 0;
    char32_t delim = 0;
};

E plain(TokenType t) { return E{t, {}}; }
E Ident(std::string s) { return E{TokenType::Ident, std::move(s)}; }
E AtKw(std::string s) { return E{TokenType::AtKeyword, std::move(s)}; }
E Str(std::string s) { return E{TokenType::String, std::move(s)}; }
E Func(std::string s) { return E{TokenType::Function, std::move(s)}; }
E Url(std::string s) { return E{TokenType::Url, std::move(s)}; }
E Hash(std::string s, HashType h) { E e{TokenType::Hash, std::move(s)}; e.hash = h; return e; }
E Delim(char32_t c) { E e = plain(TokenType::Delimiter); e.delim = c; return e; }
E Rng(uint32_t a, uint32_t b) { E e = plain(TokenType::UnicodeRange); e.a = a; e.b = b; return e; }
E Num(NumericType t, double v, Sign s) { E e = plain(TokenType::Number); e.nt = t; e.num = v; e.sign = s; return e; }
E Dim(NumericType t, double v, std::string u) { E e{TokenType::Dimension, std::move(u)}; e.nt = t; e.num = v; return e; }
E Pct(NumericType t, double v) { E e = plain(TokenType::Percentage); e.nt = t; e.num = v; return e; }

const E WS = plain(TokenType::Whitespace), Colon = plain(TokenType::Colon), Semicolon = plain(TokenType::Semicolon),
        Comma = plain(TokenType::Comma), IncludeMatch = plain(TokenType::IncludeMatch),
        DashMatch = plain(TokenType::DashMatch), PrefixMatch = plain(TokenType::PrefixMatch),
        SuffixMatch = plain(TokenType::SuffixMatch), SubstringMatch = plain(TokenType::SubstringMatch),
        Column = plain(TokenType::Column), Cdo = plain(TokenType::CDO), Cdc = plain(TokenType::CDC),
        LP = plain(TokenType::LeftParen), RP = plain(TokenType::RightParen),
        LB = plain(TokenType::LeftBracket), RB = plain(TokenType::RightBracket),
        LC = plain(TokenType::LeftBrace), RC = plain(TokenType::RightBrace),
        BadString = plain(TokenType::BadString), BadUrl = plain(TokenType::BadUrl);

const NumericType I = NumericType::Integer, N = NumericType::Number;
const Sign None = Sign::None, Plus = Sign::Plus, Minus = Sign::Minus;
const HashType HId = HashType::Id, HUn = HashType::Unrestricted;

std::string U(uint32_t cp)
{
    std::string o;
    if (cp < 0x80) o.push_back(char(cp));
    else if (cp < 0x800) { o.push_back(char(0xC0 | cp >> 6)); o.push_back(char(0x80 | (cp & 0x3F))); }
    else if (cp < 0x10000) { o.push_back(char(0xE0 | cp >> 12)); o.push_back(char(0x80 | ((cp >> 6) & 0x3F))); o.push_back(char(0x80 | (cp & 0x3F))); }
    else { o.push_back(char(0xF0 | cp >> 18)); o.push_back(char(0x80 | ((cp >> 12) & 0x3F))); o.push_back(char(0x80 | ((cp >> 6) & 0x3F))); o.push_back(char(0x80 | (cp & 0x3F))); }
    return o;
}
const std::string R = U(0xFFFD);

bool same(const E &e, const Token &t)
{
    if (e.type != t.type) return false;
    switch (e.type) {
    case TokenType::Delimiter: return e.delim == t.delim;
    case TokenType::Ident: case TokenType::Function: case TokenType::String: case TokenType::Url:
        return e.value == t.value;
    case TokenType::Dimension:
        return e.value == t.value && e.nt == t.numeric_type && std::fabs(e.num - t.number) <= 1e-9 * std::fabs(e.num);
    case TokenType::Number:
        if (e.sign != t.sign) return false;
        [[fallthrough]];
    case TokenType::Percentage:
        return e.nt == t.numeric_type && std::fabs(e.num - t.number) <= 1e-9 * std::fabs(e.num);
    case TokenType::UnicodeRange: return e.a == t.range.start && e.b == t.range.end;
    case TokenType::Hash: return e.value == t.value && e.hash == t.hash;
    case TokenType::AtKeyword: return e.value == t.value;
    default: return true;
    }
}

void check(const std::string &in, std::vector<E> want, bool unicode = false)
{
    g_cases++;
    while (want.size() < 3) want.push_back(plain(TokenType::End));
    Tokenizer tz(in);
    tz.set_unicode_ranges_allowed(unicode);
    for (int i = 0; i < 3; i++) {
        Token t = tz.next();
        if (!same(want[size_t(i)], t)) {
            g_fail++;
            std::string show;
            for (unsigned char c : in) { char b[8]; std::snprintf(b, sizeof b, c < 32 || c > 126 ? "\\x%02x" : "%c", c); show += b; }
            std::printf("FAIL \"%s\" token %d: want type %d \"%s\", got type %d \"%.*s\"\n", show.c_str(), i,
                        int(want[size_t(i)].type), want[size_t(i)].value.c_str(), int(t.type), int(t.value.size()), t.value.data());
            return;
        }
        if (t.type == TokenType::End) return;
    }
}
void checkU(const std::string &in, std::vector<E> want) { check(in, std::move(want), true); }

} // namespace

#define T(in, ...) check(in, std::vector<E>{__VA_ARGS__})
#define TU(in, ...) checkU(in, std::vector<E>{__VA_ARGS__})

int main()
{
    /* SingleCharacterTokens */
    T("(", LP); T(")", RP); T("[", LB); T("]", RB); T(",", Comma); T(":", Colon); T(";", Semicolon);
    T(")[", RP, LB); T("[)", LB, RP); T("{}", LC, RC); T(",,", Comma, Comma);
    /* MultipleCharacterTokens */
    T("~=", IncludeMatch); T("|=", DashMatch); T("^=", PrefixMatch); T("$=", SuffixMatch); T("*=", SubstringMatch);
    T("||", Column); T("|||", Column, Delim('|')); T("<!--", Cdo); T("<!---", Cdo, Delim('-')); T("-->", Cdc);
    /* DelimiterToken */
    T("^", Delim('^')); T("*", Delim('*')); T("%", Delim('%')); T("~", Delim('~')); T("|", Delim('|'));
    T("&", Delim('&')); T("\x7f", Delim(0x7f)); T("\1", Delim(1)); T("~-", Delim('~'), Delim('-'));
    T("^|", Delim('^'), Delim('|')); T("$~", Delim('$'), Delim('~')); T("*^", Delim('*'), Delim('^'));
    /* WhitespaceTokens */
    T("   ", WS); T("\n\rS", WS, Ident("S")); T("   *", WS, Delim('*')); T("\r\n\f\t2", WS, Num(I, 2, None));
    /* Escapes */
    T("hel\\6Co", Ident("hello")); T("\\26 B", Ident("&B")); T("'hel\\6c o'", Str("hello"));
    T("'spac\\65\r\ns'", Str("spaces")); T("spac\\65\r\ns", Ident("spaces"));
    T("spac\\65\n\rs", Ident("space"), WS, Ident("s")); T("sp\\61\tc\\65\fs", Ident("spaces"));
    T("hel\\6c  o", Ident("hell"), WS, Ident("o")); T("test\\\n", Ident("test"), Delim('\\'), WS);
    T("test\\D799", Ident("test" + U(0xD799))); T("\\E000", Ident(U(0xE000))); T("te\\s\\t", Ident("test"));
    T("spaces\\ in\\\tident", Ident("spaces in\tident")); T("\\.\\,\\:\\!", Ident(".,:!"));
    T("\\\r", Delim('\\'), WS); T("\\\f", Delim('\\'), WS); T("\\\r\n", Delim('\\'), WS);
    T("null\\\0"s, Ident("null" + R)); T("null\\\0\0"s, Ident("null" + R + R));
    T("null\\0", Ident("null" + R)); T("null\\0000", Ident("null" + R)); T("large\\110000", Ident("large" + R));
    T("large\\23456a", Ident("large" + R)); T("surrogate\\D800", Ident("surrogate" + R));
    T("surrogate\\0DABC", Ident("surrogate" + R)); T("\\00DFFFsurrogate", Ident(R + "surrogate"));
    T("\\10fFfF", Ident(U(0x10ffff))); T("\\10fFfF0", Ident(U(0x10ffff) + "0"));
    T("\\10000000", Ident(U(0x100000) + "00")); T("eof\\", Ident("eof" + R));
    { std::string esc, exp; for (int i = 0; i < 400; i++) { esc += "segment\\:"; exp += "segment:"; } T(esc, Ident(exp)); }
    { std::string esc, exp; for (int i = 0; i < 2000; i++) { esc += "abcdefghijklmnop\\."; exp += "abcdefghijklmnop."; } T(esc, Ident(exp)); }
    {
        std::string many; for (int i = 0; i < 3000; i++) many += ".w-\\[24px\\] ";
        Tokenizer tz(many); int count = 0; g_cases++;
        for (Token t = tz.next(); t.type != TokenType::End; t = tz.next())
            if (t.type == TokenType::Ident) { if (t.value != "w-[24px]") { g_fail++; std::printf("FAIL many escaped\n"); break; } count++; }
        if (count != 3000) { g_fail++; std::printf("FAIL many escaped count %d\n", count); }
    }
    T("abcdefghijklmnop\\:x", Ident("abcdefghijklmnop:x")); T("abcdefghijklmno\\:x", Ident("abcdefghijklmno:x"));
    T("abcdefghijklmnopq\\:x", Ident("abcdefghijklmnopq:x"));
    T("\\:abcdefghijklmnopqrstuvwxyz", Ident(":abcdefghijklmnopqrstuvwxyz"));
    T("caf\u00e9\\:x", Ident("caf\u00e9:x")); T("na\\:\u00efve", Ident("na:\u00efve"));
    T("a\\:\u2026b", Ident("a:\u2026b")); T("a\\:\U0001F600b", Ident("a:\U0001F600b"));
    T("\u2026\\:a", Ident("\u2026:a")); T("a\\e9 b", Ident("a\u00e9b")); T("a\\2026 b", Ident("a\u2026b"));
    T("a\\:\\", Ident("a:" + R)); T("a\\:\\\n", Ident("a:"), Delim('\\'), WS);
    T("a\\:\0b"s, Ident("a:" + R + "b")); T("a\\:b\\\0"s, Ident("a:b" + R));
    /* IdentToken */
    T("simple-ident", Ident("simple-ident")); T("testing123", Ident("testing123")); T("hello!", Ident("hello"), Delim('!'));
    T("world\5", Ident("world"), Delim(5)); T("_under score", Ident("_under"), WS, Ident("score"));
    T("-_underscore", Ident("-_underscore")); T("-text", Ident("-text")); T("-\\6d", Ident("-m"));
    T("--abc", Ident("--abc")); T("--", Ident("--")); T("--11", Ident("--11")); T("---", Ident("---"));
    T(U(0x2003), Ident(U(0x2003))); T(U(0xA0), Ident(U(0xA0))); T(U(0x1234), Ident(U(0x1234)));
    T(U(0x12345), Ident(U(0x12345))); T("\0"s, Ident(R)); T("-\0"s, Ident("-" + R)); T("ab\0c"s, Ident("ab" + R + "c"));
    T(U(0xD800), Ident(R)); T("foo" + U(0xD800), Ident("foo" + R)); T(U(0xD800) + "foo", Ident(R + "foo"));
    T("f" + U(0xD800) + "oo", Ident("f" + R + "oo")); T(U(0xDBFF), Ident(R)); T(U(0xDC00), Ident(R)); T(U(0xDFFF), Ident(R));
    T(U(0x10000), Ident(U(0x10000))); T(U(0x1F600), Ident(U(0x1F600))); T("foo" + U(0x1F600), Ident("foo" + U(0x1F600)));
    T(U(0x1F600) + "foo", Ident(U(0x1F600) + "foo")); T(U(0x10FFFF), Ident(U(0x10FFFF)));
    T("abcdefghijklmnopqr" + U(0xD800), Ident("abcdefghijklmnopqr" + R));
    T("abcdefghijklmnopqr" + U(0xDC00), Ident("abcdefghijklmnopqr" + R));
    T("abcdefghijklmnopqr" + U(0xD800) + "suffix", Ident("abcdefghijklmnopqr" + R + "suffix"));
    T("abcdefghijklmnopqr" + U(0x1F600), Ident("abcdefghijklmnopqr" + U(0x1F600)));
    T("abcdefghijklmnopqr" + U(0x1F600) + "suffix", Ident("abcdefghijklmnopqr" + U(0x1F600) + "suffix"));
    /* FunctionToken */
    T("scale(2)", Func("scale"), Num(I, 2, None), RP); T("foo-bar\\ baz(", Func("foo-bar baz"));
    T("fun\\(ction(", Func("fun(ction")); T("-foo(", Func("-foo")); T("url(\"foo.gif\"", Func("url"), Str("foo.gif"));
    T("foo(  'bar.gif'", Func("foo"), WS, Str("bar.gif")); T("url(  'bar.gif'", Func("url"), Str("bar.gif"));
    /* AtKeywordToken */
    T("@at-keyword", AtKw("at-keyword")); T("@testing123", AtKw("testing123")); T("@hello!", AtKw("hello"), Delim('!'));
    T("@-text", AtKw("-text")); T("@--abc", AtKw("--abc")); T("@--", AtKw("--")); T("@--11", AtKw("--11"));
    T("@---", AtKw("---")); T("@\\ ", AtKw(" ")); T("@-\\ ", AtKw("- ")); T("@-\0"s, AtKw("-" + R));
    T("@@", Delim('@'), Delim('@')); T("@2", Delim('@'), Num(I, 2, None)); T("@-1", Delim('@'), Num(I, -1, Minus));
    /* UrlToken */
    T("url(foo.gif)", Url("foo.gif")); T("urL(https://example.com/cats.png)", Url("https://example.com/cats.png"));
    T("uRl(what-a.crazy^URL~this\\ is!)", Url("what-a.crazy^URL~this is!")); T("uRL(123#test)", Url("123#test"));
    T("Url(escapes\\ \\\"\\'\\)\\()", Url("escapes \"')(")); T("UrL(   whitespace   )", Url("whitespace"));
    T("URl( whitespace-eof ", Url("whitespace-eof")); T("URL(eof", Url("eof")); T("url(not/*a*/comment)", Url("not/*a*/comment"));
    T("urL()", Url("")); T("uRl(white space),", BadUrl, Comma); T("Url(b(ad),", BadUrl, Comma);
    T("uRl(ba'd):", BadUrl, Colon); T("urL(b\"ad):", BadUrl, Colon); T("uRl(b\"ad):", BadUrl, Colon);
    T("Url(b\\\rad):", BadUrl, Colon); T("url(b\\\nad):", BadUrl, Colon);
    T("url(/*'bad')*/", BadUrl, Delim('*'), Delim('/')); T("url(ba'd\\\\))", BadUrl, RP);
    /* StringToken */
    T("'text'", Str("text")); T("\"text\"", Str("text")); T("'testing, 123!'", Str("testing, 123!"));
    T("'es\\'ca\\\"pe'", Str("es'ca\"pe")); T("'\"quotes\"'", Str("\"quotes\"")); T("\"'quotes'\"", Str("'quotes'"));
    T("\"mismatch'", Str("mismatch'")); T("'text\5\t\13'", Str("text\5\t\13")); T("\"end on eof", Str("end on eof"));
    T("'esca\\\nped'", Str("escaped")); T("\"esc\\\faped\"", Str("escaped")); T("'new\\\rline'", Str("newline"));
    T("\"new\\\r\nline\"", Str("newline")); T("'bad\nstring", BadString, WS, Ident("string"));
    T("'bad\rstring", BadString, WS, Ident("string")); T("'bad\r\nstring", BadString, WS, Ident("string"));
    T("'bad\fstring", BadString, WS, Ident("string")); T("'\0'"s, Str(R)); T("'hel\0lo'"s, Str("hel" + R + "lo"));
    T("'h\\65l\0lo'"s, Str("hel" + R + "lo"));
    /* HashToken */
    T("#id-selector", Hash("id-selector", HId)); T("#FF7700", Hash("FF7700", HId)); T("#3377FF", Hash("3377FF", HUn));
    T("#\\ ", Hash(" ", HId)); T("#\0"s, Hash(R, HId)); T("#-\0"s, Hash("-" + R, HId)); T("# ", Delim('#'), WS);
    T("#\\\n", Delim('#'), Delim('\\'), WS); T("#\\\r\n", Delim('#'), Delim('\\'), WS); T("#!", Delim('#'), Delim('!'));
    /* NumberToken */
    T("10", Num(I, 10, None)); T("12.0", Num(N, 12, None)); T("+45.6", Num(N, 45.6, Plus)); T("-7", Num(I, -7, Minus));
    T("010", Num(I, 10, None)); T("10e0", Num(N, 10, None)); T("12e3", Num(N, 12000, None)); T("3e+1", Num(N, 30, None));
    T("12E-1", Num(N, 1.2, None)); T(".7", Num(N, 0.7, None)); T("-.3", Num(N, -0.3, Minus));
    T("+637.54e-2", Num(N, 6.3754, Plus)); T("-12.34E+2", Num(N, -1234, Minus));
    T("+ 5", Delim('+'), WS, Num(I, 5, None)); T("-+12", Delim('-'), Num(I, 12, Plus)); T("+-21", Delim('+'), Num(I, -21, Minus));
    T("++22", Delim('+'), Num(I, 22, Plus)); T("13.", Num(I, 13, None), Delim('.'));
    T("1.e2", Num(I, 1, None), Delim('.'), Ident("e2")); T("2e3.5", Num(N, 2000, None), Num(N, 0.5, None));
    T("2e3.", Num(N, 2000, None), Delim('.')); T("1000000000000000000000000", Num(I, 1e24, None));
    /* DimensionToken */
    T("10px", Dim(I, 10, "px")); T("12.0em", Dim(N, 12, "em")); T("-12.0em", Dim(N, -12, "em"));
    T("+45.6__qem", Dim(N, 45.6, "__qem")); T("5e", Dim(I, 5, "e")); T("5px-2px", Dim(I, 5, "px-2px"));
    T("5e-", Dim(I, 5, "e-")); T("5\\ ", Dim(I, 5, " ")); T("40\\70\\78", Dim(I, 40, "px")); T("4e3e2", Dim(N, 4000, "e2"));
    T("0x10px", Dim(I, 0, "x10px")); T("4unit ", Dim(I, 4, "unit"), WS); T("1-\0"s, Dim(I, 1, "-" + R));
    T("5e+", Dim(I, 5, "e"), Delim('+')); T("2e.5", Dim(I, 2, "e"), Num(N, 0.5, None));
    T("2e+.5", Dim(I, 2, "e"), Num(N, 0.5, Plus));
    /* PercentageToken */
    T("10%", Pct(I, 10)); T("+12.0%", Pct(N, 12)); T("-48.99%", Pct(N, -48.99)); T("6e-1%", Pct(N, 0.6));
    T("5%%", Pct(I, 5), Delim('%'));
    /* UnicodeRangeToken */
    TU("u+012345-123456", Rng(0x012345, 0x123456)); TU("U+1234-2345", Rng(0x1234, 0x2345)); TU("u+222-111", Rng(0x222, 0x111));
    TU("U+CafE-d00D", Rng(0xcafe, 0xd00d)); TU("U+2??", Rng(0x200, 0x2ff)); TU("U+ab12??", Rng(0xab1200, 0xab12ff));
    TU("u+??????", Rng(0, 0xffffff)); TU("u+??", Rng(0, 0xff));
    TU("u+222+111", Rng(0x222, 0x222), Num(I, 111, Plus)); TU("u+12345678", Rng(0x123456, 0x123456), Num(I, 78, None));
    TU("u+123-12345678", Rng(0x123, 0x123456), Num(I, 78, None)); TU("u+cake", Rng(0xca, 0xca), Ident("ke"));
    TU("u+1234-gggg", Rng(0x1234, 0x1234), Ident("-gggg")); TU("U+ab12???", Rng(0xab1200, 0xab12ff), Delim('?'));
    TU("u+a1?-123", Rng(0xa10, 0xa1f), Num(I, -123, Minus)); TU("u+1??4", Rng(0x100, 0x1ff), Num(I, 4, None));
    T("u+z", Ident("u"), Delim('+'), Ident("z")); T("u+", Ident("u"), Delim('+'));
    T("u+-543", Ident("u"), Delim('+'), Num(I, -543, Minus));
    T("u+012345", Ident("u"), Num(I, 12345, Plus)); T("u+a", Ident("u"), Delim('+'), Ident("a")); TU("u+a", Rng(0xa, 0xa));
    /* CommentToken */
    T("/*comment*/a", Ident("a")); T("/**\\2f**//", Delim('/')); T("/**y*a*y**/ ", WS); T(",/* \n :) \n */)", Comma, RP);
    T(":/*/*/", Colon); T("/**/*", Delim('*')); T(";/******", Semicolon);

    /* block bookkeeping: a close with nothing open is not a block end */
    { g_cases++; Tokenizer tz("(a)) "); Token a = tz.next(), b = tz.next(), c = tz.next(), d = tz.next();
      if (a.block != BlockType::Start || c.block != BlockType::End || d.block != BlockType::None || b.type != TokenType::Ident) { g_fail++; std::printf("FAIL blocks\n"); } }
    /* offsets */
    { g_cases++; Tokenizer tz("ab  cd"); tz.next(); size_t e1 = tz.offset(); tz.next(); tz.next();
      if (e1 != 2 || tz.previous_offset() != 4 || tz.offset() != 6) { g_fail++; std::printf("FAIL offsets\n"); } }
    /* comments as tokens */
    { g_cases++; Tokenizer tz("a/*x*/b"); tz.next(); Token c = tz.next_with_comments(); if (c.type != TokenType::Comment) { g_fail++; std::printf("FAIL comment token\n"); } }
    /* function ids */
    { g_cases++; Tokenizer tz("calc(1)"); Token f = tz.next(); if (f.type != TokenType::Function || f.id != value_by_name("calc") ) { g_fail++; std::printf("FAIL function id\n"); } }

    std::printf("tokenizer: %d cases, %d failed\n", g_cases, g_fail);
    return g_fail != 0;
}
