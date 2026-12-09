#include "../src/values/color.h"
#include "../src/compute/colors.h"
#include "../src/parser/tokenizer.h"
#include <cstdio>
using namespace veyra::css;
struct Case { const char *in, *want; };
static const Case kCases[] = {
    { "#f00", "rgb(255, 0, 0)" },
    { "#F008", "rgba(255, 0, 0, 0.533)" },
    { "#abc", "rgb(170, 187, 204)" },
    { "rgb(255 0 0 / 50%)", "rgba(255, 0, 0, 0.5)" },
    { "rgb(255, 0, 0)", "rgb(255, 0, 0)" },
    { "rgba(1, 2, 3, 0.5)", "rgba(1, 2, 3, 0.5)" },
    { "rgb(10%, 20%, 30%)", "rgb(26, 51, 77)" },
    { "rgb(300 -5 0)", "rgb(255, 0, 0)" },
    { "hsl(120 100% 50%)", "rgb(0, 255, 0)" },
    { "hsl(120deg, 100%, 50%)", "rgb(0, 255, 0)" },
    { "hwb(0 0% 0%)", "rgb(255, 0, 0)" },
    { "lab(50 40 30)", "lab(50 40 30)" },
    { "lch(50 40 30)", "lch(50 40 30)" },
    { "oklab(0.5 0.1 0.1)", "oklab(0.5 0.1 0.1)" },
    { "oklch(0.7 0.1 120)", "oklch(0.7 0.1 120)" },
    { "color(display-p3 1 0 0)", "color(display-p3 1 0 0)" },
    { "color(srgb 0.5 0.5 0.5 / 0.5)", "color(srgb 0.5 0.5 0.5 / 0.5)" },
    { "color(xyz 0.2 0.3 0.4)", "color(xyz-d65 0.2 0.3 0.4)" },
    { "color-mix(in srgb, red, blue)", "color(srgb 0.5 0 0.5)" },
    { "color-mix(in srgb, red 25%, blue)", "color(srgb 0.25 0 0.75)" },
    { "color-mix(in oklch, red, blue)", "oklch(0.539985 0.285449 326.643)" },
    { "light-dark(red, blue)", "rgb(255, 0, 0)" },
    { "rgb(from red r g b)", "color(srgb 1 0 0)" },
    { "rgb(from #336699 calc(r + 10) g b)", "color(srgb 0.239216 0.4 0.6)" },
    { "hsl(from blue calc(h + 60) s l)", "color(srgb 1 0 1)" },
    { "rgb(from red r g b / 50%)", "color(srgb 1 0 0 / 0.5)" },
    { "alpha(from red / 0.5)", "color(srgb 1 0 0 / 0.5)" },
    { "rebeccapurple", "rgb(102, 51, 153)" },
    { "transparent", "rgba(0, 0, 0, 0)" },
    { "currentcolor", "rgb(51, 102, 153)" },
    { "Canvas", "rgb(255, 255, 255)" },
    { "rgb(none 0 0)", "rgb(0, 0, 0)" },
    { "rgb(1 2, 3)", "(invalid)" },
    { "rgb(10%, 20, 30)", "(invalid)" },
    { "#ggg", "(invalid)" },
    { "#12345", "(invalid)" },
    { "notacolor", "(invalid)" },
    { "rgb(calc(100 + 55) 0 0)", "rgb(155, 0, 0)" },
    { "rgb(0 calc(50% + 10) 0)", "(invalid)" },
    { "contrast-color(white)", "rgb(0, 0, 0)" },
    { "contrast-color(black)", "rgb(255, 255, 255)" },
};

static std::string run(const char *css)
{
    std::string src = css;
    Tokenizer tz(src);
    auto toks = tz.all();
    Stream s(toks.data(), toks.size());
    Context ctx;
    Maybe v = consume_color(s, ctx);
    if (!v || !s.at_end())
        return "(invalid)";
    ColorEnv env;
    Value current = Value::color(0x336699ff);
    env.currentcolor = &current;
    auto c = compute_color(*v, env);
    return c ? serialize(*c) : "(no compute)";
}

int main()
{
    int fail = 0;
    for (const Case &c : kCases) {
        std::string got = run(c.in);
        if (got != c.want) {
            fail++;
            std::printf("FAIL \"%s\": want \"%s\", got \"%s\"\n", c.in, c.want, got.c_str());
        }
    }
    std::printf("colors: %zu cases, %d failed\n", sizeof(kCases) / sizeof(kCases[0]), fail);
    return fail != 0;
}
