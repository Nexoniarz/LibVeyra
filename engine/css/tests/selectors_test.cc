/* Selector parsing, specificity, serialization and matching against a toy DOM. */
#include "../src/parser/tokenizer.h"
#include "../src/selectors/match.h"
#include "../src/selectors/parse.h"

#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace veyra::css;

namespace {

struct Node {
    std::string tag, id;
    std::vector<std::string> classes;
    std::map<std::string, std::string> attrs;
    uint32_t states = 0;
    bool text = false;
    Node *parent = nullptr;
    std::vector<std::unique_ptr<Node>> kids;
    Node *add(std::string t, std::string i = "", std::vector<std::string> c = {})
    {
        kids.push_back(std::make_unique<Node>());
        Node *n = kids.back().get();
        n->tag = std::move(t); n->id = std::move(i); n->classes = std::move(c); n->parent = this;
        return n;
    }
    Node *sib(int d) const
    {
        if (!parent) return nullptr;
        for (size_t i = 0; i < parent->kids.size(); i++)
            if (parent->kids[i].get() == this) {
                long j = long(i) + d;
                return j >= 0 && j < long(parent->kids.size()) ? parent->kids[j].get() : nullptr;
            }
        return nullptr;
    }
};

struct Dom : MatchDom {
    static const Node *n(ElementHandle e) { return static_cast<const Node *>(e); }
    ElementHandle parent(ElementHandle e) const override { return n(e)->parent; }
    ElementHandle previous_sibling(ElementHandle e) const override { return n(e)->sib(-1); }
    ElementHandle next_sibling(ElementHandle e) const override { return n(e)->sib(1); }
    ElementHandle first_child(ElementHandle e) const override { return n(e)->kids.empty() ? nullptr : n(e)->kids[0].get(); }
    std::string_view local_name(ElementHandle e) const override { return n(e)->tag; }
    std::string_view id(ElementHandle e) const override { return n(e)->id; }
    bool has_class(ElementHandle e, std::string_view c) const override
    {
        for (auto &x : n(e)->classes) if (x == c) return true;
        return false;
    }
    void for_each_class(ElementHandle e, const std::function<void(std::string_view)> &fn) const override
    {
        for (auto &x : n(e)->classes) fn(x);
    }
    bool attribute(ElementHandle e, std::string_view name, std::string_view &v) const override
    {
        auto it = n(e)->attrs.find(std::string(name));
        if (it == n(e)->attrs.end()) return false;
        v = it->second;
        return true;
    }
    bool has_content(ElementHandle e) const override { return n(e)->text || !n(e)->kids.empty(); }
    uint32_t states(ElementHandle e) const override { return n(e)->states; }
};

int fail = 0;

std::optional<SelectorList> parse(const std::string &src)
{
    Tokenizer tz(src);
    auto toks = tz.all();
    return parse_selector_list(Stream(toks.data(), toks.size()), {});
}

void ser(const char *in, const char *want, const char *spec = nullptr)
{
    auto l = parse(in);
    std::string got = l ? serialize(*l) : "INVALID";
    std::string w = want;
    if (spec && l) {
        char b[32];
        auto sp = l->items[0].specificity;
        std::snprintf(b, sizeof b, " %u,%u,%u", specificity_ids(sp), specificity_classes(sp), specificity_types(sp));
        got += b;
        w += std::string(" ") + spec;
    }
    if (got != w) { fail++; std::printf("FAIL %s: got '%s' want '%s'\n", in, got.c_str(), w.c_str()); }
}

std::vector<const Node *> select(const Node *root, const Dom &dom, const std::string &src)
{
    std::vector<const Node *> out;
    auto l = parse(src);
    if (!l) return out;
    MatchContext ctx { dom };
    std::vector<const Node *> stack { root };
    while (!stack.empty()) {
        const Node *x = stack.back(); stack.pop_back();
        if (matches(*l, x, ctx)) out.push_back(x);
        for (auto it = x->kids.rbegin(); it != x->kids.rend(); ++it) stack.push_back(it->get());
    }
    return out;
}

void sel(const Node *root, const Dom &dom, const char *src, std::vector<std::string> want)
{
    std::vector<std::string> got;
    for (auto *x : select(root, dom, src)) got.push_back(x->id.empty() ? x->tag : x->id);
    if (got != want) {
        fail++;
        std::printf("FAIL select %s:", src);
        for (auto &g : got) std::printf(" %s", g.c_str());
        std::printf("\n");
    }
}

} // namespace

int main()
{
    ser("a", "a", "0,0,1");
    ser("div.foo#bar", "div.foo#bar", "1,1,1");
    ser("ul > li:first-child", "ul > li:first-child", "0,1,2");
    ser("a:not(.b, .c)", "a:not(.b, .c)", "0,1,1");
    ser("p:after", "p::after", "0,0,2");
    ser("li:nth-child(2n+1)", "li:nth-child(odd)");
    ser("li:nth-child(-n+3)", "li:nth-child(-n+3)");
    ser(":where(a, b) c", ":where(a, b) c", "0,0,1");
    ser("a:has(> img)", "a:has(> img)");
    ser("a:has(+ b, c)", "a:has(+ b, c)");
    ser("a,", "INVALID");
    ser("a >", "INVALID");
    ser("a::before b", "INVALID");
    ser("a::before::after", "INVALID");
    ser(":bogus", "INVALID");
    ser("p:is(:bogus, .ok)", "p:is(.ok)");
    ser("[data-x=y i]", "[data-x=\"y\" i]");

    Node root;
    root.tag = "html";
    Node *body = root.add("body");
    Node *ul = body->add("ul", "list", { "menu" });
    Node *a = ul->add("li", "a", { "item" });
    Node *b = ul->add("li", "b", { "item", "sel" });
    Node *c = ul->add("li", "c");
    Node *link = c->add("a", "lnk");
    link->attrs["href"] = "https://x.org/p";
    link->states = kStateHover | kStateLink;
    link->text = true;
    Node *p = body->add("p", "para");
    p->attrs["lang"] = "en-GB";
    Node *img = p->add("img", "im");
    (void)a; (void)b; (void)img;
    Dom dom;

    sel(&root, dom, "li", { "a", "b", "c" });
    sel(&root, dom, "ul > li.item", { "a", "b" });
    sel(&root, dom, "li:first-child", { "a" });
    sel(&root, dom, "li:last-child", { "c" });
    sel(&root, dom, "li:nth-child(2)", { "b" });
    sel(&root, dom, "li:nth-last-child(2)", { "b" });
    sel(&root, dom, "li:nth-child(odd)", { "a", "c" });
    sel(&root, dom, "li:nth-child(n+2)", { "b", "c" });
    sel(&root, dom, "li:nth-child(1 of .sel)", { "b" });
    sel(&root, dom, "li:not(.item)", { "c" });
    sel(&root, dom, ".item + li", { "b", "c" });
    sel(&root, dom, ".item ~ li", { "b", "c" });
    sel(&root, dom, "body li", { "a", "b", "c" });
    sel(&root, dom, "body > li", {});
    sel(&root, dom, "ul:has(> li.sel)", { "list" });
    sel(&root, dom, "ul:has(.nothing)", {});
    sel(&root, dom, "li:has(a[href^=\"https:\"])", { "c" });
    sel(&root, dom, "li:has(+ .sel)", { "a" });
    sel(&root, dom, "a:hover", { "lnk" });
    sel(&root, dom, "a:link:not(:visited)", { "lnk" });
    sel(&root, dom, "[href$=\".org/p\"]", { "lnk" });
    sel(&root, dom, "[href*=\"x.org\"]", { "lnk" });
    sel(&root, dom, "[href|=https]", {});
    sel(&root, dom, ":is(ul, p) > :is(li, img)", { "a", "b", "c", "im" });
    sel(&root, dom, ":root", { "html" });
    sel(&root, dom, ":empty", { "a", "b", "im" });
    sel(&root, dom, "img:only-child", { "im" });
    sel(&root, dom, "li:first-of-type, li:last-of-type", { "a", "c" });
    sel(&root, dom, "p:lang(en)", { "para" });
    sel(&root, dom, "img:lang(en)", { "im" });
    sel(&root, dom, "p:lang(fr)", {});
    sel(&root, dom, "#list li#b", { "b" });
    sel(&root, dom, "p::before", {}); /* a pseudo-element selector matches no element itself */

    /* the pseudo-element is matched when asked for */
    {
        auto l = parse("p::before");
        MatchContext ctx { dom };
        if (!matches(*l, p, ctx, PseudoElement::Before) || matches(*l, body, ctx, PseudoElement::Before)) {
            fail++;
            std::printf("FAIL pseudo-element match\n");
        }
    }
    /* & in a nested rule */
    {
        auto parent = std::make_shared<const SelectorList>(*parse("ul"));
        SelectorParseOptions o;
        o.parent = parent;
        o.nested = true;
        Tokenizer tz("& > li, > li, li.sel, .item");
        auto toks = tz.all();
        auto l = parse_selector_list(Stream(toks.data(), toks.size()), o);
        MatchContext ctx { dom };
        if (!l || l->items.size() != 4 || !matches(*l, a, ctx) || !matches(*l, c, ctx) || matches(*l, link, ctx) ||
            serialize(*l) != "& > li, & > li, & li.sel, & .item") {
            fail++;
            std::printf("FAIL nesting: %s\n", l ? serialize(*l).c_str() : "INVALID");
        }
    }
    std::printf("selectors: %d failed\n", fail);
    return fail ? 1 : 0;
}
