/* The box tree (box/): golden dumps of <body>'s boxes for the CSS 2 9.2
 * and css-display-3 cases, with the tree's invariants checked each time.
 *
 * VORTEX_BOXES_ALL=1 also builds the box tree of every WPT page and checks
 * its invariants (run it in the sanitizer build). */
#include "box/box_tree.h"
#include "parser/rule.h"

extern "C" {
#include <aperture/doc/doc.h>
}

#include <ap_test.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace aperture::css;

namespace {

struct Built {
    ap_doc *doc = nullptr;
    std::vector<std::unique_ptr<StyleSheet>> sheets;
    StyleEngine engine;
    BoxTree tree;

    explicit Built(const std::string &html)
    {
        doc = ap_doc_parse_basic(html.data(), html.size());
        collect(doc->root);
        std::vector<SheetInput> inputs;
        for (const auto &s : sheets)
            inputs.push_back(SheetInput { s.get(), CascadeOrigin::Author });
        engine.set_sheets(std::move(inputs));
        engine.update(doc);
        tree.build(doc, engine);
    }
    ~Built() { ap_doc_free(doc); }
    void collect(const ap_node *n)
    {
        for (const ap_node *k = n->first; k; k = k->next) {
            if (k->type == AP_NODE_ELEMENT && k->name && std::strcmp(k->name, "style") == 0) {
                std::string text;
                for (const ap_node *t = k->first; t; t = t->next)
                    if (t->text)
                        text += t->text;
                sheets.push_back(parse_stylesheet(text, ParseOptions {}));
            }
            collect(k);
        }
    }
    const ap_node *find(const ap_node *n, const char *tag)
    {
        for (const ap_node *k = n->first; k; k = k->next) {
            if (k->type == AP_NODE_ELEMENT && k->name && std::strcmp(k->name, tag) == 0)
                return k;
            if (const ap_node *f = find(k, tag))
                return f;
        }
        return nullptr;
    }
};

/* <body>'s boxes for html (a document body), and the invariants */
void expect(const char *body, const char *want, const char *css = "")
{
    std::string html = std::string("<!doctype html><style>body { margin: 0 } ") + css + "</style><body>" + body;
    Built b(html);
    for (const std::string &p : b.tree.check())
        std::printf("  invariant: %s (in %s)\n", p.c_str(), body);
    CHECK(b.tree.check().empty());
    const Box *box = b.tree.box_of(b.find(b.doc->root, "body"));
    std::string got = box ? b.tree.dump(box) : "(no body box)\n";
    if (got != want)
        std::printf("  for %s\n--- got\n%s--- want\n%s", body, got.c_str(), want);
    CHECK(got == want);
}

void test_anonymous_blocks()
{
    /* CSS 2 9.2.1.1: inline content beside a block gets an anonymous block */
    expect("<div>Some text<p>More text</p></div>",
           "BlockFlow <body>\n"
           "  BlockFlow <div>\n"
           "    BlockFlow (anonymous) [children-inline]\n"
           "      Text \"Some text\"\n"
           "    BlockFlow <p> [children-inline]\n"
           "      Text \"More text\"\n");
    /* ...on either side, and white space between blocks renders nothing */
    expect("<div>\n  <p>a</p>\n  b\n  <p>c</p>\n</div>",
           "BlockFlow <body>\n"
           "  BlockFlow <div>\n"
           "    BlockFlow <p> [children-inline]\n"
           "      Text \"a\"\n"
           "    BlockFlow (anonymous) [children-inline]\n"
           "      Text \"\\n  b\\n  \"\n"
           "    BlockFlow <p> [children-inline]\n"
           "      Text \"c\"\n");
    /* a block in an inline: kept there, in a block-in-inline wrapper (LayoutNG) */
    expect("<p>x<span>y<b>z</b><div>block</div>w</span></p>",
           "BlockFlow <body>\n"
           "  BlockFlow <p> [children-inline]\n"
           "    Text \"x\"\n"
           "    Inline <span> [inline]\n"
           "      Text \"y\"\n"
           "      Inline <b> [inline]\n"
           "        Text \"z\"\n"
           "      BlockFlow (anonymous) [block-in-inline]\n"
           "        BlockFlow <div> [children-inline]\n"
           "          Text \"block\"\n"
           "      Text \"w\"\n");
}

void test_display()
{
    expect("<div>a<span style='display: none'>gone</span><span style='display: contents'>b<i>c</i></span></div>",
           "BlockFlow <body>\n"
           "  BlockFlow <div> [children-inline]\n"
           "    Text \"a\"\n"
           "    Text \"b\"\n"
           "    Inline <i> [inline]\n"
           "      Text \"c\"\n");
    /* display: contents on a replaced element is none (css-display-3 appendix B) */
    expect("<p><img style='display: contents'>x</p>",
           "BlockFlow <body>\n"
           "  BlockFlow <p> [children-inline]\n"
           "    Text \"x\"\n");
    expect("<p>a<span style='display: inline-block'>b</span><img><br>c</p><ul><li>i</li></ul>",
           "BlockFlow <body>\n"
           "  BlockFlow <p> [children-inline]\n"
           "    Text \"a\"\n"
           "    BlockFlow <span> [inline atomic children-inline]\n"
           "      Text \"b\"\n"
           "    Replaced <img> [inline atomic]\n"
           "    LineBreak <br>\n"
           "    Text \"c\"\n"
           "  BlockFlow <ul>\n"
           "    BlockFlow <li> [children-inline list-item]\n"
           "      Text \"i\"\n");
}

void test_floats_and_positioned()
{
    /* floats and positioned boxes stay among inline content */
    expect("<p>a<span style='float: left'>f</span>b<em style='position: absolute'>p</em></p>",
           "BlockFlow <body>\n"
           "  BlockFlow <p> [children-inline]\n"
           "    Text \"a\"\n"
           "    BlockFlow <span> [children-inline float]\n"
           "      Text \"f\"\n"
           "    Text \"b\"\n"
           "    BlockFlow <em> [children-inline out-of-flow]\n"
           "      Text \"p\"\n");
    /* ...and don't make inline siblings need a wrapper */
    expect("<div><p>a</p><span style='float: right'>f</span></div>",
           "BlockFlow <body>\n"
           "  BlockFlow <div>\n"
           "    BlockFlow <p> [children-inline]\n"
           "      Text \"a\"\n"
           "    BlockFlow <span> [children-inline float]\n"
           "      Text \"f\"\n");
}

void test_flex_and_grid()
{
    /* each in-flow child is an item (blockified); text runs get an anonymous
       block; white space between items goes */
    expect("<div style='display: flex'> text <span>a</span> <p>b</p> </div>",
           "BlockFlow <body>\n"
           "  FlexibleBox <div>\n"
           "    BlockFlow (anonymous) [children-inline]\n"
           "      Text \" text \"\n"
           "    BlockFlow <span> [children-inline]\n"
           "      Text \"a\"\n"
           "    BlockFlow <p> [children-inline]\n"
           "      Text \"b\"\n");
    expect("<span style='display: inline-grid'><b>x</b></span>",
           "BlockFlow <body> [children-inline]\n"
           "  Grid <span> [inline atomic]\n"
           "    BlockFlow <b> [children-inline]\n"
           "      Text \"x\"\n");
}

void test_generated()
{
    expect("<div id=x>mid</div>",
           "BlockFlow <body>\n"
           "  BlockFlow <div> [children-inline]\n"
           "    Inline ::before [inline]\n"
           "      Text \"B\"\n"
           "    Text \"mid\"\n"
           "    BlockFlow ::after [children-inline]\n"
           "      Text \"A\"\n",
           "#x::before { content: 'B' } #x::after { content: 'A'; display: block }");
}

/* every WPT page: built, and its invariants hold */
void build_all_wpt()
{
    namespace fs = std::filesystem;
    fs::path root = fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path() / "third_party/wpt/css";
    size_t pages = 0, boxes = 0, bad = 0;
    for (const fs::directory_entry &e : fs::recursive_directory_iterator(root)) {
        std::string ext = e.path().extension().string();
        if (!e.is_regular_file() || (ext != ".html" && ext != ".htm" && ext != ".xht"))
            continue;
        std::ifstream in(e.path(), std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        Built b(ss.str());
        pages++;
        boxes += b.tree.size();
        std::vector<std::string> problems = b.tree.check();
        if (!problems.empty()) {
            if (bad++ < 20)
                std::printf("  %s: %s\n", e.path().c_str(), problems[0].c_str());
        }
    }
    std::printf("  built %zu WPT pages, %zu boxes, %zu with broken invariants\n", pages, boxes, bad);
    CHECK(bad == 0);
}

} // namespace

int main()
{
    test_anonymous_blocks();
    test_display();
    test_floats_and_positioned();
    test_flex_and_grid();
    test_generated();
    if (std::getenv("VORTEX_BOXES_ALL"))
        build_all_wpt();
    return TEST_RESULT();
}
