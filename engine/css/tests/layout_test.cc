/* Block and inline layout, on small documents written as HTML. The font is fake: every
   character is half the font size wide, so 16px text is 8px per character and a normal
   line is 19.2px tall (ascent 0.9em + descent 0.3em). */
#include "../src/layout/bidi.h"
#include "../src/layout/linebreak.h"
#include "../src/layout/dictionary.h"
#include "../src/layout/scroll_source.h"
#include "test_support.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>

using namespace veyra::css;

namespace {

using namespace veyra::css::test;

int fail = 0;

void near(const char *what, double got, double want)
{
    if (std::fabs(got - want) > 0.01) { fail++; std::printf("FAIL %s: got %.3f want %.3f\n", what, got, want); }
}

void check(const char *what, bool ok)
{
    if (!ok) { fail++; std::printf("FAIL %s\n", what); }
}

#define BODY0 "<body style=\"margin:0\">"

} // namespace

int main()
{
    {
        Doc d(BODY0 "<div id=a style=\"height:50px\"></div><div id=b style=\"height:30px;margin-top:20px\"></div></body>");
        near("block y", d.get("b")->border.y, 70);
        near("block width fills", d.get("a")->border.w, 800);
        near("body height", d.get("a")->border.h, 50);
    }
    {
        Doc d("<body><div id=a style=\"height:10px\"></div></body>");
        near("body margin 8px (UA)", d.get("a")->border.x, 8);
        near("body margin width", d.get("a")->border.w, 784);
    }
    {
        Doc d(BODY0 "<div id=a style=\"height:10px;margin-bottom:30px\"></div><div id=b style=\"height:10px;margin-top:20px\"></div></body>");
        near("sibling collapse", d.get("b")->border.y, 40);
    }
    {
        Doc d(BODY0 "<div id=p style=\"margin-top:20px\"><div id=c style=\"margin-top:30px;height:10px\"></div></div></body>");
        near("parent/child collapse: parent", d.get("p")->border.y, 30);
        near("parent/child collapse: child", d.get("c")->border.y, 30);
        near("parent height", d.get("p")->border.h, 10);
    }
    {
        Doc d(BODY0 "<div id=p style=\"margin-top:20px;padding-top:1px\"><div id=c style=\"margin-top:30px;height:10px\"></div></div></body>");
        near("padding stops collapse: parent", d.get("p")->border.y, 20);
        near("padding stops collapse: child", d.get("c")->border.y, 51);
    }
    {
        Doc d(BODY0 "<div id=a style=\"height:10px;margin-bottom:30px\"></div><div id=b style=\"height:10px;margin-top:-10px\"></div></body>");
        near("negative margin", d.get("b")->border.y, 30);
    }
    {
        Doc d(BODY0 "<div id=a style=\"height:10px;margin-bottom:10px\"></div><div id=e style=\"margin:10px 0\"></div><div id=b style=\"height:10px;margin-top:5px\"></div></body>");
        near("empty block collapses through", d.get("b")->border.y, 20);
    }
    {
        Doc d(BODY0 "<div id=a style=\"width:200px;margin:0 auto;height:10px\"></div></body>");
        near("auto margins x", d.get("a")->border.x, 300);
        near("auto margins w", d.get("a")->border.w, 200);
    }
    {
        Doc d(BODY0 "<div id=a style=\"width:50%;padding:10px;box-sizing:border-box;height:10px\"></div><div id=b style=\"width:50%;padding:10px\"></div></body>");
        near("border-box percent", d.get("a")->border.w, 400);
        near("content-box percent", d.get("b")->border.w, 420);
        near("padding adds to height", d.get("b")->border.h, 20);
    }
    {
        Doc d(BODY0 "<div id=a style=\"width:100px;margin-left:30px;border:2px solid\"></div></body>");
        near("border in width", d.get("a")->border.w, 104);
        near("margin-left", d.get("a")->border.x, 30);
        near("border height only", d.get("a")->border.h, 4);
    }
    {
        Doc d(BODY0 "<div id=a style=\"min-height:40px\"></div><div id=b style=\"height:100px;max-height:30px\"></div></body>");
        near("min-height", d.get("a")->border.h, 40);
        near("max-height", d.get("b")->border.h, 30);
    }
    {
        Doc d(BODY0 "<div id=a style=\"display:none;height:99px\"></div><div id=b style=\"height:10px\"></div></body>");
        if (d.get("a")) { fail++; std::printf("FAIL display:none produced a box\n"); }
        near("after display:none", d.get("b")->border.y, 0);
    }
    /* text */
    {
        Doc d(BODY0 "<div id=t style=\"width:56px\">aaa bbb ccc</div></body>");
        LayoutBox *t = d.get("t");
        if (t->lines.size() != 2) { fail++; std::printf("FAIL wrap: %zu lines\n", t->lines.size()); }
        else {
            if (t->lines[0].runs.size() != 1 || t->lines[0].runs[0].text != "aaa bbb") { fail++; std::printf("FAIL line 1 '%s'\n", t->lines[0].runs.empty() ? "" : t->lines[0].runs[0].text.c_str()); }
            if (t->lines[1].runs[0].text != "ccc") { fail++; std::printf("FAIL line 2\n"); }
            near("line height", t->lines[0].rect.h, 19.2);
            near("second line y", t->lines[1].rect.y, 19.2);
            near("baseline", t->lines[0].baseline, 14.4);
        }
        near("height from lines", t->border.h, 38.4);
    }
    {
        Doc d(BODY0 "<div id=t style=\"line-height:30px\">x</div></body>");
        near("line-height px", d.get("t")->border.h, 30);
        near("baseline with leading", d.get("t")->lines[0].baseline, 14.4 + (30 - 19.2) / 2);
    }
    {
        Doc d(BODY0 "<div id=c style=\"width:100px;text-align:center\">aaaa</div><div id=r style=\"width:100px;text-align:right\">aaaa</div></body>");
        near("center", d.get("c")->lines[0].runs[0].x, 34);
        near("right", d.get("r")->lines[0].runs[0].x, 68);
    }
    {
        Doc d(BODY0 "<div id=t>a<br>b</div></body>");
        near("br makes two lines", double(d.get("t")->lines.size()), 2);
        near("br height", d.get("t")->border.h, 38.4);
    }
    {
        Doc d(BODY0 "<div id=t>  a   b  </div></body>");
        LayoutBox *t = d.get("t");
        if (t->lines.size() != 1 || t->lines[0].runs[0].text != "a b") { fail++; std::printf("FAIL whitespace collapse: '%s'\n", t->lines.empty() ? "" : t->lines[0].runs[0].text.c_str()); }
    }
    {
        Doc d(BODY0 "<div id=t style=\"white-space:pre\">a  b\nc</div></body>");
        LayoutBox *t = d.get("t");
        if (t->lines.size() != 2 || t->lines[0].runs[0].text != "a  b") { fail++; std::printf("FAIL white-space:pre\n"); }
    }
    {
        Doc d(BODY0 "<div id=t style=\"width:24px\">abcdefgh ij</div></body>");
        near("long word overflows, not split", d.get("t")->lines[0].runs[0].width, 64);
        near("then next line", double(d.get("t")->lines.size()), 2);
    }
    {
        Doc d(BODY0 "<div id=t style=\"width:30px;white-space:nowrap\">aaa bbb ccc</div></body>");
        near("nowrap stays one line", double(d.get("t")->lines.size()), 1);
    }
    {
        Doc d(BODY0 "<div id=t>a<span style=\"padding:0 4px\">b</span>c</div></body>");
        auto &runs = d.get("t")->lines[0].runs;
        if (runs.size() != 3) { fail++; std::printf("FAIL inline runs: %zu\n", runs.size()); }
        else { near("run a", runs[0].x, 0); near("run b after padding", runs[1].x, 12); near("run c after padding", runs[2].x, 24); }
    }
    {
        Doc d(BODY0 "<div id=t style=\"text-indent:20px\">aa</div></body>");
        near("text-indent", d.get("t")->lines[0].runs[0].x, 20);
    }
    {
        Doc d(BODY0 "<div id=t>hi<p id=p style=\"margin:0\">x</p></div></body>");
        LayoutBox *t = d.get("t");
        near("anonymous box around inline text", t->children.size(), 2);
        near("block after anonymous", d.get("p")->border.y, 19.2);
        near("container height", t->border.h, 38.4);
    }
    {
        Doc d(BODY0 "<div id=t>x<span id=ib style=\"display:inline-block;padding:5px\">abcd</span>y</div></body>");
        LayoutBox *ib = d.get("ib");
        if (!ib) { fail++; std::printf("FAIL inline-block missing\n"); }
        else {
            near("inline-block shrink-to-fit", ib->border.w, 42);
            near("inline-block x after text", ib->border.x, 8);
            near("inline-block sits on baseline", ib->border.bottom(), d.get("t")->lines[0].baseline);
        }
    }
    {
        Doc d(BODY0 "<div id=p><p id=a style=\"margin:10px 0\">one</p><p id=b style=\"margin:10px 0\">two</p></div></body>");
        near("paragraph gap collapses", d.get("b")->border.y - d.get("a")->border.bottom(), 10);
        near("first p margin escapes parent", d.get("p")->border.y, 10);
    }
    {
        Doc d(BODY0 "<div id=a style=\"width:300px;font-size:10px\">hello</div><div id=b style=\"font-size:20px;width:5em\"></div></body>");
        near("font-size scales text", d.get("a")->lines[0].runs[0].width, 25);
        near("em width", d.get("b")->border.w, 100);
    }
    {
        Doc d("<h1 id=h>Title</h1><p id=p>text</p>");
        near("UA: h1 margin from 8px body, 21.44 margin", d.get("h")->border.y, 21.44);
        near("UA: h1 line", d.get("h")->border.h, 32 * 1.2);
    }

    /* flexbox */
    auto I = [](const std::string &id, const std::string &style, const std::string &inner = "") { return "<div id=" + id + " style=\"" + style + "\">" + inner + "</div>"; };
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;width:300px", I("a", "width:100px;height:20px") + I("b", "width:100px;height:20px")) + "</body>");
        near("flex row x a", d.get("a")->border.x, 0);
        near("flex row x b", d.get("b")->border.x, 100);
        near("flex container height", d.get("f")->border.h, 20);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;width:300px", I("a", "flex:1;height:10px") + I("b", "flex:2;height:10px")) + "</body>");
        near("flex grow 1:2 a", d.get("a")->border.w, 100);
        near("flex grow 1:2 b", d.get("b")->border.w, 200);
        near("flex grow b x", d.get("b")->border.x, 100);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;width:300px", I("a", "flex:1 1 0;height:10px") + I("b", "width:100px;height:10px")) + "</body>");
        near("grow into the rest", d.get("a")->border.w, 200);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;width:300px", I("a", "width:200px;height:10px") + I("b", "width:200px;height:10px")) + "</body>");
        near("shrink equal a", d.get("a")->border.w, 150);
        near("shrink equal b x", d.get("b")->border.x, 150);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;width:300px", I("a", "width:300px;height:10px") + I("b", "width:100px;height:10px;flex-shrink:0")) + "</body>");
        near("flex-shrink:0 keeps size", d.get("b")->border.w, 100);
        near("the other shrinks", d.get("a")->border.w, 200);
    }
    for (auto jc : std::vector<std::pair<const char *, std::pair<double, double>>>{
             { "center", { 100, 150 } }, { "flex-end", { 200, 250 } }, { "space-between", { 0, 250 } },
             { "space-around", { 50, 200 } }, { "space-evenly", { 200.0 / 3, 550.0 / 3 } } }) {
        Doc d(std::string(BODY0) + I("f", std::string("display:flex;width:300px;justify-content:") + jc.first, I("a", "width:50px;height:10px") + I("b", "width:50px;height:10px")) + "</body>");
        near((std::string("justify ") + jc.first + " a").c_str(), d.get("a")->border.x, jc.second.first);
        near((std::string("justify ") + jc.first + " b").c_str(), d.get("b")->border.x, jc.second.second);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;height:100px;align-items:center", I("a", "width:10px;height:20px")) + I("g", "display:flex;height:100px;align-items:flex-end", I("b", "width:10px;height:20px")) +
              I("h", "display:flex;height:100px", I("c", "width:10px")) + I("i", "display:flex;height:100px;align-items:flex-start", I("e", "width:10px;height:20px;align-self:flex-end")) + "</body>");
        near("align center", d.get("a")->border.y, 40);
        near("align flex-end", d.get("b")->border.y, 100 + 80);
        near("align stretch height", d.get("c")->border.h, 100);
        near("align-self wins", d.get("e")->border.y, 300 + 80);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;gap:10px;width:300px", I("a", "width:50px;height:10px") + I("b", "width:50px;height:10px")) + "</body>");
        near("gap", d.get("b")->border.x, 60);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;flex-wrap:wrap;width:100px;row-gap:5px", I("a", "width:60px;height:20px") + I("b", "width:60px;height:20px")) + "</body>");
        near("wrap: first line", d.get("a")->border.y, 0);
        near("wrap: second line with gap", d.get("b")->border.y, 25);
        near("wrap: second line x", d.get("b")->border.x, 0);
        near("wrap: container height", d.get("f")->border.h, 45);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;flex-direction:column;height:200px;width:300px", I("a", "height:30px") + I("b", "height:30px")) + "</body>");
        near("column y b", d.get("b")->border.y, 30);
        near("column stretch width", d.get("a")->border.w, 300);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;flex-direction:column;height:200px;justify-content:flex-end", I("a", "height:30px") + I("b", "height:30px")) + "</body>");
        near("column justify end", d.get("a")->border.y, 140);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;flex-direction:column;height:200px", I("a", "flex:1") + I("b", "flex:1")) + "</body>");
        near("column grow height", d.get("a")->border.h, 100);
        near("column grow y", d.get("b")->border.y, 100);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;flex-direction:column", I("a", "height:30px") + I("b", "height:40px")) + "</body>");
        near("column auto height = sum", d.get("f")->border.h, 70);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;flex-direction:row-reverse;width:300px", I("a", "width:50px;height:10px") + I("b", "width:50px;height:10px")) + "</body>");
        near("row-reverse a", d.get("a")->border.x, 250);
        near("row-reverse b", d.get("b")->border.x, 200);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;width:300px", I("a", "width:50px;height:10px") + I("b", "width:50px;height:10px;order:-1")) + "</body>");
        near("order", d.get("b")->border.x, 0);
        near("order: a after", d.get("a")->border.x, 50);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;width:300px", I("a", "width:50px;height:10px") + I("b", "width:50px;height:10px;margin-left:auto")) + "</body>");
        near("margin-left:auto pushes right", d.get("b")->border.x, 250);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;width:300px", "abcd") + "</body>");
        LayoutBox *f = d.get("f");
        near("anonymous item", double(f->children.size()), 1);
        near("anonymous item width", f->children[0]->border.w, 32);
        near("anonymous item height", f->border.h, 19.2);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;padding:10px;border:2px solid;width:200px", I("a", "width:50px;height:10px")) + "</body>");
        near("padding+border offset x", d.get("a")->border.x, 12);
        near("padding+border offset y", d.get("a")->border.y, 12);
        near("padding+border height", d.get("f")->border.h, 10 + 24);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;width:30px", I("a", "flex:1", "abcdefgh")) + "</body>");
        near("min-width:auto keeps the longest word", d.get("a")->border.w, 64);
    }
    {
        Doc d(std::string(BODY0) + "<span id=f style=\"display:inline-flex\">" + I("a", "width:50px;height:10px") + I("b", "width:50px;height:10px") + "</span></body>");
        near("inline-flex shrink-to-fit", d.get("f")->border.w, 100);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;width:300px;margin-bottom:10px", I("a", "width:50px;height:10px")) + I("g", "height:5px") + "</body>");
        near("flex container is a block in flow", d.get("g")->border.y, 20);
    }

    /* positioned boxes */
    {
        Doc d(std::string(BODY0) + I("a", "position:relative;left:10px;top:5px;height:20px") + I("b", "height:10px") + "</body>");
        near("relative x", d.get("a")->border.x, 10);
        near("relative y", d.get("a")->border.y, 5);
        near("relative leaves flow alone", d.get("b")->border.y, 20);
        Doc e(std::string(BODY0) + I("a", "position:relative;right:10px;bottom:5px;height:20px") + "</body>");
        near("relative right/bottom", e.get("a")->border.x, -10);
        near("relative bottom", e.get("a")->border.y, -5);
    }
    {
        Doc d(std::string(BODY0) + I("pad", "height:50px") +
              I("p", "position:relative;width:200px;height:100px", I("c", "position:absolute;top:10px;left:20px;width:30px;height:15px")) + "</body>");
        near("abs in relative: x", d.get("c")->border.x, 20);
        near("abs in relative: y", d.get("c")->border.y, 60);
        near("abs takes no space", d.get("p")->border.h, 100);
    }
    {
        Doc d(std::string(BODY0) + I("p", "position:relative;width:200px;height:100px", I("c", "position:absolute;right:0;bottom:0;width:30px;height:10px")) + "</body>");
        near("abs right", d.get("c")->border.x, 170);
        near("abs bottom", d.get("c")->border.y, 90);
    }
    {
        Doc d(std::string(BODY0) + I("p", "width:200px;height:100px;margin-top:40px", I("c", "position:absolute;top:5px;left:7px;width:10px;height:10px")) + "</body>");
        near("abs without positioned ancestor: x", d.get("c")->border.x, 7);
        near("abs without positioned ancestor: y", d.get("c")->border.y, 5);
    }
    {
        Doc d(std::string(BODY0) + I("p", "position:relative;width:200px;height:100px;padding:10px", I("c", "position:absolute;left:10px;right:10px;top:0;bottom:0")) + "</body>");
        near("abs stretch width", d.get("c")->border.w, 200 + 20 - 20);
        near("abs stretch height", d.get("c")->border.h, 120);
        near("abs in padding box origin", d.get("c")->border.x, 10);
    }
    {
        Doc d(std::string(BODY0) + I("p", "position:relative;width:200px;height:100px", I("c", "position:absolute;left:0;right:0;margin:0 auto;width:50px;height:10px")) + "</body>");
        near("abs auto margins center", d.get("c")->border.x, 75);
    }
    {
        Doc d(std::string(BODY0) + I("p", "position:relative;width:200px;height:100px", I("c", "position:absolute;left:0;top:0", "abcd")) + "</body>");
        near("abs shrink-to-fit", d.get("c")->border.w, 32);
        near("abs content height", d.get("c")->border.h, 19.2);
    }
    {
        Doc d(std::string(BODY0) + I("pad", "height:30px") + I("c", "position:absolute;width:10px;height:10px") + I("n", "height:5px") + "</body>");
        near("abs static position", d.get("c")->border.y, 30);
        near("abs does not move siblings", d.get("n")->border.y, 30);
    }
    {
        Doc d(std::string(BODY0) + I("pad", "height:900px") + I("c", "position:fixed;bottom:0;right:0;width:20px;height:10px") + "</body>");
        near("fixed x", d.get("c")->border.x, 780);
        near("fixed y", d.get("c")->border.y, 590);
    }
    {
        Doc d(std::string(BODY0) + I("p", "position:relative;left:10px;width:100px;height:50px", I("c", "position:absolute;left:0;top:0;width:5px;height:5px")) + "</body>");
        near("relative offset moves abs descendants", d.get("c")->border.x, 10);
    }
    {
        Doc d(std::string(BODY0) + I("p", "position:relative;width:200px;height:100px", I("c", "position:absolute;width:50%;height:50%")) + "</body>");
        near("abs percent width", d.get("c")->border.w, 100);
        near("abs percent height", d.get("c")->border.h, 50);
    }
    {
        Doc d(std::string(BODY0) + I("p", "position:relative;width:200px;height:100px;border:5px solid", I("c", "position:absolute;left:0;top:0;width:5px;height:5px")) + "</body>");
        near("abs inside the border: x", d.get("c")->border.x, 5);
        near("abs inside the border: y", d.get("c")->border.y, 5);
    }

    /* replaced elements */
    {
        Doc d(std::string(BODY0) + I("t", "", "<img id=i iw=100 ih=50>") + "</body>");
        near("img intrinsic w", d.get("i")->border.w, 100);
        near("img intrinsic h", d.get("i")->border.h, 50);
        near("img line height", d.get("t")->border.h, 50 + 4.8);
        near("img sits on baseline", d.get("i")->border.bottom(), d.get("t")->lines[0].baseline);
        if (!d.get("i")->replaced) { fail++; std::printf("FAIL replaced flag\n"); }
    }
    {
        Doc d(std::string(BODY0) + I("t", "", "<img id=i iw=100 ih=50 style=\"width:200px\">") + "</body>");
        near("img width only keeps ratio", d.get("i")->border.h, 100);
        Doc e(std::string(BODY0) + I("t", "", "<img id=i iw=100 ih=50 style=\"height:20px\">") + "</body>");
        near("img height only keeps ratio", e.get("i")->border.w, 40);
        Doc f(std::string(BODY0) + I("t", "", "<img id=i iw=100 ih=50 style=\"width:30px;height:40px\">") + "</body>");
        near("img both", f.get("i")->border.w, 30);
        near("img both h", f.get("i")->border.h, 40);
    }
    {
        Doc d(std::string(BODY0) + "<img id=i iw=100 ih=50 style=\"display:block;margin:0 auto\"></body>");
        near("block img centred", d.get("i")->border.x, 350);
        near("block img height", d.get("i")->border.h, 50);
    }
    {
        Doc d(std::string(BODY0) + I("c", "width:60px", "<img id=i iw=100 ih=50 style=\"max-width:100%;height:auto\">") + "</body>");
        near("max-width:100% scales down", d.get("i")->border.w, 60);
        near("and keeps the ratio", d.get("i")->border.h, 30);
    }
    {
        Doc d(std::string(BODY0) + I("t", "", "<img id=i>") + "</body>");
        near("no intrinsic size: 300 wide", d.get("i")->border.w, 300);
        near("no intrinsic size: 150 high", d.get("i")->border.h, 150);
    }
    {
        Doc d(std::string(BODY0) + I("t", "", "<img id=i iw=100 ih=50 style=\"padding:5px;border:1px solid\">") + "</body>");
        near("replaced padding+border w", d.get("i")->border.w, 112);
        near("replaced padding+border h", d.get("i")->border.h, 62);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;width:300px", "<img id=i iw=100 ih=50>" + I("b", "flex:1;height:10px")) + "</body>");
        near("flex img width", d.get("i")->border.w, 100);
        near("flex img height", d.get("i")->border.h, 50);
        near("flex sibling grows", d.get("b")->border.w, 200);
    }
    {
        Doc d(std::string(BODY0) + I("f", "display:flex;width:300px", "<img id=i iw=100 ih=50 style=\"flex:none;width:200px\">") + "</body>");
        near("flex img keeps ratio at forced width", d.get("i")->border.h, 100);
    }
    {
        Doc d(std::string(BODY0) + I("p", "position:relative;width:200px;height:100px", "<img id=i iw=30 ih=30 style=\"position:absolute;right:0;bottom:0\">") + "</body>");
        near("abs img x", d.get("i")->border.x, 170);
        near("abs img y", d.get("i")->border.y, 70);
    }

    /* generated content */
    {
        Doc d(std::string(BODY0) + "<p id=p style=\"margin:0\">ab</p></body>", 800, "p::before{content:\"xx\"} p::after{content:\"yyy\"}");
        near("before+after widen the line", d.get("p")->lines[0].runs.back().x + d.get("p")->lines[0].runs.back().width, 7 * 8);
    }




    /* position: sticky */
    {
        Doc d(std::string(BODY0) + "<div id=c style=\"height:1000px\"><div id=a style=\"height:50px\"></div><div id=s style=\"position:sticky;top:10px;height:30px\"></div><div style=\"height:900px\"></div></div></body>");
        LayoutBox *s = d.get("s");
        near("static place", s->border.y, 50);
        apply_sticky(*d.box, { 0, 0, 800, 600 });
        near("not yet stuck", s->border.y, 50);
        apply_sticky(*d.box, { 0, 100, 800, 600 });
        near("stuck below the top edge", s->border.y, 110);
        apply_sticky(*d.box, { 0, 30, 800, 600 });
        near("again: idempotent, not past its place", s->border.y, 50);
        apply_sticky(*d.box, { 0, 5000, 800, 600 });
        near("clamped to its container", s->border.y, 970);
        apply_sticky(*d.box, { 0, 0, 800, 600 });
        near("back", s->border.y, 50);
    }

    /* @container */
    {
        const char *css = ".box{container-type:inline-size} .in{height:10px;background:red} "
                          "@container (min-width: 300px){ .in{height:50px} } "
                          "@container (max-width: 299px){ .in{height:30px} }";
        Doc wide(std::string(BODY0) + "<div class=box style=\"width:400px\"><div id=i class=in></div></div></body>", 800, css);
        near("wide container", wide.get("i")->border.h, 50);
        Doc narrow(std::string(BODY0) + "<div class=box style=\"width:200px\"><div id=i class=in></div></div></body>", 800, css);
        near("narrow container", narrow.get("i")->border.h, 30);
        /* the container's width comes from layout (auto width = the viewport here) */
        Doc fluid(std::string(BODY0) + "<div class=box><div id=i class=in></div></div></body>", 800, css);
        near("measured container", fluid.get("i")->border.h, 50);
        Doc named(std::string(BODY0) + "<div class=box style=\"container:card / inline-size;width:350px\"><div id=i class=in></div></div></body>", 800,
                  ".in{height:1px} @container card (400px <= width <= 500px){ .in{height:7px} } @container card (width > 300px) and (width < 400px){ .in{height:9px} }");
        near("named container with ranges", named.get("i")->border.h, 9);
        Doc negated(std::string(BODY0) + "<div class=box style=\"width:100px\"><div id=i class=in></div></div></body>", 800,
                    ".box{container-type:inline-size} @container not (min-width: 150px){ .in{height:3px} }");
        near("not()", negated.get("i")->border.h, 3);
        Doc none(std::string(BODY0) + "<div style=\"width:100px\"><div id=i class=in></div></div></body>", 800, css);
        near("no container: rules don't apply", none.get("i")->border.h, 10);
    }

    /* counters and attr() */
    {
        Doc d(std::string(BODY0) + "<div style=\"counter-reset:sec\"><h2 id=a>x</h2><h2 id=b>y</h2><div style=\"counter-reset:sec\"><h2 id=c>z</h2></div><h2 id=e>w</h2></div></body>", 800,
              "h2{counter-increment:sec} h2::before{content:counter(sec) \".\"}");
        auto first = [&](const char *id) { return d.get(id)->lines[0].runs[0].text; };
        if (first("a") != "1.") { fail++; std::printf("FAIL counter 1: '%s'\n", first("a").c_str()); }
        if (first("b") != "2.") { fail++; std::printf("FAIL counter 2: '%s'\n", first("b").c_str()); }
        if (first("c") != "1.") { fail++; std::printf("FAIL nested scope: '%s'\n", first("c").c_str()); }
        if (first("e") != "2.") { fail++; std::printf("FAIL counter after nested (sibling scope): '%s'\n", first("e").c_str()); }
    }
    {
        Doc d(std::string(BODY0) + "<ol style=\"counter-reset:n\"><li><ol style=\"counter-reset:n\"><li id=a>x</li></ol></li></ol></body>", 800,
              "ol{list-style:none} li{counter-increment:n} li#a::before{content:counters(n, \"-\", upper-roman)}");
        if (d.get("a")->lines[0].runs[0].text != "I-I") { fail++; std::printf("FAIL counters(): '%s'\n", d.get("a")->lines[0].runs[0].text.c_str()); }
    }
    {
        Doc d(std::string(BODY0) + "<p id=a title=\"hi\">x</p></body>", 800, "p::after{content:\" (\" attr(title) \")\"}");
        bool found = false;
        for (auto &r : d.get("a")->lines.empty() ? std::vector<TextRun>() : d.get("a")->lines[0].runs) if (r.text.find("(hi)") != std::string::npos) found = true;
        if (!found) { fail++; std::printf("FAIL attr()\n"); }
    }



    /* text: transform, spacing, glue between inline elements, overflow-wrap, word-break */
    {
        Doc d(std::string(BODY0) + "<p id=a style=\"margin:0;text-transform:uppercase\">abc d\xC3\xA9</p></body>");
        if (d.get("a")->lines[0].runs[0].text != "ABC D\xC3\x89") { fail++; std::printf("FAIL uppercase: '%s'\n", d.get("a")->lines[0].runs[0].text.c_str()); }
        Doc c(std::string(BODY0) + "<p id=a style=\"margin:0;text-transform:capitalize\">hello big world</p></body>");
        if (c.get("a")->lines[0].runs[0].text != "Hello Big World") { fail++; std::printf("FAIL capitalize\n"); }
        Doc l(std::string(BODY0) + "<p id=a style=\"margin:0;text-transform:lowercase\">HeLLo</p></body>");
        if (l.get("a")->lines[0].runs[0].text != "hello") { fail++; std::printf("FAIL lowercase\n"); }
    }
    {
        Doc d(std::string(BODY0) + "<p id=a style=\"margin:0;letter-spacing:2px;word-spacing:10px;width:500px\">ab cd</p></body>");
        near("letter and word spacing widen the text", d.get("a")->lines[0].runs[0].width, 5 * 8 + 5 * 2 + 10);
    }
    {
        /* no break between "a" and "b" of a<b>b</b>: they are one word */
        Doc d(std::string(BODY0) + "<p id=a style=\"margin:0;width:24px\">xx ab<b>cdef</b></p></body>");
        const LayoutBox *a = d.get("a");
        if (a->lines.size() != 2) { fail++; std::printf("FAIL glued word lines: %zu\n", a->lines.size()); }
        else if (a->lines[1].runs.empty() || a->lines[1].runs[0].text != "ab") { fail++; std::printf("FAIL glued word starts the second line: '%s'\n", a->lines[1].runs.empty() ? "" : a->lines[1].runs[0].text.c_str()); }
    }
    {
        Doc d(std::string(BODY0) + "<p id=a style=\"margin:0;width:32px;overflow-wrap:break-word\">abcdefghij</p><p id=b style=\"margin:0;width:32px\">abcdefghij</p></body>");
        if (d.get("a")->lines.size() != 3) { fail++; std::printf("FAIL overflow-wrap lines: %zu\n", d.get("a")->lines.size()); }
        if (d.get("b")->lines.size() != 1) { fail++; std::printf("FAIL no break without overflow-wrap\n"); }
        near("break-word line width", d.get("a")->lines[0].runs[0].width, 32);
    }
    {
        Doc d(std::string(BODY0) + "<p id=a style=\"margin:0;width:40px;word-break:break-all\">abc defghijkl</p></body>");
        if (d.get("a")->lines.size() != 3) { fail++; std::printf("FAIL word-break lines: %zu\n", d.get("a")->lines.size()); }
    }

    /* list-style-position: inside, start / reversed / value */
    {
        Doc d(std::string(BODY0) + "<ul><li id=a style=\"list-style-position:inside\">xy</li></ul></body>");
        if (d.get("a")->has_marker) { fail++; std::printf("FAIL inside: no outside marker\n"); }
        const LayoutBox *a = d.get("a");
        if (a->lines.empty() || a->lines[0].runs.empty() || a->lines[0].runs[0].text.find("\xE2\x80\xA2") == std::string::npos) { fail++; std::printf("FAIL inside marker text\n"); }
        if (a->lines[0].runs[0].text.find("xy") == std::string::npos) { fail++; std::printf("FAIL marker and text share the line\n"); }
    }
    {
        Doc d(std::string(BODY0) + "<ol start=5><li id=a>x</li><li id=b>y</li><li id=c value=20>z</li><li id=e>w</li></ol><ol reversed=\"\"><li id=r1>a</li><li id=r2>b</li></ol></body>");
        if (d.get("a")->marker.text != "5. ") { fail++; std::printf("FAIL start: '%s'\n", d.get("a")->marker.text.c_str()); }
        if (d.get("b")->marker.text != "6. ") { fail++; std::printf("FAIL start next\n"); }
        if (d.get("c")->marker.text != "20. ") { fail++; std::printf("FAIL value: '%s'\n", d.get("c")->marker.text.c_str()); }
        if (d.get("e")->marker.text != "21. ") { fail++; std::printf("FAIL after value: '%s'\n", d.get("e")->marker.text.c_str()); }
        if (d.get("r1")->marker.text != "2. " || d.get("r2")->marker.text != "1. ") { fail++; std::printf("FAIL reversed: '%s' '%s'\n", d.get("r1")->marker.text.c_str(), d.get("r2")->marker.text.c_str()); }
    }

    /* list markers */
    {
        Doc d(std::string(BODY0) + "<ol><li id=a>x</li><li id=b>y</li><li id=c style=\"list-style-type:lower-roman\">z</li></ol><ul><li id=u>q</li></ul></body>");
        if (!d.get("a")->has_marker || d.get("a")->marker.text != "1. ") { fail++; std::printf("FAIL marker 1: '%s'\n", d.get("a")->marker.text.c_str()); }
        if (d.get("b")->marker.text != "2. ") { fail++; std::printf("FAIL marker 2\n"); }
        if (d.get("c")->marker.text != "iii. ") { fail++; std::printf("FAIL marker roman: '%s'\n", d.get("c")->marker.text.c_str()); }
        if (d.get("u")->marker.text != "\xE2\x80\xA2 ") { fail++; std::printf("FAIL bullet\n"); }
        near("marker ends at the content edge", d.get("a")->marker.x + d.get("a")->marker.width, d.get("a")->content().x);
        near("marker on first baseline", d.get("a")->marker.baseline, d.get("a")->lines[0].baseline);
    }

    /* floats */
    {
        Doc d(std::string(BODY0) + "<div id=c style=\"width:200px\"><div id=f style=\"float:left;width:50px;height:40px\"></div><div id=g style=\"float:right;width:30px;height:20px\"></div><p id=p style=\"margin:0\">aaaa bbbb cccc dddd eeee ffff gggg hhhh iiii jjjj kkkk llll mmmm nnnn oooo pppp qqqq</p></div></body>");
        near("left float x", d.get("f")->border.x, 0);
        near("right float x", d.get("g")->border.x, 170);
        near("both at top", d.get("g")->border.y, 0);
        const LayoutBox *p = d.get("p");
        near("first line starts after the left float", p->lines[0].rect.x, 50);
        near("first line width", p->lines[0].rect.w, 120);
        near("parent without bfc ignores float height", d.get("c")->border.h, p->border.h);
        /* line beside both floats holds 120/8 = 15 chars: "aaaa bbbb cccc" is 14 */
        if (p->lines[0].runs.empty() || p->lines[0].runs[0].text != "aaaa bbbb cccc") { fail++; std::printf("FAIL float line text: '%s'\n", p->lines[0].runs.empty() ? "" : p->lines[0].runs[0].text.c_str()); }
        /* below the left float (40) the line is full width again: 20px floats end first, line 3 is at y >= 40 */
        bool wide = false;
        for (const LineBox &l : p->lines) if (l.rect.y >= 40 - 0.01 && std::fabs(l.rect.x) < 0.01 && std::fabs(l.rect.w - 200) < 0.01) wide = true;
        if (!wide) { fail++; std::printf("FAIL lines below floats use the full width\n"); }
    }
    {
        Doc d(std::string(BODY0) + "<div id=c style=\"width:200px;overflow:hidden\"><div style=\"float:left;width:50px;height:80px\"></div></div></body>");
        near("a bfc contains its floats", d.get("c")->border.h, 80);
    }
    {
        Doc d(std::string(BODY0) + "<div style=\"width:200px\"><div style=\"float:left;width:50px;height:30px\"></div><div id=k style=\"clear:left;height:10px\"></div></div></body>");
        near("clear moves below the float", d.get("k")->border.y, 30);
    }
    {
        Doc d(std::string(BODY0) + "<div style=\"width:100px\"><div id=a style=\"float:left;width:60px;height:20px\"></div><div id=b style=\"float:left;width:60px;height:20px\"></div><div id=c2 style=\"float:left;width:30px;height:20px\"></div></div></body>");
        near("second float wraps below", d.get("b")->border.y, 20);
        near("second float at the left edge", d.get("b")->border.x, 0);
        near("third fits at the bottom row too", d.get("c2")->border.x, 60);
        near("third on the second row", d.get("c2")->border.y, 20);
    }
    {
        Doc d(std::string(BODY0) + "<p id=p style=\"width:200px;margin:0\">xx <img id=i iw=40 ih=30 style=\"float:right\"> yy zz</p></body>");
        near("inline float right edge", d.get("i")->border.right(), 200);
        near("inline float placed below the line it appeared on", d.get("i")->border.y, 19.2);
    }


    /* table-layout: fixed and <col> widths */
    {
        Doc d(std::string(BODY0) + "<table id=t style=\"border-spacing:0;width:300px;table-layout:fixed\"><tr><td id=a style=\"width:100px\">aaaaaaaaaaaaaaaaaaaaaaaa</td><td id=b>b</td><td id=c>c</td></tr></table></body>", 800, "td{padding:0}");
        near("fixed: the first row's width", d.get("a")->border.w, 100);
        near("fixed: the rest share equally", d.get("b")->border.w, 100);
        near("fixed: third", d.get("c")->border.w, 100);
        near("fixed: second column x", d.get("b")->border.x, d.get("a")->border.right());
    }
    {
        Doc d(std::string(BODY0) + "<table id=t style=\"border-spacing:0;width:300px;table-layout:fixed\"><col style=\"width:50px\"><col><tr><td id=a>x</td><td id=b>y</td></tr></table></body>", 800, "td{padding:0}");
        near("fixed with <col>", d.get("a")->border.w, 50);
        near("fixed with <col> rest", d.get("b")->border.w, 250);
    }
    {
        Doc d(std::string(BODY0) + "<table id=t style=\"border-spacing:0;width:400px\"><col style=\"width:300px\"><col><tr><td id=a>x</td><td id=b>yyyy</td></tr></table></body>", 800, "td{padding:0}");
        if (d.get("a")->border.w <= d.get("b")->border.w * 2) { fail++; std::printf("FAIL auto layout with <col>: %f vs %f\n", d.get("a")->border.w, d.get("b")->border.w); }
    }


    /* flex: align-items: baseline */
    {
        Doc d(std::string(BODY0) + "<div style=\"display:flex;align-items:baseline;width:400px\"><div id=a style=\"font-size:32px;padding-top:0\">A</div><div id=b style=\"padding-top:10px\">b</div></div></body>", 800);
        const LayoutBox *a = d.get("a"), *b = d.get("b");
        near("baselines line up", a->lines[0].baseline, b->lines[0].baseline);
        if (a->border.y == b->border.y) { fail++; std::printf("FAIL baseline: items should differ in top\n"); }
    }


    /* border-collapse: collapse */
    {
        Doc d(std::string(BODY0) + "<table id=t><tr><td id=a>x</td><td id=b>y</td></tr><tr><td id=c>z</td><td id=e>w</td></tr></table></body>", 800,
              "table{border-collapse:collapse} td{padding:0;border:2px solid red}");
        const LayoutBox *a = d.get("a"), *b = d.get("b"), *c = d.get("c");
        near("outer left edge: the whole border", a->border_width.left, 2);
        near("shared edge: half", a->border_width.right, 1);
        near("shared edge: half (neighbour)", b->border_width.left, 1);
        near("shared edge below: half", a->border_width.bottom, 1);
        near("outer top", a->border_width.top, 2);
        near("cells touch", b->border.x, a->border.right());
        near("rows touch", c->border.y, a->border.bottom());
        near("table has no border of its own", d.get("t")->border_width.left, 0);
    }
    {
        /* the wider border wins on a shared edge; the winner's color paints it */
        Doc d(std::string(BODY0) + "<table id=t><tr><td id=a style=\"border-right:6px solid blue\">x</td><td id=b style=\"border-left:2px solid red\">y</td></tr></table></body>", 800,
              "table{border-collapse:collapse} td{padding:0}");
        const LayoutBox *a = d.get("a"), *b = d.get("b");
        near("wide wins: half of 6", a->border_width.right, 3);
        near("wide wins on the neighbour too", b->border_width.left, 3);
        if (b->border_src[3] == nullptr || b->border_src_side[3] != 1) { fail++; std::printf("FAIL the neighbour takes its look from the winner\n"); }
    }
    {
        Doc d(std::string(BODY0) + "<table id=t><tr><td id=a style=\"border:4px hidden\">x</td><td id=b style=\"border:4px solid red\">y</td></tr></table></body>", 800,
              "table{border-collapse:collapse} td{padding:0}");
        near("hidden wins: no border on the shared edge", d.get("b")->border_width.left, 0);
    }

    /* tables */
    {
        Doc d(std::string(BODY0) + "<table id=t style=\"border-spacing:0\"><tr><td id=a>aaaa</td><td id=b>bb</td></tr><tr><td id=c>cc</td><td id=d>dddddd</td></tr></table></body>", 800, "td{padding:0}");
        near("column 1 width", d.get("a")->border.w, 32);
        near("column 2 width", d.get("b")->border.w, 48);
        near("same column, other row", d.get("c")->border.w, 32);
        near("second column x", d.get("d")->border.x, 32);
        near("table is as wide as its columns", d.get("t")->border.w, 80);
        near("row 2 y", d.get("c")->border.y, d.get("a")->border.bottom());
        near("table height", d.get("t")->border.h, 2 * 19.2);
    }
    {
        Doc d(std::string(BODY0) + "<table id=t style=\"border-spacing:4px\"><tr><td id=a>ab</td><td id=b>cd</td></tr></table></body>", 800, "td{padding:0}");
        near("spacing before first cell", d.get("a")->border.x, 4);
        near("spacing between cells", d.get("b")->border.x, 4 + 16 + 4);
        near("table width with spacing", d.get("t")->border.w, 4 + 16 + 4 + 16 + 4);
        near("cell y", d.get("a")->border.y, 4);
        near("table height with spacing", d.get("t")->border.h, 4 + 19.2 + 4);
    }
    {
        Doc d(std::string(BODY0) + "<table id=t style=\"border-spacing:0;width:300px\"><tr><td id=a>aa</td><td id=b>bbbb</td></tr></table></body>", 800, "td{padding:0}");
        near("specified width honoured", d.get("t")->border.w, 300);
        near("extra goes proportionally to max widths", d.get("a")->border.w, 100);
        near("other column", d.get("b")->border.w, 200);
    }
    {
        Doc d(std::string(BODY0) + "<table id=t style=\"border-spacing:0\"><tr><td id=a colspan=2>aaaaaaaaaa</td></tr><tr><td id=b>bb</td><td id=c>cc</td></tr></table></body>", 800, "td{padding:0}");
        near("colspan cell covers both columns", d.get("a")->border.w, 80);
        near("columns share the spanned width", d.get("b")->border.w, 40);
        near("second column x", d.get("c")->border.x, 40);
    }
    {
        Doc d(std::string(BODY0) + "<table style=\"border-spacing:0\"><tr><td id=a rowspan=2>x</td><td id=b>y</td></tr><tr><td id=c>z</td></tr></table></body>", 800, "td{padding:0}");
        near("rowspan cell spans both rows", d.get("a")->border.h, 2 * 19.2);
        near("second row cell is in column 2", d.get("c")->border.x, d.get("b")->border.x);
        near("second row below", d.get("c")->border.y, d.get("b")->border.bottom());
    }
    {
        Doc d(std::string(BODY0) + "<table style=\"border-spacing:0\"><tr><td id=a style=\"vertical-align:middle\">x</td><td id=b>y<br>y<br>y</td></tr></table></body>", 800, "td{padding:0}");
        near("row height from the tallest cell", d.get("a")->border.h, 3 * 19.2);
        near("middle-aligned text is centred", d.get("a")->lines[0].rect.y, 19.2);
    }
    {
        Doc d(std::string(BODY0) + "<table style=\"border-spacing:0\"><thead><tr><td id=h>h</td></tr></thead><tfoot><tr><td id=f>f</td></tr></tfoot><tbody><tr><td id=b>b</td></tr></tbody></table></body>", 800, "td{padding:0}");
        if (!(d.get("h")->border.y < d.get("b")->border.y && d.get("b")->border.y < d.get("f")->border.y)) { fail++; std::printf("FAIL thead first, tfoot last\n"); }
    }
    {
        Doc d(std::string(BODY0) + "<table id=t style=\"border-spacing:0;margin:0 auto\"><tr><td>aaaaaaaaaa</td></tr></table></body>", 800, "td{padding:0}");
        near("table with auto margins centres", d.get("t")->border.x, 360);
    }
    {
        Doc d(std::string(BODY0) + "<table id=t style=\"border-spacing:0;width:100px\"><caption id=c>cap</caption><tr><td id=a>x</td></tr></table></body>", 800, "td{padding:0}");
        near("caption above rows", d.get("a")->border.y, d.get("c")->border.bottom());
    }
    {
        Doc d(std::string(BODY0) + "<p style=\"width:100px;margin:0\">a<table id=t style=\"border-spacing:0;display:inline-table\"><tr><td>b</td></tr></table></p></body>", 800, "td{padding:0}");
        near("inline-table is an atom", d.get("t")->border.w, 8);
    }

    /* grid */
    {
        Doc d(std::string(BODY0) + "<div style=\"display:grid;grid-template-columns:100px 1fr 2fr;width:400px\"><div id=a>a</div><div id=b>b</div><div id=c>c</div><div id=d>d</div></div></body>");
        near("fixed column", d.get("a")->border.w, 100);
        near("1fr", d.get("b")->border.w, 100);
        near("2fr", d.get("c")->border.w, 200);
        near("2fr x", d.get("c")->border.x, 200);
        near("wraps to second row", d.get("d")->border.y, 19.2);
        near("second row first column", d.get("d")->border.x, 0);
    }
    {
        Doc d(std::string(BODY0) + "<div style=\"display:grid;grid-template-columns:repeat(3,50px);gap:10px 20px\"><div id=a></div><div id=b></div><div id=c></div><div id=d style=\"height:30px\"></div></div></body>");
        near("column gap", d.get("b")->border.x, 70);
        near("third", d.get("c")->border.x, 140);
        near("row gap", d.get("d")->border.y, 10);
    }
    {
        Doc d(std::string(BODY0) + "<div style=\"display:grid;grid-template-columns:1fr 1fr;grid-template-rows:50px 50px;width:200px\"><div id=a style=\"grid-column:2;grid-row:2\"></div><div id=b></div><div id=c></div></div></body>");
        near("explicit cell x", d.get("a")->border.x, 100);
        near("explicit cell y", d.get("a")->border.y, 50);
        near("auto items fill the first free cells", d.get("b")->border.x, 0);
        near("second auto item", d.get("c")->border.x, 100);
        near("second auto item row", d.get("c")->border.y, 0);
        near("stretched in the row", d.get("c")->border.h, 50);
    }
    {
        Doc d(std::string(BODY0) + "<div style=\"display:grid;grid-template-columns:repeat(4,50px);width:200px\"><div id=a style=\"grid-column:1 / span 3\"></div><div id=b style=\"grid-column:2 / -1;height:10px\"></div></div></body>");
        near("span 3", d.get("a")->border.w, 150);
        near("1 to -1 spans the explicit grid", d.get("b")->border.w, 150);
        near("b goes below a", d.get("b")->border.y, d.get("a")->border.bottom());
    }
    {
        Doc d(std::string(BODY0) + "<div style=\"display:grid;grid-template-columns:100px 1fr;grid-template-rows:30px 1fr 20px;grid-template-areas:'h h' 's m' 'f f';width:300px;height:200px\"><div id=m style=\"grid-area:m\"></div><div id=h style=\"grid-area:h\"></div><div id=s style=\"grid-area:s\"></div><div id=f style=\"grid-area:f\"></div></div></body>");
        near("header spans", d.get("h")->border.w, 300);
        near("sidebar", d.get("s")->border.w, 100);
        near("sidebar y", d.get("s")->border.y, 30);
        near("main x", d.get("m")->border.x, 100);
        near("main height takes the 1fr row", d.get("m")->border.h, 150);
        near("footer y", d.get("f")->border.y, 180);
    }
    {
        Doc d(std::string(BODY0) + "<div style=\"display:grid;grid-template-columns:auto auto;width:200px\"><div id=a>aaaaaa</div><div id=b>bb</div></div></body>");
        near("auto tracks stretch evenly", d.get("a")->border.w + d.get("b")->border.w, 200);
        if (d.get("a")->border.w <= d.get("b")->border.w) { fail++; std::printf("FAIL auto columns follow their content\n"); }
    }
    {
        Doc d(std::string(BODY0) + "<div style=\"display:grid;grid-template-columns:100px 100px;justify-items:center;align-items:center;grid-template-rows:60px\"><div id=a style=\"width:20px;height:10px\"></div></div></body>");
        near("justify-items center", d.get("a")->border.x, 40);
        near("align-items center", d.get("a")->border.y, 25);
    }
    {
        Doc d(std::string(BODY0) + "<div style=\"display:grid;grid-auto-rows:40px;grid-template-columns:50px 50px\"><div></div><div></div><div id=c></div></div></body>");
        near("grid-auto-rows", d.get("c")->border.h, 40);
        near("implicit row y", d.get("c")->border.y, 40);
    }
    {
        Doc d(std::string(BODY0) + "<div style=\"display:grid;grid-auto-flow:column;grid-template-rows:20px 20px\"><div id=a style=\"width:10px\"></div><div id=b style=\"width:10px\"></div><div id=c style=\"width:10px\"></div></div></body>");
        near("column flow fills down", d.get("b")->border.y, 20);
        near("then across (the implicit auto column stretches)", d.get("c")->border.x, 400);
    }
    {
        Doc d(std::string(BODY0) + "<div style=\"display:grid;grid-template-columns:50px 50px 50px;grid-auto-flow:row dense\"><div id=a style=\"grid-column:span 2\"></div><div id=b style=\"grid-column:span 2\"></div><div id=c></div></div></body>");
        near("dense fills the gap after a", d.get("c")->border.x, 100);
        near("dense gap row", d.get("c")->border.y, 0);
    }
    {
        Doc d(std::string(BODY0) + "<div style=\"display:grid;grid-template-columns:repeat(auto-fill,minmax(80px,1fr));width:350px\"><div id=a></div><div id=b></div><div id=c></div><div id=d></div><div id=e></div></div></body>");
        near("auto-fill makes 4 columns", d.get("d")->border.y, 0);
        near("fifth wraps", d.get("e")->border.y, d.get("a")->border.bottom());
        near("1fr over minmax", d.get("a")->border.w, 87.5);
    }
    {
        Doc d(std::string(BODY0) + "<div style=\"display:grid;grid-template-columns:[a] 50px [b] 50px [c]\"><div id=x style=\"grid-column:b / c\"></div></div></body>");
        near("named lines", d.get("x")->border.x, 50);
    }
    {
        Doc d(std::string(BODY0) + "<div id=g style=\"display:inline-grid;grid-template-columns:30px 40px\"><div></div><div></div></div></body>");
        near("inline-grid shrinks to its tracks", d.get("g")->border.w, 70);
    }

    /* transformed boxes contain absolute descendants */
    {
        Doc d(std::string(BODY0) + "<div id=t style=\"margin:50px;width:100px;height:100px;rotate:5deg\"><div id=a style=\"position:absolute;left:0;top:0;width:10px;height:10px\"></div></div></body>");
        near("abs box is placed against the rotated parent", d.get("a")->border.x, 50);
        near("y", d.get("a")->border.y, 50);
    }

    /* aspect-ratio, vertical-align, fit-content() */
    {
        Doc d(std::string(BODY0) + "<div id=a style=\"width:160px;aspect-ratio:16/9\"></div><div id=b style=\"width:100px;aspect-ratio:2;box-sizing:border-box;padding:10px\"></div><div id=c style=\"width:100px;height:10px;aspect-ratio:1\"></div></body>");
        near("16:9", d.get("a")->border.h, 90);
        near("border-box ratio applies to the border box", d.get("b")->border.h, 50);
        near("explicit height wins", d.get("c")->border.h, 10);
    }
    {
        Doc d(std::string(BODY0) + "<p id=p style=\"margin:0\">x<sup id=u style=\"vertical-align:super\">y</sup>z</p></body>");
        const LayoutBox *p = d.get("p");
        double base0 = p->lines[0].runs[0].baseline, base1 = p->lines[0].runs[1].baseline;
        near("super raises the text", base0 - base1, 16.0 / 3 + 1);
        if (p->lines[0].rect.h < 19.2 + 2) { fail++; std::printf("FAIL line grows for the raised text: %f\n", p->lines[0].rect.h); }
    }
    {
        Doc d(std::string(BODY0) + "<p id=p style=\"margin:0\">x<span style=\"vertical-align:-5px\">y</span></p></body>");
        const LayoutBox *p = d.get("p");
        near("negative length lowers", p->lines[0].runs[1].baseline - p->lines[0].runs[0].baseline, 5);
    }
    {
        Doc d(std::string(BODY0) + "<p id=p style=\"margin:0\">x<span style=\"vertical-align:sub\">y<b>z</b></span></p></body>");
        const LayoutBox *p = d.get("p");
        near("descendants move with the shifted box", p->lines[0].runs[2].baseline - p->lines[0].runs[0].baseline, 16.0 / 5 + 1);
    }
    {
        Doc d(std::string(BODY0) + "<div id=a style=\"width:fit-content(100px)\">aaaa</div><div id=b style=\"width:fit-content(20px)\">aaaa bbbb</div><div id=c style=\"width:fit-content(500px)\">aa</div></body>");
        near("fit-content(100px) with small content: the content", d.get("a")->border.w, 32);
        near("limit below max but above min: the limit", d.get("b")->border.w, 32);
        near("limit above max: the max", d.get("c")->border.w, 16);
    }

    /* multi-column */
    {
        std::string ps;
        for (int i = 0; i < 6; i++) ps += "<p style=\"margin:0;height:20px\">p</p>";
        Doc d(std::string(BODY0) + "<div id=m style=\"width:320px;column-count:3;column-gap:20px;column-rule:2px solid red\">" + ps + "</div></body>");
        const LayoutBox *m = d.get("m");
        near("balanced into 3 columns of 2", m->border.h, 40);
        near("column 1 x", m->children[0]->border.x, m->border.x);
        near("column 2 x", m->children[2]->border.x, m->border.x + 280.0 / 3 + 20 - 0.0 + 0 * 0);
        near("column 3 x", m->children[4]->border.x, m->border.x + 2 * (280.0 / 3 + 20));
        near("column 3 y", m->children[4]->border.y, m->border.y);
        near("column width", m->children[0]->border.w, 280.0 / 3);
        if (m->column_rules.size() != 2) { fail++; std::printf("FAIL rules: %zu\n", m->column_rules.size()); }
    }
    {
        Doc d(std::string(BODY0) + "<div id=m style=\"width:400px;column-width:150px;column-gap:0\"><p style=\"margin:0;height:10px\">a</p><p style=\"margin:0;height:10px\">b</p></div></body>");
        const LayoutBox *m = d.get("m");
        near("column-width gives 2 columns", m->children[1]->border.x, m->border.x + 200);
        near("one row high", m->border.h, 10);
    }
    {
        Doc d(std::string(BODY0) + "<div id=m style=\"width:200px;column-count:2;column-gap:0;height:100px\"><p style=\"margin:0;height:60px\">a</p><p style=\"margin:0;height:60px\">b</p></div></body>");
        const LayoutBox *m = d.get("m");
        near("fixed height fills the first column first", m->children[1]->border.x, m->border.x + 100);
        near("fixed height kept", m->border.h, 100);
    }
    {
        /* 2,000 paragraphs of 60 words in a 600px column */
        std::string html = "<body><div id=col style=\"width:600px\">";
        for (int i = 0; i < 2000; i++) {
            html += "<p>";
            for (int w = 0; w < 60; w++) html += "lorem" + std::to_string(w % 9) + " ";
            html += "<b>bold</b> <a>link</a></p>";
        }
        html += "</div></body>";
        Doc d(html);
        auto t0 = std::chrono::steady_clock::now();
        d.box = layout_document(d.dom, d.styles, &d.root, 800, 600);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        LayoutBox *col = d.get("col");
        size_t lines = 0;
        for (auto &p : col->children) lines += p->lines.size();
        std::printf("laid out %zu paragraphs, %zu lines in %.1f ms; column height %.0f\n", col->children.size(), lines, ms, col->border.h);
        if (col->children.size() != 2000 || lines < 2000) { fail++; std::printf("FAIL large document shape\n"); }
    }
    {   /* bidi: a Hebrew word between English words sits in visual order, right to left inside */
        Doc d(BODY0 "<div id=t style=\"width:400px\">abc \xD7\x90\xD7\x91 \xD7\x92\xD7\x93 def</div></body>");
        const LayoutBox *t = d.get("t");
        if (t->lines.empty()) { fail++; std::printf("FAIL bidi: no line\n"); }
        else {
            std::string vis;
            bool seen_rtl = false;
            for (const TextRun &r : t->lines[0].runs) { vis += r.text; seen_rtl |= r.rtl; }
            if (!seen_rtl) { fail++; std::printf("FAIL bidi: no rtl run\n"); }
            /* the two Hebrew words swap places: gd before ab */
            size_t a = vis.find("\xD7\x92"), b = vis.find("\xD7\x90");
            if (a == std::string::npos || b == std::string::npos || a > b) { fail++; std::printf("FAIL bidi: hebrew words not reversed\n"); }
        }
    }
    {   /* direction: rtl paragraph: Latin words keep their order and sit at the right edge; Hebrew runs go the other way */
        Doc d(BODY0 "<div id=t style=\"width:400px;direction:rtl\">abc def</div><div id=u style=\"width:400px;direction:rtl\">\xD7\x90 abc \xD7\x91</div></body>");
        const LayoutBox *t = d.get("t");
        if (t->lines.empty() || t->lines[0].runs.empty()) { fail++; std::printf("FAIL rtl: no line\n"); }
        else {
            const TextRun &r = t->lines[0].runs[0];
            if (r.text != "abc def") { fail++; std::printf("FAIL rtl: text '%s'\n", r.text.c_str()); }
            near("rtl run ends at right edge", r.x + r.width, 400);
        }
        const LayoutBox *u = d.get("u");
        std::string vis;
        for (const TextRun &r : u->lines[0].runs) vis += r.text;
        /* base rtl: the first Hebrew letter is rightmost, so it comes last in the left-to-right string */
        size_t a = vis.find("\xD7\x90"), b = vis.find("\xD7\x91");
        if (a == std::string::npos || b == std::string::npos || !(b < a)) { fail++; std::printf("FAIL rtl: hebrew order\n"); }
    }
    {   /* vertical-rl: text runs down, lines stack from the right; height is the inline size */
        Doc d(BODY0 "<div id=v style=\"writing-mode:vertical-rl;height:80px;width:100px\">aaaaaaaaaa bbbbbbbbbb</div>"
                    "<div id=after style=\"height:10px\"></div></body>");
        const LayoutBox *v = d.get("v");
        near("vertical box width", v->border.w, 100);
        near("vertical box height", v->border.h, 80);
        near("block after starts below", d.get("after")->border.y, 80);
        if (v->lines.size() != 2) { fail++; std::printf("FAIL vertical: %zu lines\n", v->lines.size()); }
        else {
            const LineBox &l0 = v->lines[0], &l1 = v->lines[1];
            if (l0.runs.empty() || !l0.runs[0].vertical) { fail++; std::printf("FAIL vertical: run not vertical\n"); }
            else {
                near("first line is rightmost", l0.rect.right(), 100);
                near("line width is line height", l0.rect.w, 19.2);
                near("second line to the left", l1.rect.right(), 100 - 19.2);
                near("run starts at top", l0.runs[0].baseline, 0);
                near("run length", l0.runs[0].width, 80);
            }
        }
    }
    {   /* vertical-lr: lines stack from the left; auto width grows with the lines */
        Doc d(BODY0 "<div id=v style=\"writing-mode:vertical-lr;height:80px\">aaaaaaaaaa bbbbbbbbbb</div></body>");
        const LayoutBox *v = d.get("v");
        near("vertical-lr width from lines", v->border.w, 38.4);
        if (v->lines.size() == 2) near("lr: first line leftmost", v->lines[0].rect.x, 0);
    }
    {   /* vertical text: text-orientation (mixed per character, upright, sideways), text-combine-upright,
           sideways-lr, and horizontal boxes inside vertical ones (orthogonal flows). Upright glyphs advance 1em. */
        Doc d(BODY0 "<div id=m style=\"writing-mode:vertical-rl;height:200px\">ab\xE6\x97\xA5\xE6\x9C\xAC</div>"
                    "<div id=u style=\"writing-mode:vertical-rl;height:200px;text-orientation:upright\">ab</div>"
                    "<div id=s style=\"writing-mode:sideways-rl;height:200px\">\xE6\x97\xA5</div>"
                    "<div id=c style=\"writing-mode:vertical-rl;height:200px\">x<span style=\"text-combine-upright:all\">12</span>y</div>"
                    "<div id=l style=\"writing-mode:sideways-lr;height:200px;width:40px\">abc</div>"
                    "<div id=o style=\"writing-mode:vertical-rl;height:200px;width:100px\"><p id=h style=\"writing-mode:horizontal-tb;margin:0\">abc</p>"
                    "<p id=h2 style=\"margin:0\">de</p></div></body>");
        const LayoutBox *m = d.get("m");
        if (m->lines.empty() || m->lines[0].runs.size() != 2) { fail++; std::printf("FAIL mixed: runs\n"); }
        else {
            const TextRun &a = m->lines[0].runs[0], &j = m->lines[0].runs[1];
            check("mixed: Latin sideways", a.vertical && !a.upright);
            check("mixed: ideographs upright", j.upright);
            near("mixed: upright advance 1em each", j.width, 32);
            near("mixed: upright run follows", j.baseline, a.baseline + a.width);
        }
        const LayoutBox *u = d.get("u");
        check("text-orientation: upright", !u->lines.empty() && u->lines[0].runs[0].upright);
        if (!u->lines.empty()) near("upright: 1em per letter", u->lines[0].runs[0].width, 32);
        check("sideways-rl: ideographs turn too", !d.get("s")->lines.empty() && !d.get("s")->lines[0].runs[0].upright);
        const LayoutBox *c = d.get("c");
        bool combined = false;
        for (const TextRun &r : c->lines[0].runs)
            if (r.combine) { combined = r.text == "12" && std::fabs(r.width - 16) < 0.01 && r.upright; }
        check("text-combine-upright: one 1em upright cell", combined);
        const LayoutBox *l = d.get("l");
        if (l->lines.empty() || l->lines[0].runs.empty()) { fail++; std::printf("FAIL sideways-lr: no runs\n"); }
        else {
            const TextRun &r = l->lines[0].runs[0];
            check("sideways-lr: counter-clockwise", r.vertical && r.ccw);
            near("sideways-lr: starts at the bottom", r.baseline, l->border.bottom());
            near("sideways-lr: first line at the left", l->lines[0].rect.x, l->border.x);
        }
        const LayoutBox *o = d.get("o"), *h = d.get("h"), *h2 = d.get("h2");
        if (!h || h->lines.empty() || h->lines[0].runs.empty()) { fail++; std::printf("FAIL orthogonal: no box\n"); }
        else {
            check("orthogonal: text stays horizontal", !h->lines[0].runs[0].vertical);
            near("orthogonal: fit-content width", h->border.w, 24);
            near("orthogonal: height of its lines", h->border.h, 19.2);
            near("orthogonal: first block at the right", h->border.right(), o->border.right());
            near("orthogonal: at the top", h->border.y, o->border.y);
            if (h2 && !h2->lines.empty() && !h2->lines[0].runs.empty()) {
                check("the next block is vertical again", h2->lines[0].runs[0].vertical);
                near("the next block to its left", h2->border.right(), h->border.x);
            }
        }
    }
    {   /* subgrid: the item's columns are the parent's tracks it spans */
        Doc d(BODY0 "<div style=\"display:grid;grid-template-columns:100px 200px 50px;width:350px\">"
                    "<div id=sub style=\"display:grid;grid-column:2 / 4;grid-template-columns:subgrid\">"
                    "<div id=c1 style=\"height:10px\"></div><div id=c2 style=\"height:10px\"></div></div></div></body>");
        near("subgrid item spans two tracks", d.get("sub")->border.w, 250);
        near("subgrid child 1 gets track 2", d.get("c1")->border.w, 200);
        near("subgrid child 2 gets track 3", d.get("c2")->border.w, 50);
        near("subgrid child 2 offset", d.get("c2")->border.x - d.get("c1")->border.x, 200);
    }
    {   /* subgrid rows share the parent's row heights; line names come from the subgrid */
        Doc d(BODY0 "<div style=\"display:grid;grid-template-rows:30px 40px;grid-template-columns:100px\">"
                    "<div id=sub style=\"display:grid;grid-row:1 / 3;grid-template-rows:subgrid\">"
                    "<div id=r1></div><div id=r2></div></div></div></body>");
        near("subgrid row 1 height", d.get("r1")->border.h, 30);
        near("subgrid row 2 height", d.get("r2")->border.h, 40);
    }
    {   /* vertical-align: top and bottom align to the line box, not the baseline */
        Doc d(BODY0 "<div id=t>x<span id=a style=\"display:inline-block;width:10px;height:50px;vertical-align:top\"></span></div>"
                    "<div id=b>x<span id=bb style=\"display:inline-block;width:10px;height:50px;vertical-align:bottom\"></span></div>"
                    "<div id=c>x<span id=cc style=\"display:inline-block;width:10px;height:10px;vertical-align:text-top\"></span></div></body>");
        const LayoutBox *t = d.get("t");
        near("va top: line grows below", t->border.h, 50);
        near("va top: baseline unchanged", t->lines[0].baseline, 14.4);
        near("va top: atom at line top", d.get("a")->border.y, 0);
        const LayoutBox *b = d.get("b");
        near("va bottom: line height", b->border.h, 50);
        near("va bottom: baseline pushed down", b->lines[0].baseline - b->border.y, 45.2);
        near("va bottom: atom at line bottom", d.get("bb")->border.bottom(), b->border.bottom());
        const LayoutBox *c = d.get("c");
        near("va text-top: atom top at parent ascent", d.get("cc")->border.y, c->lines[0].baseline - 14.4);
    }
    {   /* auto margins on grid items absorb the free space and stop stretching */
        Doc d(BODY0 "<div style=\"display:grid;grid-template-columns:200px;grid-template-rows:100px\">"
                    "<div id=g style=\"margin:auto;width:50px;height:20px\"></div></div>"
                    "<div style=\"display:grid;grid-template-columns:200px;grid-template-rows:100px\">"
                    "<div id=h style=\"margin-left:auto;margin-top:auto\">ab</div></div></body>");
        const LayoutBox *g = d.get("g");
        near("grid auto margins center x", g->border.x, 75);
        near("grid auto margins center y", g->border.y, 40);
        const LayoutBox *h = d.get("h");
        near("grid margin-left:auto: no stretch", h->border.w, 16);
        near("grid margin-left:auto: pushed right", h->border.right(), 200);
        near("grid margin-top:auto: pushed down", h->border.bottom(), 200);
    }
    {   /* a box establishing a BFC sits beside a float, or below it when too wide */
        Doc d(BODY0 "<div style=\"width:300px\"><div style=\"float:left;width:100px;height:50px\"></div>"
                    "<div id=o style=\"overflow:hidden;height:20px\"></div>"
                    "<div id=w style=\"overflow:hidden;width:250px;height:10px\"></div>"
                    "<div id=p style=\"height:5px\"></div></div></body>");
        const LayoutBox *o = d.get("o");
        near("bfc beside float: x", o->border.x, 100);
        near("bfc beside float: narrowed", o->border.w, 200);
        near("bfc beside float: y", o->border.y, 0);
        const LayoutBox *w = d.get("w");
        near("too-wide bfc moves below float", w->border.y, 50);
        near("too-wide bfc keeps x", w->border.x, 0);
        near("plain block ignores float", d.get("p")->border.x, 0);
    }
    {   /* container query units: the nearest container's content box, else the viewport */
        Doc d(BODY0 "<div style=\"container-type:inline-size;width:400px\"><div id=a style=\"width:50cqw;height:10cqh\"></div></div>"
                    "<div style=\"container-type:size;width:300px;height:200px;padding:0 50px\"><div id=b style=\"width:10cqmax;height:25cqb\"></div></div>"
                    "<div style=\"container-type:inline-size\"><div id=c style=\"width:25cqi;height:1px\"></div></div>"
                    "<div id=v style=\"width:10cqw;height:1px\"></div></body>");
        near("cqw of an inline-size container", d.get("a")->border.w, 200);
        near("cqh falls back to the viewport", d.get("a")->border.h, 80); /* the style viewport: 1280x800 */
        near("cqmax of a size container (content box)", d.get("b")->border.w, 30);
        near("cqb", d.get("b")->border.h, 50);
        near("cqi of a measured container", d.get("c")->border.w, 200); /* layout width 800 */
        near("no container: viewport", d.get("v")->border.w, 128);
    }
    {   /* @property: initial values, inheritance, syntax checks, computed lengths */
        const char *css =
            "@property --w { syntax: '<length>'; inherits: false; initial-value: 30px }"
            "@property --c { syntax: '<color>'; inherits: true; initial-value: red }"
            "@property --n { syntax: '<number> | auto'; inherits: true; initial-value: auto }"
            "@property --bad { syntax: '<length>'; inherits: false; initial-value: 2em }" /* not computationally independent */
            "#p { --w: 10px; --n: 3; font-size: 20px } #q { --w: 2em } #r { --w: red; --c: blue } #s { --bad: 5px }"
            "div div { width: var(--w); height: 1px }";
        Doc d(BODY0 "<div id=p style=\"width:400px\"><div id=q></div><div id=r></div><div id=s></div><div id=t></div></div></body>", 800, css);
        auto cv = [&](const char *id, const char *name) {
            const auto &m = d.get(id)->style->custom();
            auto it = m.find(name);
            return it == m.end() ? std::string("-") : it->second;
        };
        auto want = [&](const char *what, const std::string &got, const char *w) {
            if (got != w) { fail++; std::printf("FAIL %s: got '%s' want '%s'\n", what, got.c_str(), w); }
        };
        want("@property own value", cv("p", "--w"), "10px");
        want("@property: em computes to px", cv("q", "--w"), "40px");
        want("@property: inherits:false takes the initial value", cv("t", "--w"), "30px");
        near("@property: initial value via var()", d.get("t")->border.w, 30);
        near("@property: computed length via var()", d.get("q")->border.w, 40);
        want("@property: invalid value -> initial", cv("r", "--w"), "30px");
        want("@property: color computes", cv("r", "--c"), "rgb(0, 0, 255)");
        want("@property: inherited initial color", cv("t", "--c"), "rgb(255, 0, 0)");
        want("@property: alternatives, inherited", cv("t", "--n"), "3");
        want("@property: invalid registration ignored", cv("s", "--bad"), "5px");
    }
    {   /* style() and scroll-state() container queries */
        const char *css = ".in{height:1px}"
                          "@container style(--theme: dark) { .in{height:2px} }"
                          "@container style(--flag) { .f{height:3px} }"
                          "@container not style(--theme: dark) { .n{height:4px} }"
                          "@container card style(--theme:   dark) and (width > 100px) { .s{height:5px} }"
                          "@container style((--theme: dark) or (--theme: dim)) { .o{height:6px} }"
                          "@container scroll-state(stuck: none) { .ss{height:7px} }"
                          "@container scroll-state(stuck: top) { .st{height:8px} }";
        Doc d(BODY0 "<div style=\"--theme: dark\"><div id=a class=in></div><div id=f class=\"in f\"></div><div id=o class=\"in o\"></div></div>"
                    "<div style=\"--theme: light; --flag: 1\"><div id=b class=in></div><div id=g class=\"in f\"></div><div id=n class=\"in n\"></div></div>"
                    "<div style=\"container: card / inline-size; width:200px; --theme: dark\"><div id=s class=\"in s\"></div></div>"
                    "<div style=\"container-type: scroll-state\"><div id=ss class=\"in ss\"></div><div id=st class=\"in st\"></div></div>"
                    "<div><div id=nss class=\"in ss\"></div></div></body>", 800, css);
        near("style(): match", d.get("a")->border.h, 2);
        near("style(): other value", d.get("b")->border.h, 1);
        near("style(--x): unset", d.get("f")->border.h, 2);
        near("style(--x): set", d.get("g")->border.h, 3);
        near("not style()", d.get("n")->border.h, 4);
        near("style() and size, named", d.get("s")->border.h, 5);
        near("style() with or", d.get("o")->border.h, 6);
        near("scroll-state(stuck: none)", d.get("ss")->border.h, 7);
        near("scroll-state(stuck: top) is false", d.get("st")->border.h, 1);
        near("scroll-state needs its container type", d.get("nss")->border.h, 1);
    }
    {   /* multi-column: column-span: all, forced breaks, break-inside: avoid */
        Doc d(BODY0 "<div id=m style=\"columns:2;column-gap:0;width:400px\">"
                    "<div id=a style=\"height:20px\"></div><div id=b style=\"height:20px\"></div>"
                    "<h2 id=s style=\"column-span:all;height:10px;margin:0\"></h2>"
                    "<div id=c style=\"height:20px\"></div><div id=e style=\"height:20px\"></div></div>"
                    "<div id=m2 style=\"columns:2;column-gap:0;width:400px\">"
                    "<div id=p1 style=\"height:10px\"></div><div id=p2 style=\"height:10px;break-before:column\"></div>"
                    "<div id=p3 style=\"height:10px\"></div></div>"
                    "<div id=m3 style=\"columns:2;column-gap:0;width:400px\">"
                    "<div>l1<br>l2</div><div id=x style=\"break-inside:avoid\">x1<br>x2<br>x3<br>x4</div></div></body>");
        near("spanner: first set balanced", d.get("b")->border.x, 200);
        near("spanner: first set top", d.get("b")->border.y, 0);
        near("spanner: full width", d.get("s")->border.w, 400);
        near("spanner: below the first set", d.get("s")->border.y, 20);
        near("spanner: next set below it", d.get("c")->border.y, 30);
        near("spanner: next set balanced", d.get("e")->border.x, 200);
        near("spanner: container height", d.get("m")->border.h, 50);
        near("break-before: column", d.get("p2")->border.x, 200);
        near("break-before: column, top", d.get("p2")->border.y - d.get("m2")->border.y, 0);
        near("after the forced break", d.get("p3")->border.x, 200);
        const LayoutBox *x = d.get("x");
        near("break-inside: avoid moves the box whole", x->border.x, 200);
        bool same = true;
        for (const LineBox &l : x->lines) if (std::fabs(l.rect.x - 200) > 0.01) same = false;
        if (!same) { fail++; std::printf("FAIL break-inside: avoid split the lines\n"); }
    }
    {   /* floats count in shrink-to-fit widths */
        Doc d(BODY0 "<div id=a style=\"display:inline-block\"><span style=\"float:left;width:100px;height:10px\"></span>abc</div>"
                    "<div id=b style=\"position:absolute;top:100px\"><div style=\"float:left;width:50px;height:10px\"></div>"
                    "<div style=\"width:30px;height:10px\"></div></div>"
                    "<div id=c style=\"position:absolute;top:200px\"><div style=\"float:left;width:50px;height:10px\"></div>"
                    "<div style=\"clear:left;width:30px;height:10px\"></div></div></body>");
        near("float beside text in inline-block", d.get("a")->border.w, 124);
        near("float beside a block", d.get("b")->border.w, 80);
        near("cleared block does not add", d.get("c")->border.w, 50);
    }
    {   /* baseline alignment: grid items in a row, table cells in a row */
        Doc d(BODY0 "<div style=\"display:grid;grid-template-columns:100px 100px;align-items:baseline\">"
                    "<div id=g1 style=\"font-size:32px\">x</div><div id=g2>x</div></div>"
                    "<table style=\"border-spacing:0\"><tr><td id=t1 style=\"padding:10px 0 0 0\">x</td><td id=t2 style=\"padding:0\">x</td>"
                    "<td id=t3 style=\"padding:0;vertical-align:top\">x</td></tr></table></body>");
        const LayoutBox *g1 = d.get("g1"), *g2 = d.get("g2");
        near("grid baseline: shared", g2->lines[0].baseline, g1->lines[0].baseline);
        near("grid baseline: smaller item moves down", g2->border.y - g1->border.y, 14.4);
        const LayoutBox *t1 = d.get("t1"), *t2 = d.get("t2"), *t3 = d.get("t3");
        near("table baseline: shared", t2->lines[0].baseline, t1->lines[0].baseline);
        near("table baseline: cell box fills the row", t2->border.y, t1->border.y);
        near("vertical-align: top cell stays up", t3->lines[0].baseline - t3->border.y, 14.4);
    }
    {   /* shape-outside: lines wrap around the float's shape, not its box */
        std::string text;
        for (int i = 0; i < 60; i++) text += "aa ";
        Doc d(std::string(BODY0 "<div id=t style=\"width:300px\"><div style=\"float:left;width:100px;height:100px;shape-outside:circle(50%)\"></div>")
              + text + "</div><div id=u style=\"width:300px\"><div style=\"float:left;width:100px;height:100px;shape-outside:circle(50%);shape-margin:10px\"></div>"
              + text + "</div><div id=v style=\"width:300px\"><div style=\"float:left;width:100px;height:100px;shape-outside:polygon(0 0, 100% 0, 0 100%)\"></div>"
              + text + "</div><div id=w style=\"width:300px\"><div style=\"float:left;width:100px;height:100px\"></div>" + text + "</div></body>");
        /* the text sits in an anonymous box after the float */
        auto text_box = [&](const char *id) -> const LayoutBox * {
            for (const auto &c : d.get(id)->children) if (!c->lines.empty()) return c.get();
            return d.get(id);
        };
        const LayoutBox *t = text_box("t");
        /* line 0: band [0, 19.2]; the circle (r 50 at 50,50) reaches x = 50 + 50 * sqrt(1 - (30.8/50)^2) */
        double want0 = 50 + 50 * std::sqrt(1 - (30.8 / 50) * (30.8 / 50));
        near("circle: first line starts at the curve", t->lines[0].rect.x, want0);
        near("circle: middle line at the full radius", t->lines[2].rect.x, 100);
        near("circle: below the float", t->lines[6].rect.x, 0);
        const LayoutBox *u = text_box("u");
        near("shape-margin widens the exclusion", u->lines[0].rect.x, std::min(100.0, 50 + 50 * std::sqrt(1 - std::pow(std::max(0.0, 30.8 - 10) / 50, 2)) + 10));
        const LayoutBox *v = text_box("v");
        near("polygon: top line beside the wide part", v->lines[0].rect.x, 100);
        near("polygon: lower line closer", v->lines[3].rect.x, 100 - 57.6);
        near("no shape: the margin box", text_box("w")->lines[0].rect.x, 100);
    }
    {   /* style sharing between siblings never mixes up styles */
        Doc d(BODY0 "<ul><li id=a>a</li><li id=b style=\"width:10px\">b</li><li id=c>c</li><li id=e class=k>e</li><li id=f>f</li></ul>"
                    "<table style=\"border-collapse:collapse\"><tr><td id=t1 style=\"border:2px solid\">1</td><td id=t2>2</td></tr></table></body>",
              800, "li{height:5px} .k{height:9px}");
        if (d.get("a")->style != d.get("c")->style || d.get("a")->style != d.get("f")->style) { fail++; std::printf("FAIL sharing: identical siblings not shared\n"); }
        if (d.get("a")->style == d.get("b")->style) { fail++; std::printf("FAIL sharing: inline style shared\n"); }
        near("sharing: own class", d.get("e")->border.h, 9);
        near("sharing: inline style", d.get("b")->border.w, 10);
        if (d.get("t1")->style == d.get("t2")->style) { fail++; std::printf("FAIL sharing: table cells shared\n"); }
    }
    {   /* display: grid-lanes (masonry): items fill the shortest lane */
        auto lanes = [](const char *tol) {
            return std::string(BODY0 "<div id=g style=\"display:grid-lanes;grid-template-columns:repeat(3,100px);fit-tolerance:") + tol +
                   "\"><div style=\"height:25px\"></div><div style=\"height:20px\"></div><div style=\"height:60px\"></div>"
                   "<div id=d style=\"height:10px\"></div><div id=w style=\"grid-column:span 2;height:5px\"></div></div></body>";
        };
        Doc a(lanes("0px"));
        near("lanes: shortest lane", a.get("d")->border.x, 100);
        near("lanes: below its lane's items", a.get("d")->border.y, 20);
        near("lanes: spanning item width", a.get("w")->border.w, 200);
        near("lanes: spanning item sits below both lanes", a.get("w")->border.y, 30);
        near("lanes: container height", a.get("g")->border.h, 60);
        Doc b(lanes("16px"));
        near("lanes: tolerance prefers the first lane", b.get("d")->border.x, 0);
        near("lanes: tolerance, y", b.get("d")->border.y, 25);
    }
    {   /* grid lanes along rows: grid-template-rows sets the lanes, items stack from the inline start */
        Doc a(BODY0 "<div id=g style=\"display:grid-lanes;grid-template-rows:30px 30px 30px;fit-tolerance:0px;gap:0\">"
                    "<div id=a style=\"width:25px\"></div><div style=\"width:20px\"></div><div style=\"width:60px\"></div>"
                    "<div id=d style=\"width:10px\"></div><div id=w style=\"grid-row:span 2;width:5px\"></div><div id=t>abcd</div></div></body>");
        near("row lanes: first item at the start", a.get("a")->border.x, 0);
        near("row lanes: stretched to the lane", a.get("a")->border.h, 30);
        near("row lanes: the lane furthest to the start", a.get("d")->border.y, 30);
        near("row lanes: after its lane's items", a.get("d")->border.x, 20);
        near("row lanes: spanning item x", a.get("w")->border.x, 30);
        near("row lanes: spanning item y", a.get("w")->border.y, 0);
        near("row lanes: spanning item height", a.get("w")->border.h, 60);
        near("row lanes: fit-content width", a.get("t")->border.w, 32);
        near("row lanes: text item x", a.get("t")->border.x, 35);
        near("row lanes: container height", a.get("g")->border.h, 90);
        Doc b(BODY0 "<div id=g style=\"display:grid-lanes;grid-template-rows:auto 40px;row-gap:5px;column-gap:3px;fit-tolerance:0px\">"
                    "<div style=\"width:10px;height:15px\"></div><div id=b style=\"width:10px;height:25px\"></div>"
                    "<div id=c style=\"width:10px;height:5px;align-self:end\"></div></div></body>");
        near("row lanes: an auto lane fits the tallest item that could land in it", b.get("b")->border.y, 30);
        near("row lanes: align-self in the lane", b.get("c")->border.y, 20);
        near("row lanes: column-gap between items", b.get("c")->border.x, 13);
        near("row lanes: height", b.get("g")->border.h, 70);
    }
    {   /* block-level ::before / ::after, and inline ones next to block children */
        Doc d(BODY0 "<div id=d>text</div><div id=c><div style=\"float:left;width:10px;height:50px\"></div></div>"
                    "<div id=e><p id=ep style=\"margin:0\">x</p></div><div id=f>y</div><span id=g style=\"display:inline-block\">ab</span></body>", 800,
              "#d::before { content: 'AB'; display: block; height: 30px; padding: 5px } #d::after { content: ''; display: block; height: 7px }"
              "#c::after { content: ''; display: block; clear: both }"
              "#e::before { content: 'hi' } #e::after { content: 'yo'; color: red }"
              "#f::before { content: counter(x) ' ' ; display: block } #f { counter-reset: x 3 }"
              "#g::before { content: 'WWWWWWWWWW'; display: block }");
        LayoutBox *db = d.get("d");
        if (!db || db->children.size() != 3) { fail++; std::printf("FAIL block ::before: %zu children\n", db ? db->children.size() : 0); }
        else {
            near("block ::before height", db->children[0]->border.h, 40);
            if (db->children[0]->lines.empty() || db->children[0]->lines[0].runs.empty() || db->children[0]->lines[0].runs[0].text != "AB") { fail++; std::printf("FAIL block ::before text\n"); }
            near("text below the ::before box", db->children[1]->border.y, db->border.y + 40);
            near("block ::after below the text", db->children[2]->border.y, db->border.y + 40 + 19.2);
            near("box height with both", db->border.h, 40 + 19.2 + 7);
            if (db->children[0]->node) { fail++; std::printf("FAIL pseudo box has the element's node\n"); }
        }
        near("clearfix ::after contains the float", d.get("c")->border.h, 50);
        near("inline ::before before a block child", d.get("ep")->border.y, d.get("e")->border.y + 19.2);
        near("inline ::after after a block child", d.get("e")->border.h, 3 * 19.2);
        LayoutBox *fb = d.get("f");
        if (fb && !fb->children.empty() && !fb->children[0]->lines.empty() && !fb->children[0]->lines[0].runs.empty())
            check("counter in a block ::before", fb->children[0]->lines[0].runs[0].text.rfind("3", 0) == 0);
        else { fail++; std::printf("FAIL counter in a block ::before: no text\n"); }
        near("shrink-to-fit counts a block ::before", d.get("g")->border.w, 80);
    }
    {   /* ::marker: content (strings, counter(list-item) with start / reversed / value, none) and its own style */
        Doc d(BODY0 "<ul><li id=a>x</li></ul><ol start=3><li id=b>y</li><li id=c>z</li></ol><ol reversed=reversed><li id=r1>p</li><li id=r2>q</li></ol>"
                    "<ul class=n><li id=n>w</li></ul><ul class=i><li id=i>v</li></ul></body>", 800,
              "ul li::marker { content: '> '; color: rgb(200, 0, 0) } ol li::marker { content: '(' counter(list-item) ') ' }"
              "ul.n li::marker { content: none } ul.i { list-style-position: inside } ul.i li::marker { content: '* ' }");
        auto mk = [&](const char *id) { LayoutBox *b = d.get(id); return b ? b->marker.text : std::string("<no box>"); };
        check("::marker string", mk("a") == "> ");
        check("::marker style", d.get("a")->marker.style && serialize(d.get("a")->marker.style->get(PropertyId::Color)) == "rgb(200, 0, 0)");
        check("::marker counter(list-item) with start", mk("b") == "(3) ");
        check("::marker next item", mk("c") == "(4) ");
        check("::marker reversed list", mk("r1") == "(2) " && mk("r2") == "(1) ");
        check("::marker content: none", !d.get("n")->has_marker);
        LayoutBox *ib = d.get("i");
        check("inside ::marker content", ib && !ib->lines.empty() && !ib->lines[0].runs.empty() && ib->lines[0].runs[0].text.rfind("* ", 0) == 0);
        Doc e(BODY0 "<ul><li id=a>x</li></ul><ol type=a><li id=b>y</li></ol></body>");
        check("no ::marker rule: list-style-type", e.get("a")->marker.text.find("\xE2\x80\xA2") != std::string::npos);
    }
    {   /* soft hyphens and CJK line breaking (the fake font is 8px per byte: a CJK character is 24px) */
        auto line_text = [](const LineBox &l) { std::string t; for (const TextRun &r : l.runs) t += r.text; return t; };
        Doc d(BODY0 "<div id=a style=\"width:80px\">aaaa\xC2\xAD" "bbbbbbbb</div><div id=b style=\"width:80px;hyphens:none\">aaaa\xC2\xAD" "bbbbbbbb</div>"
                    "<div id=c>aa\xC2\xAD" "bb</div>"
                    "<div id=j style=\"width:100px\">\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x81\xAE\xE6\x96\x87\xE7\xAB\xA0\xE3\x81\xA7\xE3\x81\x99</div>"
                    "<div id=k style=\"width:72px\">\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x80\x82</div>"
                    "<div id=l style=\"width:72px;word-break:keep-all\">\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x80\x82</div></body>");
        LayoutBox *a = d.get("a"), *b = d.get("b"), *c = d.get("c"), *j = d.get("j"), *k = d.get("k"), *l = d.get("l");
        check("soft hyphen: two lines", a->lines.size() == 2);
        if (a->lines.size() == 2) {
            check("soft hyphen: the hyphen shows at the break", line_text(a->lines[0]) == "aaaa-");
            check("soft hyphen: the rest", line_text(a->lines[1]) == "bbbbbbbb");
        }
        check("hyphens: none: no break there", b->lines.size() == 1 && line_text(b->lines[0]) == "aaaabbbbbbbb");
        check("an unused soft hyphen is invisible", c->lines.size() == 1 && line_text(c->lines[0]) == "aabb");
        check("CJK: breaks between characters", j->lines.size() == 2);
        check("kinsoku: a full stop does not start a line", k->lines.size() == 2 && k->lines.back().runs.size() >= 1 &&
                                                              line_text(k->lines.back()) == "\xE8\xAA\x9E\xE3\x80\x82");
        check("word-break: keep-all", l->lines.size() == 1);
    }
    {   /* grid: baseline-aligned items in a row make it tall enough to hold them */
        Doc d(BODY0 "<div id=g style=\"display:grid;grid-template-columns:100px 100px;align-items:baseline\">"
                    "<div id=a style=\"padding-top:30px\">a</div><div id=b style=\"padding-bottom:40px\">b</div></div></body>");
        near("grid baseline row grows", d.get("g")->border.h, 44.4 + 44.8);
        near("grid baseline: shifted item", d.get("b")->border.y, 30);
    }
    {   /* inline-block ::before: an atom on the line, sized by its width or its text */
        Doc d(BODY0 "<div id=x>cd</div><div id=y>ef</div></body>", 800,
              "#x::before { content: 'ab'; display: inline-block; width: 40px; height: 20px }"
              "#y::before { content: 'abc'; display: inline-block; padding: 0 5px }");
        LayoutBox *x = d.get("x"), *y = d.get("y");
        check("inline-block pseudo: an atom", !x->lines.empty() && x->lines[0].atoms.size() == 1);
        if (!x->lines.empty() && x->lines[0].atoms.size() == 1) {
            near("inline-block pseudo width", x->lines[0].atoms[0]->border.w, 40);
            near("inline-block pseudo height", x->lines[0].atoms[0]->border.h, 20);
            near("text after it", x->lines[0].runs.back().x, 40);
        }
        if (!y->lines.empty() && y->lines[0].atoms.size() == 1) {
            near("inline-block pseudo shrinks to its text", y->lines[0].atoms[0]->border.w, 34);
            check("its text inside", !y->lines[0].atoms[0]->lines.empty() && y->lines[0].atoms[0]->lines[0].runs[0].text == "abc");
        } else { fail++; std::printf("FAIL inline-block pseudo (shrink): no atom\n"); }
    }
    {   /* text-align: justify spreads the free space over the gaps; the last line follows text-align-last */
        Doc d(BODY0 "<p id=a style=\"margin:0;width:100px;text-align:justify\">aa bb cc dd ee ff</p>"
                    "<p id=b style=\"margin:0;width:100px;text-align:justify;text-align-last:center\">aa bb cc dd ee ff</p>"
                    "<p id=c style=\"margin:0;width:100px;text-align:justify\">aa bb<br>cc dd ee ff gg</p></body>");
        LayoutBox *a = d.get("a"), *b = d.get("b"), *c = d.get("c");
        if (a->lines.size() != 2 || a->lines[0].runs.size() != 4) { fail++; std::printf("FAIL justify: %zu lines\n", a->lines.size()); }
        else {
            near("justify: second word", a->lines[0].runs[1].x, 28);
            near("justify: last word ends at the edge", a->lines[0].runs[3].x + a->lines[0].runs[3].width, 100);
            near("justify: last line starts at the start", a->lines[1].runs[0].x, 0);
        }
        if (b->lines.size() == 2) near("text-align-last: center", b->lines[1].runs[0].x, 30);
        if (c->lines.size() >= 2) near("a line before a forced break is not justified", c->lines[0].runs[0].x + c->lines[0].runs[0].width, 40);
    }
    {   /* text-overflow, line clamping, tab-size (the fake font: 8px per byte, so the 3-byte ellipsis is 24px) */
        auto texts = [](const LineBox &l) { std::string t; for (const TextRun &r : l.runs) t += r.text + "|"; return t; };
        Doc d(BODY0 "<div id=e style=\"width:50px;overflow:hidden;white-space:nowrap;text-overflow:ellipsis\">aaaa bbbb</div>"
                    "<div id=v style=\"width:50px;white-space:nowrap;text-overflow:ellipsis\">aaaa bbbb</div>"
                    "<div id=s style=\"width:50px;overflow:hidden;white-space:nowrap;text-overflow:'>'\">aaaa bbbb</div>"
                    "<div id=c style=\"width:40px;line-clamp:2\">aa bb cc dd ee</div>"
                    "<div id=w style=\"width:40px;display:-webkit-box;-webkit-box-orient:vertical;-webkit-line-clamp:1\">aa bb cc dd</div>"
                    "<div id=t style=\"white-space:pre;tab-size:2\">a\tb</div><div id=u style=\"white-space:pre;tab-size:20px\">a\tb</div></body>");
        check("ellipsis at the edge", texts(d.get("e")->lines[0]) == "aaa|\xE2\x80\xA6|");
        check("no ellipsis without clipping", texts(d.get("v")->lines[0]) == "aaaa bbbb|");
        check("a string as the overflow mark", texts(d.get("s")->lines[0]) == "aaaa |>|");
        LayoutBox *c = d.get("c");
        check("line-clamp: two lines", c->lines.size() == 2);
        near("line-clamp: box height", c->border.h, 2 * 19.2);
        if (c->lines.size() == 2) check("line-clamp: the last line ends in an ellipsis", texts(c->lines[1]) == "cc|\xE2\x80\xA6|");
        check("-webkit-line-clamp", d.get("w")->lines.size() == 1);
        near("tab-size: spaces", d.get("t")->lines[0].runs[0].width, 8 + 2 * 8 + 8);
        near("tab-size: a length", d.get("u")->lines[0].runs[0].width, 8 + 20 + 8);
    }
    {   /* column-fill: balance (default) with a height balances; auto fills the first column first */
        auto cols = [](const char *fill) {
            return std::string(BODY0 "<div style=\"columns:2;column-gap:0;width:200px;height:200px;column-fill:") + fill +
                   "\"><div style=\"height:30px\"></div><div style=\"height:30px\"></div><div id=c style=\"height:30px\"></div><div style=\"height:30px\"></div></div></body>";
        };
        Doc b(cols("balance"));
        near("column-fill: balance with a height", b.get("c")->border.x, 100);
        Doc a(cols("auto"));
        near("column-fill: auto fills in order", a.get("c")->border.x, 0);
    }
    {   /* bidi: explicit embeddings, overrides and isolates (UAX #9 X1-X10) */
        using B = BidiClass;
        auto lv = [](std::vector<B> c, uint8_t base) { std::string s; for (uint8_t l : bidi_levels(c, base)) s += char('0' + l); return s; };
        check("isolate: inner text one level up", lv({ B::L, B::RLI, B::L, B::PDI, B::L }, 0) == "00200");
        check("embedding", lv({ B::L, B::RLE, B::L, B::PDF }, 0) == "0022");
        check("override", lv({ B::RLO, B::L, B::L, B::PDF }, 0) == "0111");
        check("first-strong isolate", lv({ B::FSI, B::R, B::PDI }, 0) == "010");
        {   /* N0: a bracket pair around right-to-left text after right-to-left text is right-to-left */
            std::vector<B> c { B::R, B::ON, B::R, B::ON, B::L };
            std::vector<uint32_t> cp { 0x5D0, '(', 0x5D1, ')', 'a' };
            std::string with, without;
            for (uint8_t l : bidi_levels(c, 0, &cp)) with += char('0' + l);
            for (uint8_t l : bidi_levels(c, 0)) without += char('0' + l);
            check("N0 bracket pair", with == "11110");
            check("without code points: N1 only", without == "11100");
            std::vector<uint32_t> cq { 0x5D0, '[', 0x5D1, ']', 'a' };
            std::string sq;
            for (uint8_t l : bidi_levels(c, 0, &cq)) sq += char('0' + l);
            check("N0 square brackets", sq == "11110");
        }
        check("an isolate does not affect neutrals outside it", lv({ B::R, B::WS, B::LRI, B::L, B::PDI, B::WS, B::R }, 1) == "1112111");
        auto visual = [](const LineBox &l) {
            std::vector<const TextRun *> r;
            for (const TextRun &t : l.runs) r.push_back(&t);
            std::sort(r.begin(), r.end(), [](const TextRun *a, const TextRun *b) { return a->x < b->x; });
            std::string s;
            for (const TextRun *t : r) { std::string x = t->text; while (!x.empty() && x.back() == ' ') x.pop_back(); while (!x.empty() && x.front() == ' ') x.erase(0, 1); if (!x.empty()) s += x + "|"; }
            return s;
        };
        Doc d(BODY0 "<p id=a style=\"margin:0\">abc\xD7\x90\xD7\x91</p>"
                    "<p id=b style=\"margin:0\">abc <span style=\"unicode-bidi:isolate;direction:rtl\">\xD7\x90 \xD7\x91</span> jkl</p>"
                    "<p id=e style=\"margin:0\">abc <span style=\"unicode-bidi:isolate;direction:rtl\">def ghi</span> jkl</p>"
                    "<p id=c style=\"margin:0\"><span style=\"unicode-bidi:bidi-override;direction:rtl\">abc</span></p></body>");
        LayoutBox *a = d.get("a");
        check("a word with a direction change splits", a->lines[0].runs.size() == 2 && a->lines[0].runs[1].rtl && a->lines[0].runs[1].text == "\xD7\x90\xD7\x91");
        check("an rtl isolate reverses its words", visual(d.get("b")->lines[0]) == "abc|\xD7\x91|\xD7\x90|jkl|");
        check("ltr words in an rtl isolate keep their order", visual(d.get("e")->lines[0]) == "abc|def ghi|jkl|");
        LayoutBox *c = d.get("c");
        check("bidi-override: right to left", !c->lines.empty() && !c->lines[0].runs.empty() && c->lines[0].runs[0].rtl);
    }
    {   /* UAX #14 line break opportunities: a string of '|' (allowed) and '.' (none) between the code points */
        auto ops = [](std::vector<uint32_t> cps, LineBreakOptions o = {}) {
            std::vector<BreakKind> out;
            line_break_opportunities(cps, o, out);
            std::string s;
            for (size_t i = 1; i < out.size(); i++) s += out[i] == BreakKind::None ? '.' : '|';
            return s;
        };
        auto u = [](const char *a) { std::vector<uint32_t> v; for (const char *p = a; *p; p++) v.push_back(uint32_t((unsigned char)*p)); return v; };
        check("after a hyphen", ops(u("foo-bar")) == "...|..");
        check("prefix and number", ops(u("$100")) == "...");
        check("number and suffix", ops(u("100%")) == "...");
        check("brackets", ops(u("(abc)")) == "....");
        check("ideographs", ops({ 0x65E5, 0x672C, 0x8A9E }) == "||");
        check("no break before a closing mark", ops({ 0x65E5, 0x3002 }) == ".");
        check("zero width space", ops({ 'a', 'b', 0x200B, 'c' }) == "..|");
        check("word joiner", ops({ 'a', 0x2060, 'b' }) == "..");
        check("em dash", ops({ 'a', 0x2014, 'b' }) == "||");
        check("decimal number", ops(u("3.14")) == "...");
        check("url-ish slash", ops(u("a/b")) == ".|");
        LineBreakOptions strict;
        strict.strictness = LineBreakOptions::Strictness::Strict;
        check("line-break: normal breaks before small kana", ops({ 0x65E5, 0x3041 }) == "|");
        check("line-break: strict does not", ops({ 0x65E5, 0x3041 }, strict) == ".");
        LineBreakOptions all;
        all.words = LineBreakOptions::Words::BreakAll;
        check("word-break: break-all", ops(u("abc"), all) == "||");
        LineBreakOptions any;
        any.strictness = LineBreakOptions::Strictness::Anywhere;
        check("line-break: anywhere", ops(u("a.b"), any) == "||");
        Doc d(BODY0 "<div id=h style=\"width:40px\">foo-bar</div></body>");
        auto line_text = [](const LineBox &l) { std::string t; for (const TextRun &r : l.runs) t += r.text; return t; };
        LayoutBox *h = d.get("h");
        check("a line breaks after a hyphen", h->lines.size() == 2 && line_text(h->lines[0]) == "foo-" && line_text(h->lines[1]) == "bar");
    }
    {   /* a spanner nested in a section of the multi-column box: the section is cut around it */
        Doc d(BODY0 "<div style=\"columns:2;column-gap:0;width:200px\"><section>"
                    "<div id=p1 style=\"height:40px\"></div><div id=p2 style=\"height:40px\"></div>"
                    "<h2 id=h style=\"column-span:all;height:20px;margin:0\"></h2>"
                    "<div id=p3 style=\"height:40px\"></div></section></div></body>");
        near("nested spanner: before it, balanced columns", d.get("p2")->border.x, 100);
        near("nested spanner: across all columns", d.get("h")->border.w, 200);
        near("nested spanner: below the first set", d.get("h")->border.y, 40);
        near("nested spanner: content after it", d.get("p3")->border.y, 60);
        near("nested spanner: after it, at the start", d.get("p3")->border.x, 0);
        Doc e(BODY0 "<div style=\"columns:2;column-gap:0;width:200px\"><section style=\"overflow:hidden\">"
                    "<div style=\"height:40px\"></div><h2 id=h style=\"column-span:all;height:20px;margin:0\"></h2></section></div></body>");
        near("a spanner inside its own formatting context does not span", e.get("h")->border.w, 100);
    }
    {   /* shape-outside: <image>: lines wrap around the opaque part of the image's alpha channel (a triangle,
           10 px wide on the first row and 1 px on the last, stretched over a 100px float) */
        struct Host : Dom {
            bool image_alpha(std::string_view url, int &w, int &h, std::vector<uint8_t> &a) const override
            {
                if (url != "tri.png") return false;
                w = h = 10;
                a.assign(100, 0);
                for (int y = 0; y < 10; y++)
                    for (int x = 0; x < 10 - y; x++) a[size_t(y * 10 + x)] = 255;
                return true;
            }
        };
        Node root;
        root.tag = "html";
        size_t pos = 0;
        parse_html(root, BODY0 "<div id=f style=\"float:left;width:100px;height:100px;shape-outside:url(tri.png)\"></div>"
                                "<p id=t style=\"margin:0\">aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa"
                                " aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa aa</p></body>", pos);
        Host host;
        StyleEngine st(host);
        st.update(&root);
        auto box = layout_document(host, st, &root, 300, 600);
        const LayoutBox *t = nullptr;
        std::function<void(const LayoutBox &)> find = [&](const LayoutBox &b) {
            if (b.node && Dom::n(b.node)->attrs.count("id") && Dom::n(b.node)->attrs.at("id") == "t") t = &b;
            for (auto &c : b.children) find(*c);
        };
        find(*box);
        if (!t || t->lines.size() < 4) { fail++; std::printf("FAIL image shape: lines\n"); }
        else {
            near("image shape: the wide top", t->lines[0].rect.x, 100);
            near("image shape: narrower further down", t->lines[3].rect.x, 50);
        }
    }
    {   /* dictionary word breaking (Thai, Khmer, Myanmar) and hyphens: auto (Liang patterns) */
        auto seg = [](std::vector<uint32_t> v) {
            std::vector<BreakKind> out;
            line_break_opportunities(v, {}, out);
            std::string s;
            for (size_t i = 1; i < out.size(); i++) s += out[i] == BreakKind::None ? '.' : '|';
            return s;
        };
        /* สวัสดี|ครับ */
        check("Thai words", seg({ 0xE2A, 0xE27, 0xE31, 0xE2A, 0xE14, 0xE35, 0xE04, 0xE23, 0xE31, 0xE1A }) == ".....|...");
        /* မင်္ဂလာ|ပါ */
        check("Myanmar words", seg({ 0x1019, 0x1004, 0x103A, 0x1039, 0x1002, 0x101C, 0x102C, 0x1015, 0x102B }) == "......|.");
        auto hy = [](const char32_t *w, const char *lang) {
            std::u32string word(w);
            std::string r;
            std::vector<size_t> at = hyphenation_points(word, lang);
            for (size_t i = 0; i < word.size(); i++) {
                if (std::find(at.begin(), at.end(), i) != at.end()) r += '-';
                r += char(word[i]);
            }
            return r;
        };
        check("hyphenation patterns", hy(U"hyphenation", "en-US") == "hy-phen-ation");
        check("hyphenation exceptions", hy(U"table", "en") == "ta-ble");
        check("no patterns for an unknown language", hy(U"hyphenation", "xx") == "hyphenation");
        add_hyphenation_patterns("zz", "a1b", "");
        check("patterns a host adds", hy(U"aaabbb", "zz") == "aaa-bbb");
        auto line_text = [](const LineBox &l) { std::string t; for (const TextRun &r : l.runs) t += r.text; return t; };
        Doc d(BODY0 "<div lang=en><p id=a style=\"margin:0;width:64px;hyphens:auto\">extraordinary</p>"
                    "<p id=b style=\"margin:0;width:64px;hyphens:manual\">extraordinary</p></div>"
                    "<p id=c style=\"margin:0;width:64px;hyphens:auto\">extraordinary</p></body>");
        LayoutBox *a = d.get("a");
        check("hyphens: auto breaks the word", a->lines.size() >= 2 && line_text(a->lines[0]).back() == '-');
        if (a->lines.size() >= 2) check("hyphens: auto at a pattern point", line_text(a->lines[0]) == "extraor-");
        check("hyphens: manual does not", d.get("b")->lines.size() == 1);
        check("no language, no hyphenation", d.get("c")->lines.size() == 1);
    }
    {   /* @function */
        Doc d(BODY0 "<div id=a></div><div id=b></div><div id=c></div><div id=e></div><div id=f></div><div id=g></div><div id=h></div></body>", 800,
              "@function --double(--x <length>) returns <length> { result: calc(var(--x) * 2); }"
              "@function --pad(--a, --b: 7px) { --sum: calc(var(--a) + var(--b)); result: var(--sum); }"
              "@function --outer(--v) { result: --double(calc(var(--v) + var(--base))); }"
              "div { height: 1px; width: 1px; --base: 5px }"
              "#a { width: --double(20px) } #b { width: --pad(10px) } #c { width: --pad(10px, 1px) }"
              "#e { width: --outer(10px) } #f { width: 50px; width: --double(red) } #g { width: 40px; width: --nope(1px) }"
              "#h { --w: 3px; width: --double(var(--w)) }");
        near("@function: result", d.get("a")->border.w, 40);
        near("@function: default and local", d.get("b")->border.w, 17);
        near("@function: given argument", d.get("c")->border.w, 11);
        near("@function: nested call, caller's custom property", d.get("e")->border.w, 30);
        near("@function: argument of the wrong type", d.get("f")->border.w, 800);
        near("@function: unknown function", d.get("g")->border.w, 800);
        near("@function: var() argument", d.get("h")->border.w, 6);
    }
    {   /* @function: @media and @supports in the body */
        Doc d(BODY0 "<div id=a></div><div id=b></div><div id=c></div></body>", 800,
              "@function --m() { result: 10px; @media (min-width: 100px) { result: 20px } @media (max-width: 100px) { result: 30px } }"
              "@function --n() { --l: 1px; @supports (display: grid) { --l: 4px } @supports (display: nonsense) { --l: 9px } result: calc(var(--l) * 2) }"
              "@function --o() { @media all { result: 5px } result: 6px }"
              "div { height: 1px } #a { width: --m() } #b { width: --n() } #c { width: --o() }");
        near("@function: @media that applies", d.get("a")->border.w, 20);
        near("@function: @supports sets a local", d.get("b")->border.w, 8);
        near("@function: body order", d.get("c")->border.w, 6);
    }
    {   /* widows and orphans at column breaks: five lines over two balanced columns */
        auto cols = [](const char *extra) {
            return std::string(BODY0 "<div style=\"width:200px;column-count:2;column-gap:0\"><p id=p style=\"margin:0;") + extra +
                   "\">aaaa aaaa aaaa aaaa aaaa aaaa aaaa aaaa aaaa aaaa</p></div></body>";
        };
        Doc a(cols(""));
        const LayoutBox *p = a.get("p");
        if (p->lines.size() != 5) { fail++; std::printf("FAIL widows: %zu lines\n", p->lines.size()); }
        else {
            near("widows: default split, third line in column 1", p->lines[2].rect.x, 0);
            near("widows: default split, fourth line in column 2", p->lines[3].rect.x, 100);
        }
        Doc b(cols("widows:3"));
        const LayoutBox *q = b.get("p");
        if (q->lines.size() == 5) {
            near("widows: 3 lines move to column 2", q->lines[2].rect.x, 100);
            near("widows: moved line at the column top", q->lines[2].rect.y, q->lines[0].rect.y);
        }
        Doc c(cols("orphans:4;widows:1"));
        const LayoutBox *r = c.get("p");
        if (r->lines.size() == 5) near("orphans: 4 lines stay in column 1", r->lines[3].rect.x, 0);
    }
    {   /* multi-column with a fixed height: a line taller than the columns breaks inside its inline-block */
        Doc d(BODY0 "<div style=\"columns:2;column-gap:0;width:200px;height:58px;column-fill:auto\"><p style=\"margin:0\">"
                    "<span style=\"display:inline-block;width:40px\">aaaa aaaa aaaa aaaa aaaa</span></p></div></body>");
        LayoutBox *ib = nullptr;
        std::function<void(LayoutBox &)> walk = [&](LayoutBox &b) {
            for (auto &l : b.lines) for (LayoutBox *a : l.atoms) ib = a;
            for (auto &c : b.children) walk(*c);
        };
        walk(*d.box);
        if (!ib || ib->lines.size() != 5) { fail++; std::printf("FAIL multicol inline-block split: lines\n"); }
        else {
            near("multicol inline-block split: line 3 in column 1", ib->lines[2].rect.x, 0);
            near("multicol inline-block split: line 4 in column 2", ib->lines[3].rect.x, 100);
            near("multicol inline-block split: at the column top", ib->lines[3].rect.y, ib->lines[0].rect.y);
        }
    }
    {   /* LayoutScrollSource: scroll ranges and subject boxes from a layout */
        Doc d(BODY0 "<div id=s style=\"height:200px;overflow:auto;border:5px solid\"><div style=\"height:600px\"></div>"
                    "<div id=v style=\"height:100px\"></div><div style=\"height:500px\"></div></div><div style=\"height:2000px\"></div></body>");
        LayoutScrollSource src(*d.box, 800, 600);
        ScrollerGeometry g;
        const LayoutBox *s = d.get("s");
        if (!src.scroller(s->node, g)) { fail++; std::printf("FAIL scroll source: #s is not a scroller\n"); }
        else {
            near("scroll source: client height", g.client_h, 200);
            near("scroll source: scroll range", g.max_y, 1000);
            src.scroll_to(s->node, 0, 5000);
            src.scroller(s->node, g);
            near("scroll source: offset clamps", g.scroll_y, 1000);
        }
        TimelineBox tb;
        if (!src.box_in(d.get("v")->node, s->node, tb)) { fail++; std::printf("FAIL scroll source: no subject box\n"); }
        else near("scroll source: subject in scroller content", tb.y, 600);
        ElementHandle root = d.box->node ? d.box->node : nullptr;
        for (const LayoutBox *b = d.box.get(); !root && b && !b->children.empty(); b = b->children.front().get()) root = b->children.front()->node;
        if (root && src.scroller(root, g)) near("scroll source: the root scrolls the viewport", g.max_y, 200 + 10 + 2000 - 600);
    }
    std::printf("layout: %d failed\n", fail);
    return fail ? 1 : 0;
}
