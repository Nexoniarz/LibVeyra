/* The cascade: origins, importance, layers, specificity, order, nesting, style="" . */
#include "../src/cascade/cascade.h"

#include <cstdio>
#include <map>

using namespace veyra::css;

namespace {

struct Node {
    std::string tag, id;
    std::vector<std::string> classes;
    Node *parent = nullptr;
    std::vector<std::unique_ptr<Node>> kids;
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
    bool attribute(ElementHandle, std::string_view, std::string_view &) const override { return false; }
    bool has_content(ElementHandle) const override { return true; }
};

int fail = 0;

std::unique_ptr<StyleSheet> sheet(const char *css)
{
    ParseOptions o;
    o.check = check_declaration;
    return parse_stylesheet(css, o);
}

std::string width_of(const CascadedStyle &c)
{
    return c.declared(PropertyId::Width) ? serialize(c.get(PropertyId::Width)) : "-";
}

void expect(const char *what, const std::string &got, const std::string &want)
{
    if (got != want) { fail++; std::printf("FAIL %s: got '%s' want '%s'\n", what, got.c_str(), want.c_str()); }
}

} // namespace

int main()
{
    Node root;
    root.tag = "html";
    Node *div = root.add("div", "x", { "a", "b" });
    Dom dom;
    MatchContext ctx { dom };

    /* a cascaded style points into its rule set and inline block, so they travel with it */
    struct Run : CascadedStyle {
        std::vector<std::unique_ptr<StyleSheet>> owned;
        RuleSet rs;
        std::unique_ptr<DeclBlock> blk;
    };
    auto run = [&](std::vector<std::pair<const char *, CascadeOrigin>> sheets, const char *inline_css = nullptr) {
        Run out;
        std::vector<SheetInput> in;
        for (auto &s : sheets) { out.owned.push_back(sheet(s.first)); in.push_back({ out.owned.back().get(), s.second }); }
        out.rs.build(in);
        if (inline_css) out.blk = parse_style_attribute(inline_css);
        cascade(out.rs, div, ctx, out, PseudoElement::None, out.blk.get());
        return out;
    };
    const auto A = CascadeOrigin::Author, U = CascadeOrigin::UserAgent, S = CascadeOrigin::User;

    expect("order", width_of(run({ { "div{width:1px} div{width:2px}", A } })), "2px");
    expect("specificity", width_of(run({ { "#x{width:1px} .a.b{width:2px} div{width:3px}", A } })), "1px");
    expect("class beats tag regardless of order", width_of(run({ { ".a{width:1px} div{width:2px}", A } })), "1px");
    expect("author beats UA", width_of(run({ { "div{width:1px}", U }, { "*{width:2px}", A } })), "2px");
    expect("UA important beats author important", width_of(run({ { "div{width:1px!important}", U }, { "#x{width:2px!important}", A } })), "1px");
    expect("author important beats author normal", width_of(run({ { "div{width:1px!important} #x{width:2px}", A } })), "1px");
    expect("user beats UA, loses to author", width_of(run({ { "div{width:1px}", S }, { "div{width:2px}", U } })), "1px");
    expect("author beats user", width_of(run({ { "div{width:1px}", S }, { "div{width:2px}", A } })), "2px");
    expect("user important beats author important", width_of(run({ { "div{width:1px!important}", S }, { "div{width:2px!important}", A } })), "1px");
    expect("unlayered beats layered", width_of(run({ { "@layer a{#x{width:1px}} div{width:2px}", A } })), "2px");
    expect("later layer beats earlier", width_of(run({ { "@layer a, b; @layer b{div{width:1px}} @layer a{#x{width:2px}}", A } })), "1px");
    expect("layered important beats unlayered important", width_of(run({ { "@layer a{div{width:1px!important}} div{width:2px!important}", A } })), "1px");
    expect("earlier layer important beats later", width_of(run({ { "@layer a, b; @layer b{div{width:1px!important}} @layer a{div{width:2px!important}}", A } })), "2px");
    expect("inline beats id", width_of(run({ { "#x{width:1px}", A } }, "width:2px")), "2px");
    expect("important beats inline normal", width_of(run({ { "#x{width:1px!important}", A } }, "width:2px")), "1px");
    expect("inline important beats layered important", width_of(run({ { "@layer a{div{width:1px!important}}", A } }, "width:2px!important")), "2px");
    expect("invalid value dropped", width_of(run({ { "div{width:1px; width:-5px}", A } })), "1px");
    expect("no match", width_of(run({ { "span{width:1px}", A } })), "-");
    expect("shorthand spreads", serialize(run({ { "div{margin:1px 2px}", A } }).get(PropertyId::MarginRight)), "2px");
    expect("later longhand overrides shorthand", serialize(run({ { "div{margin:1px; margin-left:5px}", A } }).get(PropertyId::MarginLeft)), "5px");
    expect("shorthand later overrides longhand", serialize(run({ { "div{margin-left:5px; margin:1px}", A } }).get(PropertyId::MarginLeft)), "1px");
    expect("nested &", width_of(run({ { "html{ div{width:1px} }", A } })), "1px");
    expect("nested declarations after rule", width_of(run({ { "div{ width:1px; span{color:red} width:3px }", A } })), "3px");
    expect("@media applies by default", width_of(run({ { "@media (min-width:1px){div{width:1px}}", A } })), "1px");
    expect("container skipped", width_of(run({ { "@container (min-width:1px){div{width:1px}}", A } })), "-");

    auto c = run({ { "div{--a:  hello world ; --b:1} #x{--a:override}", A } });
    expect("custom property", c.custom["--a"] + "|" + c.custom["--b"], "override|1");

    /* the index must not lose rules */
    {
        auto s = sheet("*{width:1px} div{width:2px} .b{width:3px} #x{width:4px} span{width:9px} .z{width:9px} #q{width:9px}");
        RuleSet rs;
        rs.build({ { s.get(), A } });
        std::vector<const RuleEntry *> cand;
        rs.candidates(div, dom, cand);
        expect("candidates", std::to_string(cand.size()) + "/" + std::to_string(rs.size()), "4/7");
    }
    /* @scope: roots, limits, :scope, proximity */
    {
        Node doc;
        doc.tag = "html";
        Node *outer = doc.add("section", "", { "card" });
        Node *inner = outer->add("section", "", { "card" });
        Node *p = inner->add("p", "t");
        Node *lim = outer->add("div", "", { "limit" });
        Node *q = lim->add("p", "u");
        Node *free_p = doc.add("p", "f");
        auto on = [&](const Node *target, const char *css) {
            Run out;
            out.owned.push_back(sheet(css));
            out.rs.build({ { out.owned.back().get(), A } });
            cascade(out.rs, target, ctx, out, PseudoElement::None, nullptr);
            return width_of(out);
        };
        expect("scope: inside a root", on(p, "@scope (.card) { p { width:1px } }"), "1px");
        expect("scope: outside every root", on(free_p, "@scope (.card) { p { width:1px } }"), "-");
        expect("scope: limit excludes", on(q, "@scope (.card) to (.limit) { p { width:1px } }"), "-");
        expect("scope: limit elsewhere", on(p, "@scope (.card) to (.limit) { p { width:1px } }"), "1px");
        expect("scope: implied :scope is a descendant", on(inner, "@scope (.card) { section { width:1px } }"), "1px");
        expect("scope: :scope is the root", on(outer, "@scope (.card) { :scope { width:2px } }"), "2px");
        expect("scope: bare declarations style the root", on(outer, "@scope (.card) { width:3px }"), "3px");
        expect("scope: scoped beats unscoped at equal specificity",
               on(p, "@scope (.card) { p { width:1px } } p { width:2px }"), "1px");
        expect("scope: specificity before proximity", on(p, "#t { width:3px } @scope (.card) { p { width:1px } }"), "3px");
        expect("scope: nearer root wins",
               on(p, "@scope (.card) { p { width:1px } } @scope (html) { p { width:2px } }"), "1px");
        expect("scope: nested scope within outer", on(p, "@scope (html) { @scope (.card) { p { width:4px } } }"), "4px");
        expect("scope: no start is the document", on(free_p, "@scope { p { width:5px } }"), "5px");
        expect("scope: invalid prelude drops it", on(p, "@scope (.card) junk { p { width:1px } }"), "-");
        expect("scope: in a style rule", on(p, ".card { @scope (&) to (.limit) { p { width:6px } } }"), "6px");
    }
    std::printf("cascade: %d failed\n", fail);
    return fail ? 1 : 0;
}
