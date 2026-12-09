/* Computed values: var(), inheritance, CSS-wide keywords, units, colors. */
#include "../src/cascade/substitute.h"
#include "../src/compute/computed.h"

#include <cstdio>

using namespace veyra::css;

namespace {

struct Node {
    std::string tag, id;
    std::vector<std::string> classes;
    Node *parent = nullptr;
    std::vector<std::unique_ptr<Node>> kids;
    std::shared_ptr<ComputedStyle> style;
    Node *add(std::string t, std::string i = "", std::vector<std::string> c = {})
    {
        kids.push_back(std::make_unique<Node>());
        Node *n = kids.back().get();
        n->tag = t; n->id = i; n->classes = c; n->parent = this;
        return n;
    }
};

struct Dom : MatchDom {
    static const Node *n(ElementHandle e) { return static_cast<const Node *>(e); }
    ElementHandle parent(ElementHandle e) const override { return n(e)->parent; }
    ElementHandle previous_sibling(ElementHandle) const override { return nullptr; }
    ElementHandle next_sibling(ElementHandle) const override { return nullptr; }
    ElementHandle first_child(ElementHandle) const override { return nullptr; }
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
    bool attribute(ElementHandle, std::string_view, std::string_view &) const override { return false; }
    bool has_content(ElementHandle) const override { return true; }
};

int fail = 0;

void expect(const char *what, const std::string &got, const std::string &want)
{
    if (got != want) { fail++; std::printf("FAIL %s: got '%s' want '%s'\n", what, got.c_str(), want.c_str()); }
}

/* styles the tree top-down; returns the style of the node with the given id */
std::shared_ptr<ComputedStyle> style_of(const char *css, Node &root, const char *id, ComputeContext cx = {})
{
    ParseOptions o;
    o.check = check_declaration;
    auto sheet = parse_stylesheet(css, o);
    RuleSet rs;
    rs.build({ { sheet.get(), CascadeOrigin::Author } });
    Dom dom;
    MatchContext mc { dom };
    std::shared_ptr<ComputedStyle> found;
    std::function<void(Node &, const ComputedStyle *, const ComputedStyle *)> walk = [&](Node &n, const ComputedStyle *p, const ComputedStyle *r) {
        CascadedStyle c;
        cascade(rs, &n, mc, c);
        n.style = compute_style(c, p, r, cx);
        if (n.id == id) found = n.style;
        for (auto &k : n.kids) walk(*k, n.style.get(), r ? r : n.style.get());
    };
    walk(root, nullptr, nullptr);
    return found;
}

std::string get(const ComputedStyle &s, PropertyId id) { return serialize(s.get(id)); }

} // namespace

int main()
{
    /* substitution on its own */
    {
        auto look = [](std::string_view n) -> const std::string * {
            static const std::string a = "10px", b = "red";
            return n == "--a" ? &a : n == "--b" ? &b : nullptr;
        };
        std::string out;
        bool ok = substitute_vars("calc(var(--a) * 2) var(--b) var(--c, blue) var(--d, var(--a))", look, out);
        expect("substitute", ok ? out : "FAILED", "calc(10px * 2) red blue 10px");
        expect("missing var", substitute_vars("var(--zzz)", look, out) ? "ok" : "invalid", "invalid");
        expect("not a var", substitute_vars("xvar(--a) \"var(--a)\"", look, out) ? out : "FAILED", "xvar(--a) \"var(--a)\"");
        std::map<std::string, std::string> raw { { "--x", "var(--y)" }, { "--y", "var(--x)" }, { "--ok", "var(--z) 1" }, { "--z", "2px" } };
        auto r = resolve_custom_properties(raw, nullptr);
        expect("cycle drops both", std::to_string(r.count("--x") + r.count("--y")), "0");
        expect("chain", r["--ok"], "2px 1");
    }

    Node root;
    root.tag = "html";
    Node *body = root.add("body", "b");
    Node *d = body->add("div", "d", { "k" });
    Node *e = d->add("span", "e");
    (void)e;

    auto s = style_of("html{font-size:20px; color:#102030} body{margin:2em} div{font-size:1.5em; width:10em; padding:5%; height:calc(2em + 4px)} span{}", root, "d");
    expect("em font", get(*s, PropertyId::FontSize), "30px");
    expect("em width", get(*s, PropertyId::Width), "300px");
    expect("percent stays", get(*s, PropertyId::PaddingTop), "5%");
    expect("calc folds", get(*s, PropertyId::Height), "64px");
    expect("inherited color", get(*s, PropertyId::Color), "rgb(16, 32, 48)");
    expect("margin not inherited", get(*s, PropertyId::MarginTop), "0px");
    auto sp = style_of("html{font-size:20px} div{font-size:1.5em} span{width:2em}", root, "e");
    expect("inherited font-size", get(*sp, PropertyId::FontSize), "30px");
    expect("em on child", get(*sp, PropertyId::Width), "60px");

    auto r = style_of("html{font-size:10px} body{padding:2rem; width:50vw; height:10vh; margin:1in; border:2pt solid}", root, "b");
    expect("rem", get(*r, PropertyId::PaddingLeft), "20px");
    expect("vw", get(*r, PropertyId::Width), "640px");
    expect("vh", get(*r, PropertyId::Height), "80px");
    expect("in", get(*r, PropertyId::MarginTop), "96px");
    expect("pt border", get(*r, PropertyId::BorderTopWidth), "2.66667px");
    expect("border color currentcolor", get(*r, PropertyId::BorderTopColor), "rgb(0, 0, 0)");

    auto kw = style_of("html{font-size:large} body{font-size:smaller} div{font-size:200%}", root, "d");
    expect("font keyword chain", get(*kw, PropertyId::FontSize), "30px");

    auto w = style_of("html{color:red; width:5px} body{color:inherit; width:inherit} div{color:initial; width:unset; border:3px solid red; border-style:none}", root, "d");
    expect("initial color", get(*w, PropertyId::Color), "rgb(0, 0, 0)");
    expect("unset non-inherited is initial", get(*w, PropertyId::Width), "auto");
    expect("border-style none zeroes width", get(*w, PropertyId::BorderTopWidth), "0px");
    auto wb = style_of("html{color:red; width:5px} body{color:inherit; width:inherit}", root, "b");
    expect("inherit", get(*wb, PropertyId::Color) + " " + get(*wb, PropertyId::Width), "rgb(255, 0, 0) 5px");

    auto v = style_of("html{--gap:8px; --pad:calc(var(--gap) * 2)} body{padding:var(--pad); margin:var(--gap) var(--none, 4px); color:var(--c, green)} div{--gap:1px; padding:var(--pad)} span{width:var(--missing)}", root, "b");
    expect("var chain", get(*v, PropertyId::PaddingTop), "16px");
    expect("var shorthand", get(*v, PropertyId::MarginTop) + " " + get(*v, PropertyId::MarginRight), "8px 4px");
    expect("var fallback color", get(*v, PropertyId::Color), "rgb(0, 128, 0)");
    auto vd = style_of("html{--gap:8px; --pad:calc(var(--gap) * 2)} div{--gap:1px}", root, "d");
    expect("custom property inherits resolved", vd->custom["--pad"], "calc(8px * 2)");
    auto vs = style_of("span{width:var(--missing); height:7px}", root, "e");
    expect("invalid var is unset", get(*vs, PropertyId::Width), "auto");
    expect("other declarations survive", get(*vs, PropertyId::Height), "7px");

    auto dark = style_of("div{color:light-dark(white, black)}", root, "d", [] { ComputeContext c; c.dark = true; return c; }());
    expect("light-dark in dark", get(*dark, PropertyId::Color), "rgb(0, 0, 0)");

    std::printf("compute: %d failed\n", fail);
    return fail ? 1 : 0;
}
