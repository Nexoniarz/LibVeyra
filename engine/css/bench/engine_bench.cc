/* A full style pass and a layout over a generated document: about 20,000 elements under 800 rules
   (ids, classes, tags, descendant and child combinators, attributes, :nth-child, :hover, :not, :is),
   then layout and the display list. Prints the median of several runs. */
#include "../tests/test_support.h"
#include "../src/paint/display_list.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

using namespace veyra::css;
using namespace veyra::css::test;

namespace {

std::string make_css(int rules)
{
    std::string css;
    const char *props[] = { "color: #123456", "margin: 2px 4px", "padding: 1px", "font-weight: bold", "border: 1px solid red",
                            "background: #eee", "line-height: 1.4", "width: 50%", "display: block", "text-align: center" };
    for (int i = 0; i < rules; i++) {
        std::string sel;
        switch (i % 10) {
        case 0: sel = ".c" + std::to_string(i % 97); break;
        case 1: sel = "div .c" + std::to_string(i % 89) + " span"; break;
        case 2: sel = "#id" + std::to_string(i); break;
        case 3: sel = "section > div.c" + std::to_string(i % 83); break;
        case 4: sel = "ul li:nth-child(" + std::to_string(i % 7 + 1) + ")"; break;
        case 5: sel = "a[href^=\"/x" + std::to_string(i % 13) + "\"]"; break;
        case 6: sel = ".c" + std::to_string(i % 71) + ":hover"; break;
        case 7: sel = "article p:not(.c" + std::to_string(i % 61) + ")"; break;
        case 8: sel = ":is(h1, h2, h3).c" + std::to_string(i % 53); break;
        default: sel = "body main section div p span.c" + std::to_string(i % 41); break;
        }
        css += sel + " { " + props[i % 10] + "; " + props[(i * 7) % 10] + " }\n";
    }
    return css;
}

std::string make_html(int sections)
{
    std::string h = "<body><main>";
    for (int s = 0; s < sections; s++) {
        h += "<section class=c" + std::to_string(s % 97) + "><article><h2 class=c" + std::to_string(s % 53) + ">Title " + std::to_string(s) + "</h2>";
        for (int p = 0; p < 4; p++)
            h += "<div class=c" + std::to_string((s + p) % 83) + "><p class=c" + std::to_string(p) + ">Some text <span class=c" +
                 std::to_string((s * p) % 41) + ">with a span</span> and <a href=/x" + std::to_string(p) + ">a link</a> here.</p></div>";
        h += "<ul>";
        for (int l = 0; l < 6; l++) h += "<li>item " + std::to_string(l) + "</li>";
        h += "</ul></article></section>";
    }
    return h + "</main></body>";
}

size_t count(const Node &n)
{
    size_t c = n.is_text ? 0 : 1;
    for (auto &k : n.kids) c += count(*k);
    return c;
}

double ms_since(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

} // namespace

int main(int argc, char **argv)
{
    int sections = argc > 1 ? std::atoi(argv[1]) : 600;
    int runs = argc > 2 ? std::atoi(argv[2]) : 5;
    Node root;
    root.tag = "html";
    size_t i = 0;
    parse_html(root, make_html(sections), i);
    Dom dom;
    int nrules = argc > 3 ? std::atoi(argv[3]) : 800;
    std::string css = make_css(nrules);
    ParseOptions o;
    o.check = check_declaration;
    auto t0 = std::chrono::steady_clock::now();
    auto sheet = parse_stylesheet(css, o);
    double parse_ms = ms_since(t0);
    StyleEngine styles(dom);
    styles.set_sheets({ { sheet.get(), CascadeOrigin::Author } });
    size_t n = count(root);
    std::vector<double> style_t, layout_t, paint_t;
    for (int r = 0; r < runs; r++) {
        t0 = std::chrono::steady_clock::now();
        styles.update(&root);
        style_t.push_back(ms_since(t0));
        t0 = std::chrono::steady_clock::now();
        auto box = layout_document(dom, styles, &root, 1200, 800);
        layout_t.push_back(ms_since(t0));
        t0 = std::chrono::steady_clock::now();
        DisplayList dl = build_display_list(*box);
        paint_t.push_back(ms_since(t0));
    }
    auto med = [](std::vector<double> v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; };
    std::printf("%zu elements, %d rules (sheet parse %.2f ms)\n", n, nrules, parse_ms);
    std::printf("style  %8.2f ms  (%.2f us/element, %zu shared)\n", med(style_t), med(style_t) * 1000 / double(n), styles.shared_count());
    std::printf("layout %8.2f ms\n", med(layout_t));
    std::printf("paint  %8.2f ms\n", med(paint_t));
    return 0;
}
