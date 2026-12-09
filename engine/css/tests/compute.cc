/* Computed and resolved values (compute/): colors, ranges, positions,
 * filters, corner shapes, font-weight, overflow, line-height, container
 * units. Each case cascades a small document and reads #t back as
 * getComputedStyle would. */
#include "cascade/cascade.h"
#include "cascade/function_registry.h"
#include "cascade/property_registry.h"
#include "cascade/rule_set.h"
#include "cascade/substitute.h"
#include "cascade/ua_sheet.h"
#include "compute/computed.h"
#include "doc_dom.h"
#include "parser/rule.h"

extern "C" {
#include <aperture/doc/doc.h>
}

#include <ap_test.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace aperture::css;

namespace {

/* #t's resolved value of property in html (its sheets in <style>, its
   declarations in style=""), with the preferred color scheme dark or not */
std::string resolved(const char *html, const char *property, bool dark = false)
{
    ap_doc *doc = ap_doc_parse_basic(html, std::strlen(html));
    DocDom dom(doc);
    RuleSet rules;
    rules.add(SheetInput { &ua_default_sheet(), CascadeOrigin::UserAgent });
    std::vector<std::unique_ptr<StyleSheet>> sheets;
    const ap_node *style = ap_doc_find_id(doc, "sheet");
    if (style && style->first && style->first->text) {
        sheets.push_back(parse_stylesheet(style->first->text, ParseOptions {}));
        rules.add(SheetInput { sheets.back().get(), CascadeOrigin::Author });
    }
    rules.finish();
    PropertyRegistry registry;
    registry.collect(rules);
    FunctionRegistry functions;
    functions.collect(rules);

    const ap_node *target = ap_doc_find_id(doc, "t");
    std::vector<const ap_node *> chain;
    for (const ap_node *n = target; n && n->type == AP_NODE_ELEMENT; n = n->parent)
        chain.push_back(n);
    std::reverse(chain.begin(), chain.end());
    ComputeContext cctx;
    cctx.dark = dark;
    MatchContext match { dom };
    std::shared_ptr<const ComputedStyle> parent, root;
    WritingDirection direction;
    /* the ancestors' styles, for @container */
    std::map<ElementHandle, std::shared_ptr<const ComputedStyle>> styles;
    ContainerLookup containers = [&](ElementHandle e, ContainerInfo &out) {
        auto it = styles.find(e);
        if (it == styles.end())
            return false;
        out = container_info(*it->second, root.get());
        return true;
    };
    for (const ap_node *el : chain) {
        std::vector<Declaration> decls;
        std::unique_ptr<StyleSheet> inline_sheet;
        if (const char *st = ap_node_attr(el, "style"))
            inline_sheet = parse_declarations(st, decls, ParseOptions {});
        CascadeInput in;
        in.rules = &rules;
        in.element = DocDom::handle(el);
        in.match = &match;
        if (inline_sheet) {
            in.inline_style = &decls;
            in.inline_sheet = inline_sheet.get();
        }
        in.parent_direction = direction;
        in.containers = &containers;
        SubstitutionContext sctx;
        sctx.dom = &dom;
        sctx.element = in.element;
        sctx.parent = parent ? &parent->custom() : nullptr;
        sctx.registry = &registry;
        sctx.functions = &functions;
        std::unique_ptr<ResolvedStyle> r = resolve_style(in, sctx);
        TreePosition position;
        element_position(el, position.index, position.count);
        std::shared_ptr<const ComputedStyle> s = compute_style(*r, parent, root.get(), cctx, position);
        direction = s->direction();
        if (!root)
            root = s;
        parent = s;
        styles[in.element] = s;
    }
    std::string out = resolved_value(*parent, property_by_name(property));
    ap_doc_free(doc);
    return out;
}

/* #t with these declarations, in a body with those */
std::string on(const char *decls, const char *property, const char *parent = "", bool dark = false)
{
    std::string html = std::string("<!doctype html><body style=\"") + parent + "\"><div id=t style=\"" + decls +
                       "\"></div>";
    return resolved(html.c_str(), property, dark);
}

#define CHECK_IS(got, want)                                                                                          \
    do {                                                                                                             \
        std::string got_ = (got), want_ = (want);                                                                    \
        if (got_ != want_)                                                                                           \
            std::printf("  got \"%s\", want \"%s\"\n", got_.c_str(), want_.c_str());                                \
        CHECK(got_ == want_);                                                                                        \
    } while (0)

void test_colors()
{
    CHECK_IS(on("color: aliceblue", "color"), "rgb(240, 248, 255)");
    CHECK_IS(on("color: rebeccapurple", "color"), "rgb(102, 51, 153)");
    CHECK_IS(on("color: grey", "color"), "rgb(128, 128, 128)");
    CHECK_IS(on("color: transparent", "color"), "rgba(0, 0, 0, 0)");
    CHECK_IS(on("color: #0f08", "color"), "rgba(0, 255, 0, 0.533)");
    CHECK_IS(on("color: hsl(120 100% 25%)", "color"), "rgb(0, 128, 0)");
    CHECK_IS(on("color: hsl(0 100% 50% / 50%)", "color"), "rgba(255, 0, 0, 0.5)");
    CHECK_IS(on("color: hwb(240 0% 0%)", "color"), "rgb(0, 0, 255)");
    CHECK_IS(on("color: hwb(0 60% 60%)", "color"), "rgb(128, 128, 128)"); /* w + b > 1: gray */
    CHECK_IS(on("color: lab(50 10 -20)", "color"), "lab(50 10 -20)");
    CHECK_IS(on("color: oklch(0.5 0.1 400)", "color"), "oklch(0.5 0.1 40)");
    /* currentcolor in color is the parent's; elsewhere kept, then resolved */
    CHECK_IS(on("color: currentcolor", "color", "color: lime"), "rgb(0, 255, 0)");
    CHECK_IS(on("color: red; border-top-color: currentcolor", "border-top-color"), "rgb(255, 0, 0)");
    CHECK_IS(on("color: red; outline-color: color-mix(in srgb, currentcolor, blue)", "outline-color"),
             "color(srgb 0.5 0 0.5)");
    /* relative colors and alpha() */
    CHECK_IS(on("color: rgb(from red r g b)", "color"), "color(srgb 1 0 0)");
    CHECK_IS(on("color: rgb(from red calc(r / 2) g b)", "color"), "color(srgb 0.5 0 0)");
    CHECK_IS(on("color: hsl(from red calc(h + 120) s l)", "color"), "color(srgb 0 1 0)");
    CHECK_IS(on("color: rgb(from red r g b / calc(alpha / 2))", "color"), "color(srgb 1 0 0 / 0.5)");
    CHECK_IS(on("color: alpha(from rgb(0 0 255 / 0.8) / calc(alpha - 0.3))", "color"), "color(srgb 0 0 1 / 0.5)");
    CHECK_IS(on("color: alpha(from blue / none)", "color"), "color(srgb 0 0 1 / none)");
    CHECK_IS(on("color: rgb(from red none g b)", "color"), "color(srgb none 0 0)");
    CHECK_IS(on("color: lab(from lab(50 10 20) l a b)", "color"), "lab(50 10 20)");
    /* color-mix(): percentages normalized, the alpha multiplier, premultiplied, hues */
    CHECK_IS(on("color: color-mix(in srgb, red, blue)", "color"), "color(srgb 0.5 0 0.5)");
    CHECK_IS(on("color: color-mix(in srgb, red 25%, blue)", "color"), "color(srgb 0.25 0 0.75)");
    CHECK_IS(on("color: color-mix(in srgb, red 20%, blue 30%)", "color"), "color(srgb 0.4 0 0.6 / 0.5)");
    CHECK_IS(on("color: color-mix(in srgb, rgb(255 0 0 / 0), blue)", "color"), "color(srgb 0 0 1 / 0.5)");
    CHECK_IS(on("color: color-mix(in hsl, hsl(350 100% 50%), hsl(10 100% 50%))", "color"),
             "color(srgb 1 0 0)"); /* shorter hue: across 0 */
    CHECK_IS(on("color: color-mix(in hsl longer hue, hsl(0 100% 50%), hsl(20 100% 50%))", "color"),
             "color(srgb 0 0.833333 1)"); /* longer: 0 + 360 and 20 meet at 190 */
    CHECK_IS(on("color: color-mix(in srgb, rgb(none 0 0), rgb(255 0 0))", "color"), "color(srgb 1 0 0)");
    /* one color, three and more (WPT's color-computed-color-mix-function.html) */
    CHECK_IS(on("color: color-mix(in srgb, red)", "color"), "color(srgb 1 0 0)");
    CHECK_IS(on("color: color-mix(in srgb, red 50%)", "color"), "color(srgb 1 0 0 / 0.5)");
    CHECK_IS(on("color: color-mix(in srgb, red, green, blue)", "color"), "color(srgb 0.333333 0.16732 0.333333)");
    CHECK_IS(on("color: color-mix(in srgb, red 50%, green 30%, blue 20%)", "color"),
             "color(srgb 0.5 0.150588 0.2)");
    CHECK_IS(on("color: color-mix(in srgb, red, green, blue, white)", "color"), "color(srgb 0.5 0.37549 0.5)");
    CHECK_IS(on("color: color-mix(in srgb, red 0%)", "color"), "color(srgb 1 0 0 / 0)");
    CHECK_IS(on("color: color-mix(in srgb, red 0%, green 0%, blue 0%)", "color"),
             "color(srgb 0.25 0.12549 0.5 / 0)");
    CHECK_IS(on("color: color-mix(in srgb, red 0%, green 0%, blue 100%)", "color"), "color(srgb 0 0 1)");
    CHECK_IS(on("color: color-mix(in srgb, red 0%, green 0%, blue 50%)", "color"), "color(srgb 0 0 1 / 0.5)");
    CHECK_IS(on("color: color-mix(in srgb, red 0%, blue 0%)", "color"), "color(srgb 0.5 0 0.5 / 0)");
    /* light-dark(), contrast-color(), system colors and their deprecated names */
    CHECK_IS(on("color: light-dark(red, blue)", "color"), "rgb(255, 0, 0)");
    CHECK_IS(on("color: light-dark(red, blue)", "color", "", true), "rgb(0, 0, 255)");
    CHECK_IS(on("color: contrast-color(navy)", "color"), "rgb(255, 255, 255)");
    CHECK_IS(on("color: contrast-color(yellow)", "color"), "rgb(0, 0, 0)");
    CHECK_IS(on("color: canvas", "color"), "rgb(255, 255, 255)");
    CHECK_IS(on("color: canvas", "color", "", true), "rgb(18, 18, 18)");
    CHECK_IS(on("color: window", "color"), on("color: canvas", "color"));
    CHECK_IS(on("color: threedhighlight", "color"), on("color: buttonborder", "color"));
    CHECK_IS(on("color: buttonhighlight", "color"), on("color: buttonface", "color"));
    CHECK_IS(on("color: inactivecaptiontext", "color"), on("color: graytext", "color"));
    /* a keyword that is a system color's name, where no <color> is taken, stays */
    CHECK_IS(on("background-clip: text", "background-clip"), "text");
    /* fill and stroke take <paint>: their colors compute too */
    CHECK_IS(on("fill: red", "fill"), "rgb(255, 0, 0)");
    CHECK_IS(on("stroke: url(#a) blue", "stroke"), "url(\"#a\") rgb(0, 0, 255)");
    /* shadows and gradients compute their colors */
    CHECK_IS(on("box-shadow: 1px 1px teal", "box-shadow"), "rgb(0, 128, 128) 1px 1px");
    CHECK_IS(on("background-image: linear-gradient(red, lime)", "background-image"),
             "linear-gradient(rgb(255, 0, 0), rgb(0, 255, 0))");
}

/* #t as the third of four children */
std::string third(const char *decls, const char *property)
{
    std::string html = std::string("<!doctype html><body><p></p><p></p><div id=t style=\"") + decls +
                       "\"></div><p></p>";
    return resolved(html.c_str(), property);
}

void test_tree_counting()
{
    CHECK_IS(third("z-index: sibling-index()", "z-index"), "3");
    CHECK_IS(third("z-index: calc(2 * sibling-count())", "z-index"), "8");
    CHECK_IS(third("width: calc(10px * sibling-index())", "width"), "30px");
    CHECK_IS(third("opacity: calc(0.1 * sibling-index())", "opacity"), "0.3");
}

void test_easing()
{
    /* linear(): implicit inputs are filled in evenly, and never go back */
    CHECK_IS(on("transition-timing-function: linear(0, 0.25, 1)", "transition-timing-function"),
             "linear(0 0%, 0.25 50%, 1 100%)");
    CHECK_IS(on("transition-timing-function: linear(0, 0.5 20% 40%, 0.7, 0.8, 1 30%)", "transition-timing-function"),
             "linear(0 0%, 0.5 20%, 0.5 40%, 0.7 40%, 0.8 40%, 1 40%)");
    CHECK_IS(on("transition-timing-function: linear(0, 0.2, 0.4 60%, 1)", "transition-timing-function"),
             "linear(0 0%, 0.2 30%, 0.4 60%, 1 100%)");
    CHECK_IS(on("transition-timing-function: linear(0, 1 50% 20%)", "transition-timing-function"),
             "linear(0 0%, 1 50%, 1 50%)");
    CHECK_IS(on("transition-timing-function: linear(0, 0.5 150%, 1)", "transition-timing-function"),
             "linear(0 0%, 0.5 150%, 1 150%)");
    CHECK_IS(on("transition-timing-function: step-start, step-end", "transition-timing-function"),
             "steps(1, start), steps(1)");
}

void test_ranges()
{
    CHECK_IS(on("opacity: 3", "opacity"), "1");
    CHECK_IS(on("opacity: -50%", "opacity"), "0");
    CHECK_IS(on("opacity: calc(0.25 + 0.5)", "opacity"), "0.75");
    CHECK_IS(on("width: calc(10px - 1em)", "width"), "0px"); /* NonNegative: clamped */
    CHECK_IS(on("margin-left: calc(10px - 1em)", "margin-left"), "-6px");
    CHECK_IS(on("z-index: calc(1.5)", "z-index"), "2"); /* integers round half up */
    CHECK_IS(on("z-index: calc(-1.5)", "z-index"), "-1");
    CHECK_IS(on("column-count: calc(-3)", "column-count"), "1"); /* positive integer */
    CHECK_IS(on("left: calc(75% + 0px)", "left"), "75%");
    CHECK_IS(on("left: calc(0% + 10px)", "left"), "calc(0% + 10px)");
}

void test_positions()
{
    CHECK_IS(on("background-position: center", "background-position"), "50% 50%");
    CHECK_IS(on("background-position: right 10px bottom", "background-position"), "calc(100% - 10px) 100%");
    CHECK_IS(on("background-position: left 20% top 5px", "background-position"), "20% 5px");
    CHECK_IS(on("background-position: right 30% top", "background-position"), "70% 0%");
    CHECK_IS(on("object-position: right bottom", "object-position"), "100% 100%");
    CHECK_IS(on("offset-anchor: auto", "offset-anchor"), "auto");
    CHECK_IS(on("background-image: radial-gradient(at left top, red, blue)", "background-image"),
             "radial-gradient(at 0% 0%, rgb(255, 0, 0), rgb(0, 0, 255))");
    CHECK_IS(on("clip-path: circle(10px at right)", "clip-path"), "circle(10px at 100% 50%)");
    CHECK_IS(on("clip-path: ellipse(1px 2px at bottom)", "clip-path"), "ellipse(1px 2px at 50% 100%)");
    /* linear-gradient's direction keywords aren't positions */
    CHECK_IS(on("background-image: linear-gradient(to left, red, blue)", "background-image"),
             "linear-gradient(to left, rgb(255, 0, 0), rgb(0, 0, 255))");
}

void test_filters()
{
    CHECK_IS(on("filter: blur()", "filter"), "blur(0px)");
    CHECK_IS(on("filter: hue-rotate()", "filter"), "hue-rotate(0deg)");
    CHECK_IS(on("filter: brightness()", "filter"), "brightness(1)");
    CHECK_IS(on("filter: brightness(250%)", "filter"), "brightness(2.5)");
    CHECK_IS(on("filter: grayscale(calc(2))", "filter"), "grayscale(1)");
    CHECK_IS(on("filter: saturate(calc(3))", "filter"), "saturate(3)"); /* not one of the clamped four */
    CHECK_IS(on("color: lime; filter: drop-shadow(1px 2px)", "filter"), "drop-shadow(rgb(0, 255, 0) 1px 2px 0px)");
    CHECK_IS(on("backdrop-filter: opacity(50%) invert()", "backdrop-filter"), "opacity(0.5) invert(1)");
}

void test_properties()
{
    /* corner shapes: the superellipse() each keyword is */
    CHECK_IS(on("corner-top-left-shape: round", "corner-top-left-shape"), "superellipse(1)");
    CHECK_IS(on("corner-top-left-shape: scoop", "corner-top-left-shape"), "superellipse(-1)");
    CHECK_IS(on("corner-top-left-shape: bevel", "corner-top-left-shape"), "superellipse(0)");
    CHECK_IS(on("corner-top-left-shape: notch", "corner-top-left-shape"), "superellipse(-infinity)");
    CHECK_IS(on("corner-top-left-shape: squircle", "corner-top-left-shape"), "superellipse(2)");
    CHECK_IS(on("corner-top-left-shape: square", "corner-top-left-shape"), "superellipse(infinity)");
    /* logical longhands read the physical ones */
    CHECK_IS(on("corner-start-start-shape: scoop", "corner-start-start-shape"), "superellipse(-1)");
    CHECK_IS(on("direction: rtl; corner-start-start-shape: scoop", "corner-top-right-shape"), "superellipse(-1)");
    CHECK_IS(on("margin-inline-start: 7px", "margin-inline-start"), "7px");
    /* font-weight */
    CHECK_IS(on("font-weight: bold", "font-weight"), "700");
    CHECK_IS(on("font-weight: normal", "font-weight"), "400");
    CHECK_IS(on("font-weight: bolder", "font-weight", "font-weight: 300"), "400");
    CHECK_IS(on("font-weight: bolder", "font-weight", "font-weight: 400"), "700");
    CHECK_IS(on("font-weight: bolder", "font-weight", "font-weight: 600"), "900");
    CHECK_IS(on("font-weight: lighter", "font-weight", "font-weight: 600"), "400");
    CHECK_IS(on("font-weight: lighter", "font-weight", "font-weight: 500"), "100");
    CHECK_IS(on("font-weight: lighter", "font-weight", "font-weight: 800"), "700");
    CHECK_IS(on("font-weight: calc(5000)", "font-weight"), "1000");
    /* scale */
    CHECK_IS(on("scale: 50% 200%", "scale"), "0.5 2");
    /* overflow: visible beside a scroller is auto; clip stays */
    CHECK_IS(on("overflow: hidden visible", "overflow"), "hidden auto");
    CHECK_IS(on("overflow: visible clip", "overflow"), "visible clip");
    CHECK_IS(on("overflow: clip auto", "overflow"), "clip auto");
    /* line-height: numbers resolve to px against the font, percentages compute */
    /* font-size: keywords and percentages of the parent's */
    CHECK_IS(on("font-size: medium", "font-size"), "16px");
    CHECK_IS(on("font-size: small", "font-size"), "13px");
    CHECK_IS(on("font-size: xxx-large", "font-size"), "48px");
    CHECK_IS(on("font-size: larger", "font-size", "font-size: 10px"), "12px");
    CHECK_IS(on("font-size: smaller", "font-size", "font-size: 12px"), "10px");
    CHECK_IS(on("font-size: 50%", "font-size", "font-size: 30px"), "15px");
    CHECK_IS(on("font-size: calc(50% + 2px)", "font-size", "font-size: 30px"), "17px");
    CHECK_IS(on("font-size: 2em", "font-size", "font-size: 30px"), "60px");
    CHECK_IS(on("font-size: 20px; line-height: calc(200% + 10px)", "line-height"), "50px");
    CHECK_IS(on("font-size: 20px; line-height: 2", "line-height"), "40px");
    CHECK_IS(on("font-size: 20px; line-height: 150%", "line-height"), "30px");
    CHECK_IS(on("font-size: 20px; line-height: normal", "line-height"), "normal");
    CHECK_IS(on("font-size: 20px; line-height: 2; width: 1lh", "width"), "40px");
    /* initial values come from the spec's (color's canvastext) */
    CHECK_IS(on("", "color"), "rgb(0, 0, 0)");
    CHECK_IS(on("", "container-type"), "normal");
    CHECK_IS(on("", "paint-order"), "normal");
}

void test_container_units()
{
    /* the nearest query container's size, else the small viewport's (800x600) */
    const char *html = "<!doctype html><div style=\"container-type: inline-size; width: 100px\">"
                       "<div id=t style=\"width: 50cqw; height: 10cqh\"></div></div>";
    CHECK_IS(resolved(html, "width"), "50px");
    CHECK_IS(resolved(html, "height"), "60px"); /* an inline-size container doesn't answer for height */
    const char *size = "<!doctype html><div style=\"container-type: size; width: 100px; height: 200px\">"
                       "<div style=\"container-type: inline-size; width: 40px\">"
                       "<div id=t style=\"width: 50cqw; height: 10cqh\"></div></div></div>";
    CHECK_IS(resolved(size, "width"), "20px");
    CHECK_IS(resolved(size, "height"), "20px");
    CHECK_IS(on("width: 10cqw", "width"), "80px");
}

} // namespace

/* #t's property, in <style id=sheet>css</style> and this body */
std::string styled(const char *css, const char *body, const char *property)
{
    std::string html = std::string("<!doctype html><style id=sheet>") + css + "</style><body>" + body;
    return resolved(html.c_str(), property);
}

void test_container_queries()
{
    const char *body = "<div id=c style=\"container-type: inline-size; width: 400px\"><div id=t></div></div>";
    CHECK_IS(styled("@container (width > 300px) { #t { z-index: 1 } }", body, "z-index"), "1");
    CHECK_IS(styled("@container (width > 500px) { #t { z-index: 1 } }", body, "z-index"), "auto");
    CHECK_IS(styled("@container (min-inline-size: 400px) { #t { z-index: 2 } }", body, "z-index"), "2");
    CHECK_IS(styled("@container (24em < width < 30em) { #t { z-index: 3 } }", body, "z-index"), "3");
    /* inline-size containers don't answer for the block axis */
    CHECK_IS(styled("@container (height >= 0px) { #t { z-index: 1 } }", body, "z-index"), "auto");
    CHECK_IS(styled("@container (orientation: landscape) { #t { z-index: 1 } }", body, "z-index"), "auto");
    /* names, and the nearest container that fits */
    const char *named = "<div style=\"container: outer / size; width: 600px; height: 100px\">"
                        "<div style=\"container: inner / inline-size; width: 200px\"><div id=t></div></div></div>";
    CHECK_IS(styled("@container outer (width > 500px) { #t { z-index: 1 } }", named, "z-index"), "1");
    CHECK_IS(styled("@container inner (width > 500px) { #t { z-index: 1 } }", named, "z-index"), "auto");
    CHECK_IS(styled("@container (width > 500px) { #t { z-index: 1 } }", named, "z-index"), "auto");
    CHECK_IS(styled("@container (height = 100px) { #t { z-index: 4 } }", named, "z-index"), "4");
    CHECK_IS(styled("@container nope (width > 0px) { #t { z-index: 1 } }", named, "z-index"), "auto");
    CHECK_IS(styled("@container nope (width > 0px), inner (width < 300px) { #t { z-index: 5 } }", named, "z-index"),
             "5");
    CHECK_IS(styled("@container outer { #t { z-index: 6 } }", named, "z-index"), "6");
    /* nested @container: both must hold; and, or, not */
    CHECK_IS(styled("@container outer (width > 500px) { @container inner (width < 300px) { #t { z-index: 7 } } }",
                    named, "z-index"),
             "7");
    CHECK_IS(styled("@container not (width > 500px) { #t { z-index: 8 } }", body, "z-index"), "8");
    CHECK_IS(styled("@container (width > 500px) or (width < 450px) { #t { z-index: 9 } }", body, "z-index"), "9");
    /* box-sizing: the content box */
    CHECK_IS(styled("@container (width = 380px) { #t { z-index: 1 } }",
                    "<div style=\"container-type: inline-size; width: 400px; box-sizing: border-box; padding: 0 10px\">"
                    "<div id=t></div></div>",
                    "z-index"),
             "1");
    /* a size not known without layout: false */
    CHECK_IS(styled("@container (width >= 0px) { #t { z-index: 1 } }",
                    "<div style=\"container-type: inline-size\"><div id=t></div></div>", "z-index"),
             "auto");
    /* style(): every element is a style container */
    const char *styled_body = "<div style=\"--theme: dark\"><div id=t></div></div>";
    CHECK_IS(styled("@container style(--theme: dark) { #t { z-index: 1 } }", styled_body, "z-index"), "1");
    CHECK_IS(styled("@container style(--theme: light) { #t { z-index: 1 } }", styled_body, "z-index"), "auto");
    CHECK_IS(styled("@container style(--theme) { #t { z-index: 2 } }", styled_body, "z-index"), "2");
    CHECK_IS(styled("@container style(--other) { #t { z-index: 2 } }", styled_body, "z-index"), "auto");
    CHECK_IS(styled("@container style((--theme: dark) and (--x)) { #t { z-index: 2 } }", styled_body, "z-index"),
             "auto");
    CHECK_IS(styled("@container style(--theme: dark) and (width > 300px) { #t { z-index: 3 } }",
                    "<div style=\"--theme: dark; container-type: inline-size; width: 400px\"><div id=t></div></div>",
                    "z-index"),
             "3");
    /* scroll-state(): nothing scrolls yet */
    const char *scroller = "<div style=\"container-type: scroll-state\"><div id=t></div></div>";
    CHECK_IS(styled("@container scroll-state(stuck: none) { #t { z-index: 1 } }", scroller, "z-index"), "1");
    CHECK_IS(styled("@container scroll-state(stuck: top) { #t { z-index: 1 } }", scroller, "z-index"), "auto");
    /* the element itself isn't its own container */
    CHECK_IS(styled("@container (width > 0px) { #t { z-index: 1 } }",
                    "<div id=t style=\"container-type: inline-size; width: 400px\"></div>", "z-index"),
             "auto");
    /* an invalid prelude drops the rule */
    CHECK_IS(styled("@container (width > 300px) foo { #t { z-index: 1 } }", body, "z-index"), "auto");
    /* @starting-style's rules aren't the element's style */
    CHECK_IS(styled("@starting-style { #t { z-index: 1 } }", body, "z-index"), "auto");
}

int main()
{
    test_colors();
    test_easing();
    test_tree_counting();
    test_ranges();
    test_positions();
    test_filters();
    test_properties();
    test_container_units();
    test_container_queries();
    return TEST_RESULT();
}
