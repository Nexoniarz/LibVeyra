/* Block and inline layout, on small documents written as HTML. The font is fake: every
   character is half the font size wide, so 16px text is 8px per character and a normal
   line is 19.2px tall (ascent 0.9em + descent 0.3em). */
#include "../src/layout/layout.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>

using namespace veyra::css;

namespace {

struct Node {
    std::string tag, text;
    bool is_text = false;
    std::map<std::string, std::string> attrs;
    Node *parent = nullptr;
    std::vector<std::unique_ptr<Node>> kids;
    size_t index = 0;
};

Node *add(Node &p, std::unique_ptr<Node> n)
{
    n->parent = &p;
    n->index = p.kids.size();
    p.kids.push_back(std::move(n));
    return p.kids.back().get();
}

/* <tag attr=value attr="value">text</tag>, <br>, no entities */
void parse_html(Node &parent, const std::string &s, size_t &i)
{
    while (i < s.size()) {
        if (s[i] == '<') {
            if (s[i + 1] == '/') { i = s.find('>', i) + 1; return; }
            size_t e = i + 1;
            while (e < s.size() && s[e] != ' ' && s[e] != '>' && s[e] != '/') e++;
            auto n = std::make_unique<Node>();
            n->tag = s.substr(i + 1, e - i - 1);
            i = e;
            while (i < s.size() && s[i] != '>') {
                while (s[i] == ' ') i++;
                if (s[i] == '>') break;
                size_t eq = s.find('=', i);
                std::string name = s.substr(i, eq - i);
                i = eq + 1;
                std::string val;
                if (s[i] == '"') { size_t q = s.find('"', i + 1); val = s.substr(i + 1, q - i - 1); i = q + 1; }
                else { size_t q = i; while (q < s.size() && s[q] != ' ' && s[q] != '>') q++; val = s.substr(i, q - i); i = q; }
                n->attrs[name] = val;
            }
            i++;
            Node *np = add(parent, std::move(n));
            if (np->tag != "br") parse_html(*np, s, i);
        } else {
            size_t e = s.find('<', i);
            if (e == std::string::npos) e = s.size();
            auto t = std::make_unique<Node>();
            t->is_text = true;
            t->text = s.substr(i, e - i);
            add(parent, std::move(t));
            i = e;
        }
    }
}

struct Dom : LayoutHost {
    static const Node *n(ElementHandle h) { return static_cast<const Node *>(h); }
    ElementHandle parent(ElementHandle h) const override { return n(h)->parent; }
    ElementHandle sibling(ElementHandle h, int d) const
    {
        const Node *x = n(h);
        if (!x->parent) return nullptr;
        for (long k = long(x->index) + d; k >= 0 && k < long(x->parent->kids.size()); k += d)
            if (!x->parent->kids[k]->is_text) return x->parent->kids[k].get();
        return nullptr;
    }
    ElementHandle previous_sibling(ElementHandle h) const override { return sibling(h, -1); }
    ElementHandle next_sibling(ElementHandle h) const override { return sibling(h, 1); }
    ElementHandle first_child(ElementHandle h) const override
    {
        for (auto &k : n(h)->kids) if (!k->is_text) return k.get();
        return nullptr;
    }
    std::string_view local_name(ElementHandle h) const override { return n(h)->tag; }
    std::string_view id(ElementHandle h) const override
    {
        auto it = n(h)->attrs.find("id");
        return it == n(h)->attrs.end() ? std::string_view() : std::string_view(it->second);
    }
    bool has_class(ElementHandle, std::string_view) const override { return false; }
    void for_each_class(ElementHandle, const std::function<void(std::string_view)> &) const override {}
    bool attribute(ElementHandle h, std::string_view name, std::string_view &v) const override
    {
        auto it = n(h)->attrs.find(std::string(name));
        if (it == n(h)->attrs.end()) return false;
        v = it->second;
        return true;
    }
    bool has_content(ElementHandle h) const override { return !n(h)->kids.empty(); }
    ElementHandle first_node(ElementHandle h) const override { return n(h)->kids.empty() ? nullptr : n(h)->kids[0].get(); }
    ElementHandle next_node(ElementHandle h) const override
    {
        const Node *x = n(h);
        return x->parent && x->index + 1 < x->parent->kids.size() ? x->parent->kids[x->index + 1].get() : nullptr;
    }
    bool is_text(ElementHandle h) const override { return n(h)->is_text; }
    std::string_view text(ElementHandle h) const override { return n(h)->text; }
    double measure_text(std::string_view t, const ComputedStyle &s) const override { return double(t.size()) * s.font_px() * 0.5; }
};

int fail = 0;

struct Doc {
    Node root;
    Dom dom;
    StyleEngine styles;
    std::unique_ptr<LayoutBox> box;
    Doc(const std::string &html, double width = 800, const char *css = nullptr) : styles(dom)
    {
        root.tag = "html";
        size_t i = 0;
        parse_html(root, html, i);
        std::unique_ptr<StyleSheet> sheet;
        if (css) {
            ParseOptions o;
            o.check = check_declaration;
            sheet = parse_stylesheet(css, o);
            styles.set_sheets({ { sheet.get(), CascadeOrigin::Author } });
            kept = std::move(sheet);
        }
        styles.update(&root);
        box = layout_document(dom, styles, &root, width, 600);
    }
    std::unique_ptr<StyleSheet> kept;

    LayoutBox *find(LayoutBox &b, const std::string &id)
    {
        if (b.node && !Dom::n(b.node)->is_text) {
            auto it = Dom::n(b.node)->attrs.find("id");
            if (it != Dom::n(b.node)->attrs.end() && it->second == id) return &b;
        }
        for (auto &c : b.children) if (auto *r = find(*c, id)) return r;
        for (auto &c : b.atoms) if (auto *r = find(*c, id)) return r;
        return nullptr;
    }
    LayoutBox *get(const std::string &id) { return box ? find(*box, id) : nullptr; }
};

void near(const char *what, double got, double want)
{
    if (std::fabs(got - want) > 0.01) { fail++; std::printf("FAIL %s: got %.3f want %.3f\n", what, got, want); }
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
    std::printf("layout: %d failed\n", fail);
    return fail ? 1 : 0;
}
