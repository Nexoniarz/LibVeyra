/* The document's style pass (style/style_engine.cc): presentational hints,
 * blockification, pseudo-elements, @container and tree counting through a
 * whole-document update.
 *
 * VORTEX_STYLE_ALL=1 also styles every WPT page under third_party/wpt/css
 * (with their <style> sheets), to check nothing crashes or leaks (run it
 * in the sanitizer build). */
#include "parser/rule.h"
#include "style/hints.h"
#include "style/style_engine.h"

extern "C" {
#include <aperture/doc/doc.h>
}

#include <ap_test.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using namespace aperture::css;

namespace {

/* the document's <style> sheets, parsed */
struct Page {
    ap_doc *doc = nullptr;
    std::vector<std::unique_ptr<StyleSheet>> sheets;
    StyleEngine engine;

    explicit Page(const std::string &html)
    {
        doc = ap_doc_parse_basic(html.data(), html.size());
        collect(doc->root);
        std::vector<SheetInput> inputs;
        for (const auto &s : sheets)
            inputs.push_back(SheetInput { s.get(), CascadeOrigin::Author });
        engine.set_sheets(std::move(inputs));
        engine.update(doc);
    }
    ~Page() { ap_doc_free(doc); }

    void collect(const ap_node *n)
    {
        for (const ap_node *k = n->first; k; k = k->next) {
            if (k->type == AP_NODE_ELEMENT && k->name && std::strcmp(k->name, "style") == 0) {
                std::string text;
                for (const ap_node *t = k->first; t; t = t->next)
                    if (t->text)
                        text += t->text;
                ParseOptions options;
                options.mode = doc->quirks ? ParserMode::Quirks : ParserMode::Standard;
                sheets.push_back(parse_stylesheet(text, options));
            }
            collect(k);
        }
    }

    std::string get(const char *id, const char *property, std::optional<StyledPseudo> pseudo = std::nullopt)
    {
        const ap_node *el = ap_doc_find_id(doc, id);
        const ElementStyle *s = el ? engine.get(el) : nullptr;
        if (!s)
            return "(no style)";
        const ComputedStyle *cs = pseudo ? s->pseudo_style(*pseudo) : s->style.get();
        if (!cs)
            return "(no pseudo)";
        return resolved_value(*cs, property_by_name(property));
    }
};

#define CHECK_IS(got, want)                                                                                          \
    do {                                                                                                             \
        std::string got_ = (got), want_ = (want);                                                                    \
        if (got_ != want_)                                                                                           \
            std::printf("  %s:%d got \"%s\", want \"%s\"\n", __FILE__, __LINE__, got_.c_str(), want_.c_str());       \
        CHECK(got_ == want_);                                                                                        \
    } while (0)

void test_legacy_parsing()
{
    CHECK_IS(legacy_color("red").value_or("-"), "red");
    CHECK_IS(legacy_color("#f00").value_or("-"), "#ff0000");
    CHECK_IS(legacy_color("ff0000").value_or("-"), "#ff0000");
    CHECK_IS(legacy_color("chucknorris").value_or("-"), "#c00000"); /* the HTML spec's famous one */
    CHECK_IS(legacy_color("transparent").value_or("-"), "-");
    CHECK_IS(legacy_color("").value_or("-"), "-");
    CHECK_IS(legacy_dimension("50%").value_or("-"), "50%");
    CHECK_IS(legacy_dimension(" 120px").value_or("-"), "120px");
    CHECK_IS(legacy_dimension("12.5").value_or("-"), "12.5px");
    CHECK_IS(legacy_dimension("abc").value_or("-"), "-");
    CHECK_IS(legacy_dimension("0", true).value_or("-"), "-");
}

void test_hints()
{
    Page p("<!doctype html><body bgcolor=yellow text=#00f>"
           "<table id=t border=2 cellpadding=5 width=300><tr><td id=c width=50% bgcolor=ff0000>x</td></tr></table>"
           "<font id=f color=green size=+2 face='Arial'>f</font>"
           "<div id=d align=center>d</div><img id=i width=40 height=30 hspace=4 align=left>"
           "<ol id=o type=I><li id=l>a</ol>");
    CHECK_IS(p.get("t", "width"), "300px");
    CHECK_IS(p.get("t", "border-top-width"), "2px");
    CHECK_IS(p.get("t", "border-top-style"), "outset");
    CHECK_IS(p.get("c", "width"), "50%");
    CHECK_IS(p.get("c", "padding-left"), "5px");
    CHECK_IS(p.get("c", "border-left-style"), "inset");
    CHECK_IS(p.get("c", "background-color"), "rgb(255, 0, 0)");
    CHECK_IS(p.get("f", "color"), "rgb(0, 128, 0)");
    CHECK_IS(p.get("f", "font-size"), "24px"); /* 3 + 2 = x-large */
    CHECK_IS(p.get("f", "font-family"), "Arial");
    CHECK_IS(p.get("d", "text-align"), "-webkit-center");
    CHECK_IS(p.get("i", "width"), "40px");
    CHECK_IS(p.get("i", "margin-left"), "4px");
    CHECK_IS(p.get("i", "float"), "left");
    CHECK_IS(p.get("o", "list-style-type"), "upper-roman");
    /* every author rule beats a hint, even a less specific one */
    Page q("<!doctype html><style>* { width: 10px } td { background-color: blue }</style>"
           "<table><tr><td id=c width=50 bgcolor=red>x</td></tr></table>");
    CHECK_IS(q.get("c", "width"), "10px");
    CHECK_IS(q.get("c", "background-color"), "rgb(0, 0, 255)");
}

void test_blockify()
{
    Page p("<!doctype html><style>#fl { float: left } #ab { position: absolute; float: right }"
           "#flex { display: flex } #grid { display: inline-grid }</style>"
           "<span id=fl>a</span><span id=ab>b</span>"
           "<div id=flex><span id=item>c</span><span id=item2 style='display: inline-table'>d</span></div>"
           "<div id=grid><b id=gitem>e</b></div><div><span id=plain>f</span></div>");
    CHECK_IS(p.get("fl", "display"), "block");
    CHECK_IS(p.get("ab", "display"), "block");
    CHECK_IS(p.get("ab", "float"), "none");
    CHECK_IS(p.get("item", "display"), "block");
    CHECK_IS(p.get("item2", "display"), "table");
    CHECK_IS(p.get("gitem", "display"), "block");
    CHECK_IS(p.get("grid", "display"), "inline-grid"); /* the container itself isn't changed */
    CHECK_IS(p.get("plain", "display"), "inline");
    Page root("<!doctype html><style>html { display: inline }</style><body id=b>");
    const ComputedStyle *r = root.engine.root_style();
    CHECK(r && resolved_value(*r, PropertyId::Display) == "block");
}

void test_pseudo_elements()
{
    Page p("<!doctype html><style>#a::before { content: 'x'; color: red } #a::after { content: none }"
           "li::marker { color: blue } input::placeholder { color: gray }</style>"
           "<div id=a style='color: green'>a</div><ul><li id=l>i</li></ul><div id=n>n</div>"
           "<input id=in placeholder=p><p id=p>p</p>");
    CHECK_IS(p.get("a", "color", StyledPseudo::Before), "rgb(255, 0, 0)");
    CHECK_IS(p.get("a", "content", StyledPseudo::Before), "\"x\"");
    CHECK_IS(p.get("a", "content", StyledPseudo::After), "none");
    CHECK_IS(p.get("l", "color", StyledPseudo::Marker), "rgb(0, 0, 255)");
    CHECK_IS(p.get("in", "color", StyledPseudo::Placeholder), "rgb(128, 128, 128)");
    CHECK_IS(p.get("n", "color", StyledPseudo::Marker), "(no pseudo)"); /* not a list item */
    CHECK_IS(p.get("p", "color", StyledPseudo::Placeholder), "(no pseudo)");
    /* a pseudo-element inherits from its element */
    Page q("<!doctype html><style>#a::before { content: 'x' }</style><div id=a style='color: green'>a</div>");
    CHECK_IS(q.get("a", "color", StyledPseudo::Before), "rgb(0, 128, 0)");
}

void test_containers_and_counting()
{
    Page p("<!doctype html><style>@container (width > 300px) { #t { z-index: 1 } }"
           "#t { width: calc(10px * sibling-index()) }</style>"
           "<div style='container-type: inline-size; width: 400px'><p></p><p id=t></p></div>");
    CHECK_IS(p.get("t", "z-index"), "1");
    CHECK_IS(p.get("t", "width"), "20px");
}

/* every WPT css page (its markup and <style> sheets) styled once */
void style_all_wpt()
{
    namespace fs = std::filesystem;
    fs::path root = fs::path(VORTEX_SOURCE_DIR) / "third_party/wpt/css";
    if (!fs::exists(root)) {
        std::printf("  no WPT checkout\n");
        return;
    }
    size_t pages = 0, elements = 0;
    for (const fs::directory_entry &e : fs::recursive_directory_iterator(root)) {
        if (!e.is_regular_file())
            continue;
        std::string ext = e.path().extension().string();
        if (ext != ".html" && ext != ".htm" && ext != ".xht")
            continue;
        std::ifstream in(e.path(), std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        Page page(ss.str());
        pages++;
        std::vector<const ap_node *> stack { page.doc->root };
        while (!stack.empty()) {
            const ap_node *n = stack.back();
            stack.pop_back();
            if (n->type == AP_NODE_ELEMENT && page.engine.get(n))
                elements++;
            for (const ap_node *k = n->first; k; k = k->next)
                stack.push_back(k);
        }
    }
    std::printf("  styled %zu WPT pages, %zu elements\n", pages, elements);
    CHECK(pages > 0);
}

} // namespace

int main()
{
    test_legacy_parsing();
    test_hints();
    test_blockify();
    test_pseudo_elements();
    test_containers_and_counting();
    if (std::getenv("VORTEX_STYLE_ALL"))
        style_all_wpt();
    return TEST_RESULT();
}
