/* @container's prelude: WPT's css-conditional/container-queries/
 * at-container-parsing.html, copied by hand (its helpers build rules from
 * strings, which gen_wpt_values.py doesn't read). A condition is "known"
 * when (C) or (not (C)) holds against a 100x100 size container named
 * name, as the WPT helper checks with a custom property. */
#include "doc_dom.h"
#include "media/container_query.h"

extern "C" {
#include <aperture/doc/doc.h>
}

#include <ap_test.h>

#include <cstdio>
#include <cstring>
#include <string>

using namespace aperture::css;

namespace {

ap_doc *g_doc;
DocDom *g_dom;
const ap_node *g_container, *g_main;

ContainerLookup g_lookup = [](ElementHandle e, ContainerInfo &out) {
    if (DocDom::node(e) != g_container)
        return false;
    out.size = true;
    out.names = { "name" };
    out.width = 100;
    out.height = 100;
    return true;
};

bool valid(const std::string &prelude) { return parse_container_query_set(prelude).has_value(); }

bool holds(const std::string &prelude)
{
    std::optional<ContainerQuerySet> set = parse_container_query_set(prelude);
    return set && container_query_set_matches(*set, DocDom::handle(g_container), *g_dom, g_lookup);
}

void known(const char *c, bool want_known = true)
{
    bool ok = valid(std::string("name ") + c) && holds(std::string("name (") + c + ") or (not (" + c + "))") == want_known;
    if (!ok)
        std::printf("  condition %s: %s\n", want_known ? "known" : "unknown", c);
    CHECK(ok);
}
void unknown(const char *c) { known(c, false); }

void invalid(const char *c)
{
    bool ok = !valid(std::string("name ") + c);
    if (!ok)
        std::printf("  condition should be invalid: %s\n", c);
    CHECK(ok);
}

void rule(const char *prelude, bool want)
{
    if (valid(prelude) != want)
        std::printf("  rule should be %s: @container %s\n", want ? "valid" : "invalid", prelude);
    CHECK(valid(prelude) == want);
}

void name(const char *n, bool want) { rule((std::string(n) + " not (width)").c_str(), want); }

} // namespace

int main()
{
    const char *html = "<!doctype html><div id=c><main id=m></main></div>";
    g_doc = ap_doc_parse_basic(html, std::strlen(html));
    DocDom dom(g_doc);
    g_dom = &dom;
    g_container = ap_doc_find_id(g_doc, "c");
    g_main = ap_doc_find_id(g_doc, "m");

    for (const char *c : { "(width)", "(min-width: 0px)", "(max-width: 0px)", "(height)", "(min-height: 0px)",
                           "(max-height: 0px)", "(aspect-ratio)", "(min-aspect-ratio: 1/2)", "(max-aspect-ratio: 1/2)",
                           "(orientation: portrait)", "(inline-size)", "(min-inline-size: 0px)",
                           "(max-inline-size: 0px)", "(block-size)", "(min-block-size: 0px)", "(max-block-size: 0px)",
                           "(width: 100px)", "((width: 100px))", "(not (width: 100px))",
                           "((width: 100px) and (height: 100px))",
                           "(((width: 40px) or (width: 50px)) and (height: 100px))",
                           "((width: 100px) and ((height: 40px) or (height: 50px)))",
                           "(((width: 40px) and (height: 50px)) or (height: 100px))",
                           "((width: 50px) or ((width: 40px) and (height: 50px)))",
                           "((width: 100px) and (not (height: 100px)))", "(width < 100px)", "(width <= 100px)",
                           "(width = 100px)", "(width > 100px)", "(width >= 100px)", "(100px < width)",
                           "(100px <= width)", "(100px = width)", "(100px > width)", "(100px >= width)",
                           "(100px < width < 200px)", "(100px < width <= 200px)", "(100px <= width < 200px)",
                           "(100px > width > 200px)", "(100px > width >= 200px)", "(100px >= width > 200px)",
                           "(width: calc(10px))", "(width: calc(10em))", "(width: calc(10px + 10em))",
                           "(width < calc(10px + 10em))", "(width < max(10px, 10em))", "(calc(10px + 10em) < width)",
                           "(calc(10px + 10em) < width < max(30px, 30em))", "(width: 100px) and (height: 100px)",
                           "(width: 100px) or (height: 100px)", "not (width: 100px)" })
        known(c);
    for (const char *c : { "foo(width)", "size(width)", "(asdf)", "(resolution > 100dpi)", "(resolution: 150dpi)",
                           "(resolution: calc(2x))", "(color)", "(min-color: 1)", "(color-index >= 1)", "size(grid)",
                           "(grid)", "(width == 100px)", "(100px == width)", "(100px = width = 200px)",
                           "(100px < width > 200px)", "(100px <= width >= 200px)", "(100px <= width > 200px)",
                           "(100px < width >= 200px)", "(100px : width : 200px)" })
        unknown(c);
    for (const char *c : { "screen", "print", "not print", "only print", "screen and (width: 100px)",
                           "screen or (width: 100px)", "not screen and (width: 100px)", "not screen or (width: 100px)",
                           "foo (width: 100px)" })
        invalid(c);
    for (const char *r : { "name not (width <= 500px)", "not (width <= 500px)", "(width: 100px), (height: 100px)",
                           "(width),(height)  , (inline-size > 20px)", "(width), name (height)", "--foo", "container",
                           "container, container2" })
        rule(r, true);
    for (const char *r : { "", "(width),", ",(width)", "(width),,(height)" })
        rule(r, false);
    for (const char *n : { "foo", " foo", " foo ", "normal", "Normal", "auto", "Auto" })
        name(n, true);
    for (const char *n : { "foo foo", "1px", "50gil", "name(foo)", "type(inline-size)", "\"foo\"", "\"inherit\"",
                           "inherit", "INITIAL", "Unset", "deFAULT", "none", "None", "and", "or", "not", "And", "oR",
                           "nOt" })
        name(n, false);

    /* serialization (conditionText) */
    CHECK(parse_container_query_set("name   (width:100px)")->serialize() == "name (width: 100px)");
    CHECK(parse_container_query_set("(width)  ,  foo")->serialize() == "(width), foo");

    ap_doc_free(g_doc);
    return ap_test_done();
}
