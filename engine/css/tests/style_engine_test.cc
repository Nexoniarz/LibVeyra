/* The whole pipeline on a real tree: UA sheet, author sheets, inline style, pseudo-elements,
   media changes, and a timing of a large document. */
#include "../src/style/style_engine.h"

#include <chrono>
#include <cstdio>
#include <map>

using namespace veyra::css;

namespace {

struct Node {
    std::string tag, id;
    std::vector<std::string> classes;
    std::map<std::string, std::string> attrs;
    uint32_t states = 0;
    Node *parent = nullptr;
    std::vector<std::unique_ptr<Node>> kids;
    size_t index = 0;
    Node *add(std::string t, std::string i = "", std::vector<std::string> c = {})
    {
        kids.push_back(std::make_unique<Node>());
        Node *n = kids.back().get();
        n->tag = t; n->id = i; n->classes = c; n->parent = this; n->index = kids.size() - 1;
        return n;
    }
};

struct Dom : MatchDom {
    static const Node *n(ElementHandle e) { return static_cast<const Node *>(e); }
    ElementHandle parent(ElementHandle e) const override { return n(e)->parent; }
    ElementHandle previous_sibling(ElementHandle e) const override
    {
        const Node *x = n(e);
        return x->parent && x->index > 0 ? x->parent->kids[x->index - 1].get() : nullptr;
    }
    ElementHandle next_sibling(ElementHandle e) const override
    {
        const Node *x = n(e);
        return x->parent && x->index + 1 < x->parent->kids.size() ? x->parent->kids[x->index + 1].get() : nullptr;
    }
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
    bool has_content(ElementHandle e) const override { return !n(e)->kids.empty(); }
    uint32_t states(ElementHandle e) const override { return n(e)->states; }
};

int fail = 0;

void expect(const char *what, const std::string &got, const std::string &want)
{
    if (got != want) { fail++; std::printf("FAIL %s: got '%s' want '%s'\n", what, got.c_str(), want.c_str()); }
}

std::string get(const StyleEngine &e, const Node *n, PropertyId id)
{
    const ComputedStyle *s = e.style(n);
    return s ? serialize(s->get(id)) : "(unstyled)";
}

std::unique_ptr<StyleSheet> parse(const char *css)
{
    ParseOptions o;
    o.check = check_declaration;
    return parse_stylesheet(css, o);
}

} // namespace

int main()
{
    Node html;
    html.tag = "html";
    Node *head = html.add("head");
    head->add("style");
    Node *body = html.add("body");
    Node *h1 = body->add("h1", "title");
    Node *p = body->add("p", "p1", { "intro" });
    Node *a = p->add("a", "link");
    a->attrs["href"] = "/x";
    a->states = kStateLink;
    Node *ul = body->add("ul");
    Node *li = ul->add("li", "li1");
    Node *inl = body->add("div", "inl");
    inl->attrs["style"] = "width: 4em; color: red !important";
    Dom dom;

    StyleEngine eng(dom);
    auto author = parse("p::before{content:'>'; color:blue} .intro{color:green; font-size:18px} #inl{color:black; height:2em} @media (max-width: 600px){ h1{font-size:10px} } li::marker{color:red} p::first-line{color:rgb(1,2,3)} .intro::selection{color:rgb(4,5,6)}");
    eng.set_sheets({ { author.get(), CascadeOrigin::Author } });
    eng.update(&html);

    expect("body margin (UA)", get(eng, body, PropertyId::MarginTop), "8px");
    expect("h1 size (UA)", get(eng, h1, PropertyId::FontSize), "32px");
    expect("h1 weight", get(eng, h1, PropertyId::FontWeight), "700");
    expect("h1 margin 0.67em", get(eng, h1, PropertyId::MarginTop), "21.44px");
    expect("p margin 1em", get(eng, p, PropertyId::MarginTop), "18px");
    expect("display block", get(eng, p, PropertyId::Display), "block");
    expect("head none", get(eng, head, PropertyId::Display), "none");
    expect("li list-item", get(eng, li, PropertyId::Display), "list-item");
    expect("ul disc", get(eng, ul, PropertyId::ListStyleType), "disc");
    expect("author color", get(eng, p, PropertyId::Color), "rgb(0, 128, 0)");
    expect("link color inherits? no: UA a:link", get(eng, a, PropertyId::Color), "rgb(0, 0, 238)");
    expect("link underline", get(eng, a, PropertyId::TextDecorationLine), "underline");
    expect("link font inherited", get(eng, a, PropertyId::FontSize), "18px");
    expect("inline style em", get(eng, inl, PropertyId::Width), "64px");
    expect("inline !important beats #id", get(eng, inl, PropertyId::Color), "rgb(255, 0, 0)");
    expect("id rule em", get(eng, inl, PropertyId::Height), "32px");

    const ElementStyle *ps = eng.get(p);
    if (!ps || !ps->pseudo_style(StyledPseudo::Before)) { fail++; std::printf("FAIL ::before style missing\n"); }
    else {
        expect("::before color", serialize(ps->pseudo_style(StyledPseudo::Before)->get(PropertyId::Color)), "rgb(0, 0, 255)");
        expect("::before content", serialize(ps->pseudo_style(StyledPseudo::Before)->get(PropertyId::Content)), "\">\"");
        expect("::before inherits font-size", serialize(ps->pseudo_style(StyledPseudo::Before)->get(PropertyId::FontSize)), "18px");
        if (ps->pseudo_style(StyledPseudo::After)) { fail++; std::printf("FAIL ::after should not exist\n"); }
    }
    const ElementStyle *ls = eng.get(li);
    if (!ls || !ls->pseudo_style(StyledPseudo::Marker)) { fail++; std::printf("FAIL ::marker style missing\n"); }
    /* pseudo-elements layout does not read are resolved when asked for */
    if (ps) {
        const ComputedStyle *fl = ps->pseudo_style(StyledPseudo::FirstLine), *sel = ps->pseudo_style(StyledPseudo::Selection);
        if (!fl || !sel) { fail++; std::printf("FAIL lazy pseudo styles missing\n"); }
        else {
            expect("lazy ::first-line", serialize(fl->get(PropertyId::Color)), "rgb(1, 2, 3)");
            expect("lazy ::first-line inherits", serialize(fl->get(PropertyId::FontSize)), "18px");
            expect("lazy ::selection author rule", serialize(sel->get(PropertyId::Color)), "rgb(4, 5, 6)");
            if (ps->pseudo_style(StyledPseudo::FirstLine) != fl) { fail++; std::printf("FAIL lazy pseudo resolved twice\n"); }
        }
        const ElementStyle *hs = eng.get(h1);
        if (hs && hs->pseudo_style(StyledPseudo::FirstLine)) { fail++; std::printf("FAIL ::first-line on h1 has no rule\n"); }
        if (hs && !hs->pseudo_style(StyledPseudo::Selection)) { fail++; std::printf("FAIL UA ::selection missing\n"); }
    }

    /* a narrow viewport re-evaluates @media */
    {
        StyleConfig cfg;
        cfg.media.width = 500;
        cfg.compute.viewport_width = 500;
        eng.set_config(cfg);
        eng.update(&html);
        expect("@media after resize", get(eng, h1, PropertyId::FontSize), "10px");
        expect("vw follows", get(eng, body, PropertyId::MarginTop), "8px");
    }
    eng.update(&html);
    if (eng.style(head->kids[0].get()) == nullptr) { fail++; std::printf("FAIL unstyled <style>\n"); }

    /* a large document: 20,000 elements under 500 sections */
    {
        Node big;
        big.tag = "html";
        Node *b = big.add("body");
        for (int i = 0; i < 500; i++) {
            Node *sec = b->add("div", "", { "section", "s" + std::to_string(i % 10) });
            for (int j = 0; j < 40; j++) {
                Node *x = sec->add(j % 5 == 0 ? "p" : "span", "", { "c" + std::to_string(j % 7) });
                x->attrs["data-k"] = "v";
            }
        }
        std::string css;
        for (int i = 0; i < 300; i++)
            css += ".c" + std::to_string(i % 7) + " .x" + std::to_string(i) + ", div.s" + std::to_string(i % 10) +
                   " > span.c" + std::to_string(i % 7) + "{color:#" + std::to_string(100 + i) + "; margin:" + std::to_string(i % 5) + "px}\n";
        css += "p{padding:.5em 1em} span{font-weight:600} .section{display:flex; gap:4px} div > .c3{opacity:.5}\n";
        auto sheet = parse(css.c_str());
        StyleEngine e2(dom);
        e2.set_sheets({ { sheet.get(), CascadeOrigin::Author } });
        auto t0 = std::chrono::steady_clock::now();
        e2.update(&big);
        auto t1 = std::chrono::steady_clock::now();
        double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        size_t n = e2.styled_count();
        std::printf("styled %zu elements with %zu rules in %.1f ms (%.2f us/element, %zu shared)\n", n, e2.rules().size(), ms,
                    ms * 1000 / double(n), e2.shared_count());
        expect("big count", std::to_string(n), "20502");
    }
    std::printf("style engine: %d failed\n", fail);
    return fail ? 1 : 0;
}
