/* Declaration grammars: each case is the property, the value, and the longhands it sets
   ("[name=value]..."), or INVALID. The expectations were read against Chrome's behavior. */
#include "../src/values/longhands.h"
#include "../src/parser/rule.h"
#include "../src/parser/tokenizer.h"
#include <cstdio>
using namespace veyra::css;

struct Case { const char *prop, *value, *want; };
static const Case kCases[] = {
    { "display", "flex", "[display=flex]" },
    { "display", "bogus", "INVALID" },
    { "width", "calc(100% - 10px)", "[width=calc(100% - 10px)]" },
    { "width", "-5px", "INVALID" },
    { "width", "fit-content", "[width=fit-content]" },
    { "margin", "1px 2px", "[margin-top=1px] [margin-right=2px] [margin-bottom=1px] [margin-left=2px]" },
    { "margin", "1px 2px 3px 4px auto", "INVALID" },
    { "padding", "10px", "[padding-top=10px] [padding-right=10px] [padding-bottom=10px] [padding-left=10px]" },
    { "border", "1px solid red", "[border-top-width=1px] [border-right-width=1px] [border-bottom-width=1px] [border-left-width=1px] [border-top-style=solid] [border-right-style=solid] [border-bottom-style=solid] [border-left-style=solid] [border-top-color=red] [border-right-color=red] [border-bottom-color=red] [border-left-color=red] [border-image-source=initial] [border-image-slice=initial] [border-image-width=initial] [border-image-outset=initial] [border-image-repeat=initial]" },
    { "border", "solid", "[border-top-style=solid] [border-right-style=solid] [border-bottom-style=solid] [border-left-style=solid] [border-top-color=initial] [border-top-width=initial] [border-right-color=initial] [border-right-width=initial] [border-bottom-color=initial] [border-bottom-width=initial] [border-left-color=initial] [border-left-width=initial] [border-image-source=initial] [border-image-slice=initial] [border-image-width=initial] [border-image-outset=initial] [border-image-repeat=initial]" },
    { "border-top", "2px dashed", "[border-top-width=2px] [border-top-style=dashed] [border-top-color=initial]" },
    { "outline", "none", "[outline-style=none] [outline-color=initial] [outline-width=initial]" },
    { "border-radius", "4px 8px / 2px", "[border-top-left-radius=4px 2px] [border-top-right-radius=8px 2px] [border-bottom-right-radius=4px 2px] [border-bottom-left-radius=8px 2px]" },
    { "color", "red", "[color=red]" },
    { "color", "notacolor", "INVALID" },
    { "font-family", "\"Helvetica Neue\", Arial, sans-serif", "[font-family=\"Helvetica Neue\", Arial, sans-serif]" },
    { "font", "12px/1.5 Arial", "[font-size=12px] [line-height=1.5] [font-family=Arial] [font-style=initial] [font-variant-ligatures=initial] [font-variant-caps=initial] [font-variant-numeric=initial] [font-variant-east-asian=initial] [font-variant-alternates=initial] [font-variant-position=initial] [font-variant-emoji=initial] [font-weight=initial] [font-stretch=initial] [font-optical-sizing=initial] [font-size-adjust=initial] [font-kerning=initial] [font-feature-settings=initial] [font-variation-settings=initial] [font-language-override=initial]" },
    { "font", "italic bold 14px \"Fira Code\", monospace", "[font-style=italic] [font-weight=bold] [font-size=14px] [font-family=\"Fira Code\", monospace] [font-variant-ligatures=initial] [font-variant-caps=initial] [font-variant-numeric=initial] [font-variant-east-asian=initial] [font-variant-alternates=initial] [font-variant-position=initial] [font-variant-emoji=initial] [font-stretch=initial] [line-height=initial] [font-optical-sizing=initial] [font-size-adjust=initial] [font-kerning=initial] [font-feature-settings=initial] [font-variation-settings=initial] [font-language-override=initial]" },
    { "flex", "1", "[flex-grow=1] [flex-shrink=1] [flex-basis=0%]" },
    { "flex", "none", "[flex-grow=0] [flex-shrink=0] [flex-basis=auto]" },
    { "flex", "1 1 0px", "[flex-grow=1] [flex-shrink=1] [flex-basis=0px]" },
    { "flex-flow", "row wrap", "[flex-direction=row] [flex-wrap=wrap]" },
    { "gap", "10px 20px", "[row-gap=10px] [column-gap=20px]" },
    { "overflow", "hidden auto", "[overflow-x=hidden] [overflow-y=auto]" },
    { "background", "url(a.png) no-repeat center / cover, #fff", "[background-image=url(\"a.png\"), none] [background-position-x=center, 0%] [background-position-y=center, 0%] [background-size=cover, auto] [background-repeat=no-repeat, repeat] [background-attachment=scroll, scroll] [background-origin=padding-box, padding-box] [background-clip=border-box, border-box] [background-color=rgb(255, 255, 255)]" },
    { "background", "red", "[background-image=none] [background-position-x=0%] [background-position-y=0%] [background-size=auto] [background-repeat=repeat] [background-attachment=scroll] [background-origin=padding-box] [background-clip=border-box] [background-color=red]" },
    { "transition", "opacity .2s ease-in-out, transform 1s", "[transition-property=opacity, transform] [transition-duration=0.2s, 1s] [transition-timing-function=ease-in-out, ease] [transition-delay=0s, 0s] [transition-behavior=normal, normal]" },
    { "animation", "spin 1s linear infinite", "[animation-name=spin] [animation-duration=1s] [animation-timing-function=linear] [animation-delay=0s] [animation-iteration-count=infinite] [animation-direction=normal] [animation-fill-mode=none] [animation-play-state=running] [animation-timeline=initial] [animation-range-start=initial] [animation-range-end=initial]" },
    { "box-shadow", "0 1px 2px rgba(0,0,0,.5), inset 0 0 0 1px red", "[box-shadow=rgba(0, 0, 0, 0.5) 0px 1px 2px, red 0px 0px 0px 1px inset]" },
    { "transform", "translate(10px, 20px) rotate(45deg)", "[transform=translate(10px, 20px) rotate(45deg)]" },
    { "opacity", "0.5", "[opacity=0.5]" },
    { "opacity", "50%", "[opacity=50%]" },
    { "z-index", "3", "[z-index=3]" },
    { "z-index", "auto", "[z-index=auto]" },
    { "line-height", "1.4", "[line-height=1.4]" },
    { "font-weight", "bold", "[font-weight=bold]" },
    { "font-weight", "1200", "INVALID" },
    { "margin", "var(--x) 2px", "[margin-top=] [margin-right=] [margin-bottom=] [margin-left=]" },
    { "margin", "inherit", "[margin-top=inherit] [margin-right=inherit] [margin-bottom=inherit] [margin-left=inherit]" },
    { "text-decoration", "underline dotted red", "[text-decoration-line=underline] [text-decoration-style=dotted] [text-decoration-color=red] [text-decoration-thickness=initial]" },
    { "list-style", "none", "[list-style-type=none] [list-style-position=initial] [list-style-image=initial]" },
    { "position", "absolute", "[position=absolute]" },
    { "text-align", "center", "[text-align=center]" },
    { "cursor", "pointer", "[cursor=pointer]" },
    { "content", "\"x\"", "[content=\"x\"]" },
    { "grid-template-columns", "1fr 2fr", "[grid-template-columns=1fr 2fr]" },
    { "grid-template-columns", "repeat(3, minmax(100px, 1fr)) [end]", "[grid-template-columns=repeat(3, minmax(100px, 1fr)) [end]]" },
    { "grid-template-columns", "none", "[grid-template-columns=none]" },
    { "grid-row", "1 / span 2", "[grid-row-start=1] [grid-row-end=span 2]" },
    { "grid-area", "a / b", "[grid-row-start=a] [grid-column-start=b] [grid-row-end=auto] [grid-column-end=auto]" },
    { "align-items", "center", "[align-items=center]" },
    { "justify-content", "space-between", "[justify-content=space-between]" },
    { "align-content", "safe center", "[align-content=safe center]" },
    { "white-space", "nowrap", "[white-space-collapse=collapse] [text-wrap-mode=nowrap]" },
    { "white-space", "pre-wrap", "[white-space-collapse=preserve] [text-wrap-mode=wrap]" },
    { "text-wrap", "balance", "[text-wrap-style=balance] [text-wrap-mode=initial]" },
    { "transform-origin", "top left", "[transform-origin=top left]" },
    { "background-position", "left 10px, center", "[background-position-x=left, center] [background-position-y=10px, center]" },
    { "object-position", "50% 50%", "[object-position=50% 50%]" },
    { "grid-auto-rows", "minmax(10px, auto)", "[grid-auto-rows=minmax(10px, auto)]" },
    { "tab-size", "4", "[tab-size=4]" },
    { "min-size", "10px", "[min-width=10px] [min-height=10px]" },
    { "padding", "-1px", "INVALID" },
    { "margin", "1px 2px 3px 4px 5px", "INVALID" },
    { "height", "50%", "[height=50%]" },
    { "top", "-10px", "[top=-10px]" },
    { "flex-grow", "-1", "INVALID" },
    { "border-width", "thin 2px", "[border-top-width=thin] [border-right-width=2px] [border-bottom-width=thin] [border-left-width=2px]" },
    { "column-gap", "normal", "[column-gap=normal]" },
    { "transition", "none", "[transition-property=none] [transition-duration=0s] [transition-timing-function=ease] [transition-delay=0s] [transition-behavior=normal]" },
    { "cursor", "url(a.png) 1 2, auto", "[cursor=url(\"a.png\") 1 2, auto]" },
};

static std::string run(const char *prop, const char *value)
{
    PropertyId id = property_by_name(prop);
    std::string src = value;
    Tokenizer tz(src);
    auto toks = tz.all();
    std::vector<Longhand> out;
    Context ctx;
    if (id == PropertyId::Invalid || !parse_declaration(id, toks.data(), toks.size(), ctx, out))
        return "INVALID";
    std::string r;
    for (auto &l : out)
        r += " [" + std::string(property_name(l.id)) + "=" + serialize(l.value) + "]";
    return r.substr(1);
}

int main()
{
    int fail = 0;
    for (const Case &c : kCases) {
        std::string got = run(c.prop, c.value);
        if (got != c.want) {
            fail++;
            std::printf("FAIL %s: %s\n  want %s\n  got  %s\n", c.prop, c.value, c.want, got.c_str());
        }
    }
    /* as the parser's check: invalid values drop their declarations */
    {
        ParseOptions o;
        o.check = check_declaration;
        auto sheet = parse_stylesheet("a { width: 10px; width: -1px; display: bogus; color: red; margin: 1px 2px }", o);
        if (sheet->rules.size() != 1 || sheet->rules[0]->declarations.size() != 3) {
            fail++;
            std::printf("FAIL parser check: %zu declarations kept\n", sheet->rules.empty() ? 0 : sheet->rules[0]->declarations.size());
        }
    }
    /* the grammars that exist */
    int supported = 0;
    for (unsigned i = 1; i < kPropertyCount; i++)
        supported += longhand_supported(static_cast<PropertyId>(i));
    std::printf("declarations: %zu cases, %d failed; %d of %u properties have a grammar\n",
                sizeof(kCases) / sizeof(kCases[0]), fail, supported, kPropertyCount - 1);
    return fail != 0;
}
