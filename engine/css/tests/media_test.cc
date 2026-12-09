/* @media and @supports evaluation. */
#include "../src/media/media_query.h"

#include <cstdio>

using namespace veyra::css;

namespace {
int fail = 0;

bool media(const char *q, const MediaValues &v = {})
{
    std::string src = q;
    Tokenizer tz(src);
    auto t = tz.all();
    return media_matches(t.data(), t.size(), v);
}
bool supports(const char *q)
{
    std::string src = q;
    Tokenizer tz(src);
    auto t = tz.all();
    return supports_matches(t.data(), t.size());
}
void m(const char *q, bool want, const MediaValues &v = {})
{
    if (media(q, v) != want) { fail++; std::printf("FAIL @media %s: want %d\n", q, want); }
}
void sp(const char *q, bool want)
{
    if (supports(q) != want) { fail++; std::printf("FAIL @supports %s: want %d\n", q, want); }
}
} // namespace

int main()
{
    MediaValues v; /* 1280x800 screen, light, 1dppx */
    m("", true);
    m("all", true);
    m("screen", true);
    m("print", false);
    m("not print", true);
    m("not screen", false);
    m("only screen", true);
    m("tv", false);
    m("(min-width: 1000px)", true);
    m("(min-width: 1281px)", false);
    m("(max-width: 1280px)", true);
    m("(width: 1280px)", true);
    m("(width >= 1000px)", true);
    m("(width > 1280px)", false);
    m("(1000px <= width <= 1500px)", true);
    m("(1000px < width < 1280px)", false);
    m("(width <= 1000px) or (height >= 800px)", true);
    m("screen and (min-width: 600px) and (max-width: 2000px)", true);
    m("screen and (min-width: 600px) and (max-width: 1000px)", false);
    m("(min-width: 40em)", true);  /* 640px */
    m("(min-width: 80em)", true);  /* 1280px: equal */
    m("(min-width: 81em)", false);
    m("(orientation: landscape)", true);
    m("(orientation: portrait)", false);
    m("(aspect-ratio: 16/10)", true);
    m("(min-aspect-ratio: 1/1)", true);
    m("(prefers-color-scheme: dark)", false);
    m("(prefers-color-scheme: light)", true);
    m("(hover: hover) and (pointer: fine)", true);
    m("(hover)", true);
    m("(prefers-reduced-motion: reduce)", false);
    m("(prefers-reduced-motion)", false);
    m("(min-resolution: 2dppx)", false);
    m("(min-resolution: 96dpi)", true);
    m("(color)", true);
    m("(min-color: 8)", true);
    m("(monochrome)", false);
    m("not (min-width: 2000px)", true);
    m("(min-width: 2000px), (max-width: 1500px)", true);
    m("(min-width: 2000px), print", false);
    m("(bogus-feature: 1)", false);
    m("not (bogus-feature: 1)", false); /* unknown stays unknown */
    m("(min-width: banana)", false);
    m("screen and", false);
    m("and screen", false);
    m("(width) and (height) or (color)", false); /* mixing and/or without parens is invalid */
    m("((min-width: 1px) and (color))", true);
    m("not ((min-width: 1px) and (color))", false);
    m("(min-width: 1px) and (not (hover: none))", true);
    MediaValues d = v;
    d.dark = true; d.reduced_motion = true; d.print = true; d.width = 500; d.height = 900; d.can_hover = false;
    d.pointer = MediaValues::Pointer::Coarse;
    m("(prefers-color-scheme: dark)", true, d);
    m("(prefers-reduced-motion: reduce)", true, d);
    m("print", true, d);
    m("screen", false, d);
    m("(orientation: portrait)", true, d);
    m("(hover: none) and (pointer: coarse)", true, d);
    m("(max-width: 600px)", true, d);

    sp("(display: grid)", true);
    sp("(display: bogus)", false);
    sp("(bogus: 1)", false);
    sp("(--custom: anything)", true);
    sp("not (display: bogus)", true);
    sp("(display: flex) and (color: red)", true);
    sp("(display: flex) and (color: nonsense)", false);
    sp("(display: bogus) or (color: red)", true);
    sp("(display: flex) and (color: red) or (width: 1px)", false);
    sp("selector(a > b)", true);
    sp("selector(a >)", false);
    sp("selector(:is(a, b):has(> c))", true);
    sp("font-tech(color-COLRv1)", false);
    sp("((display: flex))", true);
    sp("(margin: 1px 2px)", true);
    sp("(margin: 1px 2px 3px 4px 5px)", false);

    /* through the rule set */
    {
        ParseOptions o;
        o.check = check_declaration;
        auto sheet = parse_stylesheet("@media (min-width: 2000px){a{width:1px}} @media (max-width: 2000px){a{width:2px}} @supports (display:grid){a{height:3px}} @supports (display:bogus){a{height:4px}}", o);
        RuleSet rs;
        rs.build({ { sheet.get(), CascadeOrigin::Author } }, rule_conditions(v));
        if (rs.size() != 2) { fail++; std::printf("FAIL rule set conditions: %zu entries\n", rs.size()); }
    }
    std::printf("media: %d failed\n", fail);
    return fail ? 1 : 0;
}
