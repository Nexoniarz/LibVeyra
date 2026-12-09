#include "../src/values/consume.h"
#include "../src/parser/tokenizer.h"
#include <cstdio>
using namespace veyra::css;
static std::string show(const char *css, int kind)
{
    std::string src = css;
    Tokenizer tz(src);
    std::vector<Token> toks = tz.all();
    Stream s(toks.data(), toks.size());
    s.consume_ws();
    Context ctx;
    Maybe v;
    switch (kind) {
    case 0: v = consume_length_or_percent(s, ctx, ValueRange::All); break;
    case 1: v = consume_number(s, ctx, ValueRange::All); break;
    case 2: v = consume_angle(s, ctx); break;
    case 3: v = consume_length(s, ctx, ValueRange::NonNegative); break;
    case 4: v = consume_integer(s, ctx); break;
    case 5: v = consume_time(s, ctx, ValueRange::All); break;
    }
    return v ? serialize(*v) + (s.at_end() ? "" : "  [rest]") : "(none)";
}
struct Case { int kind; const char *in, *want; };
static const Case kCases[] = {
    { 0, "10px", "10px" },
    { 0, "0", "0px" },
    { 0, "-1px", "-1px" },
    { 0, "calc(1px + 2px)", "calc(3px)" },
    { 0, "calc(100% - 10px)", "calc(100% - 10px)" },
    { 0, "min(10px, 5px)", "calc(5px)" },
    { 0, "max(1px, 2%)", "max(1px, 2%)" },
    { 0, "clamp(1px, 50%, 10px)", "clamp(1px, 50%, 10px)" },
    { 0, "calc(1px + 2)", "(none)" },
    { 0, "calc(2em * 3)", "calc(6em)" },
    { 0, "calc(10px / 4)", "calc(2.5px)" },
    { 0, "calc(10px/0)", "calc(infinity * 1px)" },
    { 0, "calc(1px + (2px * 3))", "calc(7px)" },
    { 0, "round(7.5px, 2px)", "calc(8px)" },
    { 0, "calc(100%/3)", "calc(33.3333%)" },
    { 0, "calc(-1 * 5px)", "calc(-5px)" },
    { 0, "abs(-3px)", "calc(3px)" },
    { 0, "calc(1e3px)", "calc(1000px)" },
    { 0, "1.23456789px", "1.23457px" },
    { 0, "1000000px", "1000000px" },
    { 0, "calc(infinity * 1px)", "calc(infinity * 1px)" },
    { 0, "calc(nan * 1px)", "calc(NaN * 1px)" },
    { 0, "calc(1px+2px)", "(none)" },
    { 0, "calc( 1px - 2px )", "calc(-1px)" },
    { 0, "calc(var(--x))", "(none)" },
    { 0, "10 px", "(none)" },
    { 0, "50%", "50%" },
    { 1, "5", "5" },
    { 1, "1.5", "1.5" },
    { 1, "calc(2 * 3)", "calc(6)" },
    { 1, "calc(pi)", "calc(3.14159)" },
    { 1, "sin(90deg)", "calc(1)" },
    { 1, "calc(1 + 2 * 3)", "calc(7)" },
    { 1, "5px", "(none)" },
    { 1, "sqrt(16)", "calc(4)" },
    { 1, "pow(2, 3)", "calc(8)" },
    { 1, "hypot(3, 4)", "calc(5)" },
    { 1, "atan2(1, 1)", "(none)" },
    { 1, "mod(7, 3)", "calc(1)" },
    { 1, "sign(-2)", "calc(-1)" },
    { 2, "90deg", "90deg" },
    { 2, "0", "(none)" },
    { 2, "1turn", "1turn" },
    { 2, "calc(90deg * 2)", "calc(180deg)" },
    { 2, "100grad", "100grad" },
    { 3, "-5px", "(none)" },
    { 3, "5px", "5px" },
    { 3, "calc(-5px)", "calc(-5px)" },
    { 4, "3", "3" },
    { 4, "3.5", "(none)" },
    { 4, "calc(1 + 2)", "calc(3)" },
    { 5, "1s", "1s" },
    { 5, "200ms", "200ms" },
    { 5, "calc(1s + 500ms)", "calc(1.5s)" },
};

int main()
{
    int fail = 0;
    for (const Case &c : kCases) {
        std::string got = show(c.in, c.kind);
        if (got != c.want) {
            fail++;
            std::printf("FAIL kind %d \"%s\": want \"%s\", got \"%s\"\n", c.kind, c.in, c.want, got.c_str());
        }
    }
    /* units */
    if (unit_by_name("PX") != Unit::Px || unit_by_name("nope") != Unit::Unknown || unit_by_name("__qem") != Unit::QuirkyEm) fail++;
    /* number serialization */
    std::string n;
    serialize_number(0.1 + 0.2, n); if (n != "0.3") { fail++; std::printf("FAIL 0.3: %s\n", n.c_str()); }
    n.clear(); serialize_number(-0.0, n); if (n != "0") fail++;
    n.clear(); serialize_number(123456789, n); if (n != "123456789") { fail++; std::printf("FAIL big: %s\n", n.c_str()); }
    n.clear(); serialize_number(0.00001234567, n); if (n != "0.0000123457") { fail++; std::printf("FAIL small: %s\n", n.c_str()); }
    std::printf("values: %zu cases, %d failed\n", sizeof(kCases) / sizeof(kCases[0]) + 7, fail);
    return fail != 0;
}
