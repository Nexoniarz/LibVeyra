/* Counter styles (box/counter_styles.cc): the predefined styles from the
 * spec's sheet, the six systems, negative, pad, range and fallback,
 * extends, symbols(), and a sheet's own @counter-style rules. */
#include "box/counter_styles.h"
#include "parser/rule.h"

#include <ap_test.h>

#include <cstdio>
#include <string>

using namespace aperture::css;

#define CHECK_IS(got, want)                                                                                          \
    do {                                                                                                             \
        std::string got_ = (got), want_ = (want);                                                                    \
        if (got_ != want_)                                                                                           \
            std::printf("  %s:%d got \"%s\", want \"%s\"\n", __FILE__, __LINE__, got_.c_str(), want_.c_str());       \
        CHECK(got_ == want_);                                                                                        \
    } while (0)

int main()
{
    CounterStyles cs;
    CHECK_IS(cs.representation("decimal", 7), "7");
    CHECK_IS(cs.representation("decimal", -12), "-12");
    CHECK_IS(cs.representation("decimal-leading-zero", 5), "05");
    CHECK_IS(cs.representation("decimal-leading-zero", -5), "-5"); /* the sign counts toward pad */
    CHECK_IS(cs.representation("lower-roman", 1999), "mcmxcix");
    CHECK_IS(cs.representation("upper-roman", 4), "IV");
    CHECK_IS(cs.representation("upper-roman", 4000), "4000"); /* out of range 1-3999: the fallback, decimal */
    CHECK_IS(cs.representation("lower-alpha", 1), "a");
    CHECK_IS(cs.representation("lower-alpha", 27), "aa");
    CHECK_IS(cs.representation("upper-alpha", 0), "0"); /* alphabetic starts at 1 */
    CHECK_IS(cs.representation("lower-greek", 3), "γ");
    CHECK_IS(cs.representation("disc", 5), "•");
    CHECK_IS(cs.representation("cjk-earthly-branch", 1), "子");
    CHECK_IS(cs.representation("cjk-earthly-branch", 13), "一三"); /* fixed runs out: cjk-decimal */
    CHECK_IS(cs.representation("Upper-Roman", 3), "III");          /* predefined names ignore case */
    CHECK_IS(cs.representation("no-such-style", 3), "3");
    CHECK_IS(cs.representation("none", 3), "");
    CHECK_IS(cs.marker("decimal", 3), "3. ");
    CHECK_IS(cs.marker("disc", 1), "• ");
    CHECK_IS(cs.marker("cjk-earthly-branch", 2), "丑、");

    /* a sheet's rules: the systems, extends, and what can't be redefined */
    std::unique_ptr<StyleSheet> sheet = parse_stylesheet(
        "@counter-style stars { system: cyclic; symbols: '*' '+'; suffix: ' ' }"
        "@counter-style thumbs { system: fixed 5; symbols: a b c; fallback: lower-roman }"
        "@counter-style dots { system: symbolic; symbols: '.'; }"
        "@counter-style binary { system: numeric; symbols: '0' '1'; prefix: '['; suffix: ']' }"
        "@counter-style coins { system: additive; additive-symbols: 10 X, 5 V, 1 I }"
        "@counter-style paren { system: extends decimal; suffix: ') ' }"
        "@counter-style padded { system: extends decimal; pad: 3 '0'; negative: '(' ')' }"
        "@counter-style limited { system: extends upper-alpha; range: 1 3 }"
        "@counter-style decimal { system: cyclic; symbols: x }"
        "@counter-style broken { system: numeric; symbols: '0' }",
        ParseOptions {});
    RuleSet rules;
    rules.add(SheetInput { sheet.get(), CascadeOrigin::Author });
    rules.finish();
    cs.collect(rules);
    CHECK_IS(cs.marker("stars", 3), "* ");
    CHECK_IS(cs.representation("thumbs", 6), "b");
    CHECK_IS(cs.representation("thumbs", 9), "ix");
    CHECK_IS(cs.representation("dots", 3), "...");
    CHECK_IS(cs.marker("binary", 5), "[101]");
    CHECK_IS(cs.representation("coins", 17), "XVII");
    CHECK_IS(cs.marker("paren", 4), "4) ");
    CHECK_IS(cs.representation("padded", 7), "007");
    CHECK_IS(cs.representation("padded", -7), "(07)");
    CHECK_IS(cs.representation("limited", 2), "B");
    CHECK_IS(cs.representation("limited", 4), "4");
    CHECK_IS(cs.representation("decimal", 7), "7"); /* decimal can't be redefined */
    CHECK(!cs.has("broken"));                         /* numeric needs two symbols */
    /* symbols() */
    std::unique_ptr<StyleSheet> s2 = parse_stylesheet("a { list-style-type: symbols(cyclic '*' '†') }", ParseOptions {});
    const Value &f = s2->rules[0]->declarations[0].longhands[0].value;
    CHECK_IS(cs.representation(f, 2), "†");
    CHECK_IS(cs.representation(f, 3, true), "* ");
    return TEST_RESULT();
}
