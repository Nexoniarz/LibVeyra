/* Parser behaviour tests and a mutation sweep (run under ASan/UBSan). */
#include "../src/parser/rule.h"

#include <cstdio>
#include <random>
#include <string>

using namespace veyra::css;

static int g_fail = 0, g_cases = 0;
#define CHECK(c) do { g_cases++; if (!(c)) { g_fail++; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static std::unique_ptr<StyleSheet> parse(const std::string &s) { return parse_stylesheet(s, ParseOptions{}); }

static size_t count_rules(const std::vector<std::unique_ptr<Rule>> &v)
{
    size_t n = v.size();
    for (auto &r : v) n += count_rules(r->children);
    return n;
}

int main()
{
    {
        auto s = parse("a { color: red; margin: 0 auto !important; bogus: 1; --x: { y } }");
        CHECK(s->rules.size() == 1);
        const Rule &r = *s->rules[0];
        CHECK(r.type == RuleType::Style);
        CHECK(s->text(r.prelude) == "a");
        CHECK(r.declarations.size() == 3); /* bogus dropped */
        CHECK(r.declarations[0].id == PropertyId::Color && s->text(r.declarations[0].value) == "red");
        CHECK(r.declarations[1].id == PropertyId::Margin && r.declarations[1].important && s->text(r.declarations[1].value) == "0 auto");
        CHECK(r.declarations[2].id == PropertyId::Invalid && r.declarations[2].name == "--x");
    }
    {
        auto s = parse("@charset \"utf-8\"; @import url(a.css) layer(x) supports(display:grid) screen; @namespace svg url(http://x);"
                       "@media (min-width: 10px) { a { color: blue } } @layer a.b, c; @layer { p { top: 0 } }");
        CHECK(s->rules.size() == 5); /* @charset is dropped */
        CHECK(s->rules[0]->type == RuleType::Import && s->rules[0]->url == "a.css" && s->rules[0]->import_layer);
        CHECK(s->text(s->rules[0]->import_supports) == "display:grid");
        CHECK(s->text(s->rules[0]->prelude) == "screen");
        CHECK(s->rules[1]->type == RuleType::Namespace && s->rules[1]->name == "svg");
        CHECK(s->rules[2]->type == RuleType::Media && s->rules[2]->children.size() == 1);
        CHECK(s->rules[3]->type == RuleType::LayerStatement && s->rules[3]->layers.size() == 2 && s->rules[3]->layers[0].size() == 2);
        CHECK(s->rules[4]->type == RuleType::LayerBlock);
    }
    {
        auto s = parse("@import after { } a { b { color: red } &:hover { color: blue } color: green; c { top: 0 } left: 0 }");
        /* a dangling @import before a rule is not first-position: it's an error; the style rule nests */
        const Rule *a = nullptr;
        for (auto &r : s->rules) if (r->type == RuleType::Style) a = r.get();
        CHECK(a != nullptr);
        if (a) {
            size_t nested = 0, decls = 0;
            for (auto &c : a->children) { if (c->type == RuleType::Style) nested++; if (c->type == RuleType::NestedDeclarations) decls++; }
            CHECK(nested == 3);
            CHECK(decls == 2); /* declarations after a nested rule stay in place, in rules of their own */
            CHECK(a->declarations.empty());
        }
    }
    {
        auto s = parse("@keyframes k { from { top: 0 } 50%, to { top: 10px } bad { top: 1 } } @font-face { font-family: x; src: url(a) }"
                       "@property --p { syntax: '<length>'; inherits: false; initial-value: 0px } @counter-style c { system: cyclic; symbols: a b }");
        CHECK(s->rules.size() == 4);
        CHECK(s->rules[0]->type == RuleType::Keyframes && s->rules[0]->name == "k" && s->rules[0]->children.size() == 2);
        CHECK(s->rules[0]->children[1]->keys.size() == 2 && s->rules[0]->children[1]->keys[0].offset == 0.5);
        CHECK(s->rules[1]->type == RuleType::FontFace && s->rules[1]->declarations.size() == 2);
        CHECK(s->rules[2]->type == RuleType::Property && s->rules[2]->name == "--p");
        CHECK(s->rules[3]->type == RuleType::CounterStyle && s->rules[3]->name == "c");
    }
    {
        std::vector<Declaration> d;
        auto s = parse_declarations("color:red; width: 10px; nonsense", d, ParseOptions{});
        CHECK(d.size() == 2 && s->text(d[1].value) == "10px");
    }
    {   /* a check callback drops declarations */
        ParseOptions o;
        o.check = [](void *, PropertyId id, const Token *, size_t) { return id != PropertyId::Color; };
        auto s = parse_stylesheet("a { color: red; top: 0 }", o);
        CHECK(s->rules[0]->declarations.size() == 1);
    }
    {   /* serialize */
        auto s = parse("a { content: 'x\"y'; margin: 1.0px 2 -.5em }");
        auto &d = s->rules[0]->declarations;
        CHECK(d.size() == 2);
        CHECK(s->serialize(d[0].value) == "\"x\\\"y\"");
        CHECK(s->serialize(d[1].value) == "1px 2 -0.5em");
    }
    {   /* unclosed blocks run to the end; junk is survivable */
        auto s = parse("a { color: red; b { top: 0");
        CHECK(count_rules(s->rules) >= 1);
        parse("}}}{{{)))(((;;;@@@ @media @import ] [ \"unclosed url(");
    }

    /* mutation sweep: nothing may crash, overrun or trip UBSan */
    const std::string seed =
        "@import url(x.css) layer(a); @layer a, b; @media (min-width:1px) and (color) { .a > b:not(.c) { color: #fff; margin: calc(1px + 2%) } }"
        "@keyframes k { from { top: 0 } 50% { top: 1px } } @font-face { font-family: \"x\"; src: url(a.woff2) } .p { &:hover { top: 0 } @media print { left: 0 } width: 1px }"
        "@container c (width > 1px) { a { b: c } } @scope (.x) to (.y) { p { q: r } } @property --z { syntax: '*'; inherits: true } @page :first { margin: 1cm; @top-left { content: 'a' } }"
        "@supports (display: grid) { a { display: grid } } @counter-style c { system: fixed; symbols: a b } @function --f(--a) { result: var(--a) }\n/* c */ <!-- --> \\ \\\n";
    std::mt19937 rng(12345);
    for (int it = 0; it < 30000; it++) {
        std::string s = seed;
        int muts = 1 + int(rng() % 6);
        for (int m = 0; m < muts; m++) {
            size_t at = rng() % s.size();
            switch (rng() % 4) {
            case 0: s.erase(at, 1 + rng() % 8); break;
            case 1: s.insert(at, 1, "{}()[];:,\"'\\/*@#!\n\0\xff\xc3"[rng() % 20]); break;
            case 2: s[at] = char(rng()); break;
            default: s.insert(at, seed.substr(rng() % seed.size(), 1 + rng() % 12)); break;
            }
            if (s.empty()) s = "a";
        }
        auto sheet = parse(s);
        std::string out;
        for (auto &r : sheet->rules) { out = sheet->serialize(r->prelude); (void)out; for (auto &d : r->declarations) (void)sheet->text(d.value); }
    }
    g_cases++;

    std::printf("parser: %d checks, %d failed\n", g_cases, g_fail);
    return g_fail != 0;
}
