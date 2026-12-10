/* Paged media: @page selectors, size, margins, margin boxes and pagination (layout_pages).
   The fake font is half the font size per character (16px text: 8px per character, 19.2px lines). */
#include "test_support.h"

#include <cmath>
#include <cstdio>

using namespace veyra::css;
using namespace veyra::css::test;

namespace {

int fail = 0;

void near(const char *what, double got, double want)
{
    if (std::fabs(got - want) > 0.01) { fail++; std::printf("FAIL %s: got %.3f want %.3f\n", what, got, want); }
}
void check(const char *what, bool ok)
{
    if (!ok) { fail++; std::printf("FAIL %s\n", what); }
}

struct Paged {
    Node root;
    Dom dom;
    StyleEngine styles;
    std::unique_ptr<StyleSheet> sheet;
    PagedLayout out;
    Paged(const std::string &html, const std::string &css, PageOptions opt = {}) : styles(dom)
    {
        root.tag = "html";
        size_t i = 0;
        parse_html(root, html, i);
        ParseOptions o;
        o.check = check_declaration;
        sheet = parse_stylesheet(css, o);
        styles.set_sheets({ { sheet.get(), CascadeOrigin::Author } });
        styles.update(&root);
        out = layout_pages(dom, styles, &root, opt);
    }
    LayoutBox *find(LayoutBox &b, const std::string &id)
    {
        if (b.node) {
            auto it = Dom::n(b.node)->attrs.find("id");
            if (it != Dom::n(b.node)->attrs.end() && it->second == id) return &b;
        }
        for (auto &c : b.children) if (auto *r = find(*c, id)) return r;
        return nullptr;
    }
    LayoutBox *get(const std::string &id) { return out.root ? find(*out.root, id) : nullptr; }
    std::string margin_text(size_t page, MarginBox k)
    {
        if (page >= out.pages.size()) return "<no page>";
        LayoutBox *b = out.pages[page].margin_boxes[size_t(k)];
        if (!b) return "<none>";
        std::string t;
        for (auto &l : b->lines) for (auto &r : l.runs) { if (!t.empty()) t += "|"; t += r.text; }
        return t;
    }
};

std::string blocks(int n, int h)
{
    std::string s = "<body style=\"margin:0\">";
    for (int i = 0; i < n; i++) s += "<div id=d" + std::to_string(i) + " style=\"height:" + std::to_string(h) + "px\"></div>";
    return s + "</body>";
}

} // namespace

int main()
{
    {   /* page selectors */
        ParseOptions o;
        auto sheet = parse_stylesheet("@page {} @page chapter:first:left, :blank {} @page :nope {} @page a :first {}", o);
        std::vector<PageSelector> sel;
        check("empty prelude parses", parse_page_selectors(*sheet, sheet->rules[0]->prelude, sel) && sel.size() == 1 && sel[0].name.empty());
        check("named with pseudos", parse_page_selectors(*sheet, sheet->rules[1]->prelude, sel) && sel.size() == 2);
        if (sel.size() == 2) {
            check("name read", sel[0].name == "chapter");
            check("specificity (1,1,1)", sel[0].specificity() == (1u << 16 | 1u << 8 | 1u));
            check("blank specificity (0,1,0)", sel[1].specificity() == 1u << 8);
            PageMatch m;
            m.name = "chapter"; m.first = true; m.left = true;
            check("matches a first left chapter page", page_selector_matches(sel[0], m));
            m.left = false;
            check("not a right one", !page_selector_matches(sel[0], m));
        }
        check("unknown pseudo is invalid", !parse_page_selectors(*sheet, sheet->rules[2]->prelude, sel));
        check("white space inside a selector is invalid", !parse_page_selectors(*sheet, sheet->rules[3]->prelude, sel));
    }
    {   /* size and margins */
        Paged p(blocks(1, 10), "@page { size: 400px 300px; margin: 50px 20px 30px 10%; }");
        check("one page", p.out.pages.size() == 1);
        if (!p.out.pages.empty()) {
            const Page &pg = p.out.pages[0];
            near("size width", pg.rect.w, 400);
            near("size height", pg.rect.h, 300);
            near("area x: 10% of the width", pg.area.x, 40);
            near("area y", pg.area.y, 50);
            near("area width", pg.area.w, 340);
            near("area height", pg.area.h, 220);
            near("content in the area", p.get("d0")->border.x, 40);
            near("content at the area top", p.get("d0")->border.y, 50);
            near("content width", p.get("d0")->border.w, 340);
        }
    }
    {
        Paged a(blocks(1, 10), "@page { size: A4 landscape }");
        if (!a.out.pages.empty()) { near("A4 landscape width", a.out.pages[0].rect.w, 297 * 96 / 25.4); near("A4 landscape height", a.out.pages[0].rect.h, 210 * 96 / 25.4); }
        Paged b(blocks(1, 10), "@page { size: landscape }", PageOptions { 600, 800, 0 });
        if (!b.out.pages.empty()) { near("landscape turns the default", b.out.pages[0].rect.w, 800); near("landscape height", b.out.pages[0].rect.h, 600); }
        Paged c(blocks(1, 10), "@page { size: 500px }");
        if (!c.out.pages.empty()) near("one length: a square", c.out.pages[0].rect.h, 500);
        Paged d(blocks(1, 10), "", PageOptions { 600, 800, 0 });
        if (!d.out.pages.empty()) near("auto: the default size", d.out.pages[0].rect.w, 600);
    }
    {   /* pagination: 80px blocks in a 200px area, pages stacked with a gap */
        Paged p(blocks(5, 80), "@page { size: 300px 300px; margin: 50px }", PageOptions { 816, 1056, 10 });
        check("three pages", p.out.pages.size() == 3);
        if (p.out.pages.size() == 3) {
            near("second page stacked below the first", p.out.pages[1].rect.y, 310);
            near("d1 stays on page 1", p.get("d1")->border.y, 130);
            near("d2 at the top of page 2", p.get("d2")->border.y, 310 + 50);
            near("d4 at the top of page 3", p.get("d4")->border.y, 620 + 50);
            near("page numbers", p.out.pages[2].number, 3);
            check("first page is right", p.out.pages[0].first && !p.out.pages[0].left);
            check("second page is left", p.out.pages[1].left && !p.out.pages[1].first);
        }
    }
    {   /* :first beats a later universal rule by specificity; :left and :right */
        Paged p(blocks(3, 150), "@page :first { margin-top: 10px } @page { size: 300px; margin: 50px } @page :left { margin-left: 5px }");
        check(":first: three pages", p.out.pages.size() == 3);
        if (p.out.pages.size() == 3) {
            near(":first margin", p.out.pages[0].area.y, 10);
            near("later pages: universal margin", p.out.pages[1].area.y - p.out.pages[1].rect.y, 50);
            near(":left margin on page 2", p.out.pages[1].area.x, 5);
            near(":right page keeps its margin", p.out.pages[2].area.x, 50);
            near("content follows the left margin", p.get("d1")->border.x, 5);
        }
    }
    {   /* a change of the page property breaks; named pages take their rules */
        Paged p("<body style=\"margin:0\"><div id=a style=\"height:20px\"></div><div id=b style=\"height:20px;page:wide\"></div>"
                "<div id=c style=\"height:20px;page:wide\"></div><div id=d style=\"height:20px\"></div></body>",
                "@page { size: 300px; margin: 0 } @page wide { size: 600px 300px }");
        check("named pages: three pages", p.out.pages.size() == 3);
        if (p.out.pages.size() == 3) {
            check("page 2 is named", p.out.pages[1].name == "wide");
            near("named page size", p.out.pages[1].rect.w, 600);
            near("b starts page 2", p.get("b")->border.y, 300);
            near("c shares page 2", p.get("c")->border.y, 320);
            near("d back on an unnamed page", p.get("d")->border.y, 600);
            check("page 3 unnamed", p.out.pages[2].name.empty());
        }
    }
    {   /* a named page of another width: its content is laid out at that width */
        Paged p("<body style=\"margin:0\"><div id=a style=\"height:20px\"></div><div id=w style=\"page:wide\"><p id=t style=\"margin:0\">"
                "aaaa aaaa aaaa aaaa aaaa</p></div><div id=c style=\"height:20px\"></div></body>",
                "@page { size: 100px 300px; margin: 0 } @page wide { size: 300px 300px; margin: 0 10px }");
        check("named width: three pages", p.out.pages.size() == 3);
        if (p.out.pages.size() == 3) {
            near("first page content width", p.get("a")->border.w, 100);
            near("named page content: its area width", p.get("w")->border.w, 280);
            near("named page content: at its area", p.get("w")->border.x, 10);
            check("text set at the wider measure", p.get("t")->lines.size() == 1);
            near("back to the first width", p.get("c")->border.w, 100);
        }
    }
    {   /* forced breaks: page, right (inserts a blank left page), :blank rules */
        Paged p("<body style=\"margin:0\"><div id=a style=\"height:20px\"></div><div id=b style=\"height:20px;break-before:right\"></div>"
                "<div id=c style=\"height:20px;break-before:page\"></div></body>",
                "@page { size: 200px; margin: 0 } @page :blank { @top-center { content: \"blank\" } }");
        check("right break: four pages", p.out.pages.size() == 4);
        if (p.out.pages.size() == 4) {
            check("page 2 blank", p.out.pages[1].blank && p.out.pages[1].left);
            near("b on page 3", p.get("b")->border.y, 400);
            near("c on page 4", p.get("c")->border.y, 600);
            check(":blank margin box", p.margin_text(1, MarginBox::TopCenter) == "blank");
            check("no box on a content page", p.margin_text(0, MarginBox::TopCenter) == "<none>");
        }
        Paged q("<body style=\"margin:0\"><div style=\"height:20px\"></div><div id=b style=\"height:20px;break-before:left\"></div></body>",
                "@page { size: 200px; margin: 0 }");
        check("left break on page 2 needs no blank", q.out.pages.size() == 2 && !q.out.pages[1].blank);
    }
    {   /* margin boxes: counters, placement, alignment */
        Paged p(blocks(3, 150), "@page { size: 400px 300px; margin: 40px 50px; "
                                "@top-center { content: \"Page \" counter(page) \" of \" counter(pages) } "
                                "@bottom-left { content: \"L\" } @bottom-right { content: \"RR\" } "
                                "@top-left-corner { content: \"c\" } @left-middle { content: \"m\" } }");
        check("margin boxes: three pages", p.out.pages.size() == 3);
        if (p.out.pages.size() == 3) {
            check("counter(page) of counter(pages)", p.margin_text(1, MarginBox::TopCenter) == "Page 2 of 3");
            const LayoutBox *tc = p.out.pages[0].margin_boxes[size_t(MarginBox::TopCenter)];
            /* "Page 1 of 3": 11 characters, 88px; the center box takes its max-content and is centered */
            near("top-center width", tc->border.w, 300);
            near("top-center x", tc->border.x, 50);
            near("top-center height: the top margin", tc->border.h, 40);
            near("text centered", tc->lines[0].runs[0].x, 200 - 44);
            near("text vertically centered", tc->lines[0].rect.y, (40 - 19.2) / 2);
            const LayoutBox *bl = p.out.pages[0].margin_boxes[size_t(MarginBox::BottomLeft)];
            const LayoutBox *br = p.out.pages[0].margin_boxes[size_t(MarginBox::BottomRight)];
            /* no center box: 8px and 16px of max-content share 300px in proportion */
            near("bottom-left width", bl->border.w, 100);
            near("bottom-right width", br->border.w, 200);
            near("bottom-right x", br->border.x, 150);
            near("bottom-right right-aligned", br->lines[0].runs[0].x, 350 - 16);
            near("bottom row y", bl->border.y, 260);
            const LayoutBox *c = p.out.pages[0].margin_boxes[size_t(MarginBox::TopLeftCorner)];
            near("corner size", c->border.w, 50);
            near("corner right-aligned", c->lines[0].runs[0].x, 50 - 8);
            const LayoutBox *lm = p.out.pages[2].margin_boxes[size_t(MarginBox::LeftMiddle)];
            near("left-middle spans the side", lm->border.h, 220);
            near("left-middle on page 3", lm->border.y, 600 + 40);
            check("page box carries the page style", p.out.pages[0].box && p.out.pages[0].box->style == p.out.pages[0].style.get());
        }
    }
    {   /* orphans and widows across pages: five lines, the area fits three */
        std::string html = "<body style=\"margin:0\"><p id=p style=\"margin:0;widows:3\">aaaa aaaa aaaa aaaa aaaa</p></body>";
        Paged p(html, "@page { size: 40px 58px; margin: 0 }");
        LayoutBox *b = p.get("p");
        if (!b || b->lines.size() != 5) { fail++; std::printf("FAIL widows: lines\n"); }
        else {
            near("widows: line 2 stays on page 1", b->lines[1].rect.y, 19.2);
            near("widows: line 3 moves to page 2", b->lines[2].rect.y, 58);
            near("widows: paragraph clipped to page 1", b->border.h, 58);
        }
    }
    {   /* a line taller than the page breaks inside its inline-block, whose lines count for orphans and widows */
        auto doc = [](const char *extra) {
            return std::string("<body style=\"margin:0\"><p style=\"margin:0\"><span id=ib style=\"display:inline-block;width:40px;") + extra +
                   "\">aaaa aaaa aaaa aaaa aaaa</span></p></body>";
        };
        auto atom = [](Paged &p) {
            LayoutBox *r = nullptr;
            for (auto &l : p.out.root->children[0]->children[0]->lines)
                for (LayoutBox *x : l.atoms) r = x;
            return r;
        };
        Paged a(doc(""), "@page { size: 100px 58px; margin: 0 }");
        LayoutBox *ib = atom(a);
        if (!ib || ib->lines.size() != 5) { fail++; std::printf("FAIL inline-block split: lines\n"); }
        else {
            near("inline-block split: three lines on page 1", ib->lines[2].rect.y, 38.4);
            near("inline-block split: line 4 tops page 2", ib->lines[3].rect.y, 58);
            check("inline-block split: two pages", a.out.pages.size() == 2);
        }
        Paged b(doc("widows:3"), "@page { size: 100px 58px; margin: 0 }");
        LayoutBox *ib2 = atom(b);
        if (ib2 && ib2->lines.size() == 5) near("inline-block split: its widows move line 3", ib2->lines[2].rect.y, 58);
        else { fail++; std::printf("FAIL inline-block split (widows): lines\n"); }
        Paged c(doc(""), "@page { size: 100px 200px; margin: 0 }");
        check("an inline-block that fits stays whole", c.out.pages.size() == 1);
    }
    {   /* position: fixed repeats on every page; page counters from the page context */
        Paged p("<body style=\"margin:0\"><div id=hd style=\"position:fixed;top:0;left:0;height:10px;width:50px\"></div>" +
                    std::string("<div style=\"height:150px\"></div><div style=\"height:150px\"></div><div style=\"height:150px\"></div></body>"),
                "@page { size: 300px 200px; margin: 20px; @bottom-center { content: counter(page) '/' counter(pages) } }"
                "@page :first { counter-reset: page 10 }");
        check("fixed: three pages", p.out.pages.size() == 3);
        int seen = 0;
        double ys[3] = { -1, -1, -1 };
        for (auto &c : p.out.root->children) {
            if (!c->style || !c->node) continue;
            auto it = Dom::n(c->node)->attrs.find("id");
            if (it != Dom::n(c->node)->attrs.end() && it->second == "hd" && seen < 3) ys[seen++] = c->border.y;
        }
        check("fixed: one box per page", seen == 3);
        if (seen == 3) {
            near("fixed: page 1", ys[0], 20);
            near("fixed: page 2", ys[1], 200 + 20);
            near("fixed: page 3", ys[2], 400 + 20);
        }
        check("counter-reset: page in @page :first", p.margin_text(0, MarginBox::BottomCenter) == "10/3");
        check("the page counter steps from there", p.margin_text(2, MarginBox::BottomCenter) == "12/3");
    }
    {   /* break-inside: avoid moves a whole box */
        Paged p("<body style=\"margin:0\"><div style=\"height:150px\"></div><div id=k style=\"break-inside:avoid\">"
                "<div style=\"height:40px\"></div><div id=k2 style=\"height:40px\"></div></div></body>",
                "@page { size: 200px; margin: 0 }");
        near("avoid: box moved whole", p.get("k")->border.y, 200);
        near("avoid: its children too", p.get("k2")->border.y, 240);
    }
    {   /* @page in @layer: a later layer beats an earlier one, unlayered beats both, !important reverses */
        Paged p(blocks(1, 10), "@layer a, b; @layer b { @page { size: 200px; margin: 5px !important } } @layer a { @page { size: 300px; margin: 9px !important } }"
                               "@page { margin: 1px }");
        if (!p.out.pages.empty()) {
            near("@page: the later layer wins", p.out.pages[0].rect.w, 200);
            near("@page: an important declaration in the earliest layer wins", p.out.pages[0].area.x, 9);
        }
        Paged q(blocks(1, 10), "@page { size: 250px } @layer z { @page { size: 400px } }");
        if (!q.out.pages.empty()) near("@page: unlayered beats layered", q.out.pages[0].rect.w, 250);
    }
    {   /* @page inside a @media that does not apply is ignored */
        Paged p(blocks(1, 10), "@page { size: 300px } @media (max-width: 10px) { @page { size: 100px } }");
        if (!p.out.pages.empty()) near("@media around @page", p.out.pages[0].rect.w, 300);
    }
    std::printf("pages: %d failed\n", fail);
    return fail ? 1 : 0;
}
