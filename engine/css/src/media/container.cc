#include "container.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace veyra::css {

struct ContainerNode {
    enum Kind { And, Or, Not, Feature, False, Style, Scroll } kind = False;
    /* Style: name is the custom property, word its value (has_value). Scroll: name the state, word its value */
    std::vector<std::shared_ptr<const ContainerNode>> kids;
    /* a feature: name, then up to two comparisons (a range has both): `lo op1 name op2 hi`,
       or `name op value`, or `name: value`, or just `name` */
    std::string name;
    bool has_value = false;
    int op1 = 0, op2 = 0;       /* 0 none, 1 '<', 2 '<=', 3 '>', 4 '>=', 5 '=' */
    double v1 = 0, v2 = 0;      /* lengths in px, ratios as w/h */
    bool value_first = false;   /* `400px <= width` */
    std::string word;           /* orientation: portrait / landscape */
    int min_max = 0;            /* -1 min-, 1 max- */
};

namespace {

struct Cx { double font = 16, root = 16, vw = 0, vh = 0; };

struct Parser {
    std::string_view s;
    size_t i = 0;
    unsigned axes = 0; /* 1 width, 2 height, 4 inline-size, 8 block-size */
    bool bad = false;
    bool size = false, style = false, scroll = false;
    int leaf = 0; /* inside style() (1) or scroll-state() (2): what a parenthesised leaf is */
    std::shared_ptr<ContainerNode> special_leaf(std::string_view body);

    void ws() { while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) i++; }
    bool eof() { ws(); return i >= s.size(); }
    bool peek_word(std::string_view w)
    {
        ws();
        if (s.size() - i < w.size()) return false;
        for (size_t k = 0; k < w.size(); k++)
            if (std::tolower(static_cast<unsigned char>(s[i + k])) != w[k]) return false;
        size_t e = i + w.size();
        return e >= s.size() || !(std::isalnum(static_cast<unsigned char>(s[e])) || s[e] == '-' || s[e] == '_');
    }
    bool take_word(std::string_view w) { if (!peek_word(w)) return false; i += w.size(); return true; }
    std::string ident()
    {
        ws();
        std::string r;
        while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '-' || s[i] == '_')) {
            r.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])))); i++;
        }
        return r;
    }

    /* a number with a unit -> px (viewport/font units are stored negative-tagged and resolved later) */
    bool length(double &out, bool &relative, std::string &unit)
    {
        ws();
        size_t st = i;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) i++;
        while (i < s.size() && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '.')) i++;
        if (i == st) return false;
        out = std::strtod(std::string(s.substr(st, i - st)).c_str(), nullptr);
        unit = ident();
        relative = unit == "em" || unit == "rem" || unit == "vw" || unit == "vh" || unit == "ch" || unit == "ex" ||
                   unit == "vmin" || unit == "vmax" || unit == "lh" || unit == "rlh";
        return true;
    }
    bool comparison(int &op)
    {
        ws();
        if (i >= s.size()) return false;
        char c = s[i];
        if (c == '<' || c == '>') {
            bool eq = i + 1 < s.size() && s[i + 1] == '=';
            op = c == '<' ? (eq ? 2 : 1) : (eq ? 4 : 3);
            i += eq ? 2 : 1;
            return true;
        }
        if (c == '=') { op = 5; i++; return true; }
        return false;
    }
    std::shared_ptr<ContainerNode> in_parens();
    std::shared_ptr<ContainerNode> condition();
    std::shared_ptr<ContainerNode> feature(std::string_view body);
};

std::string_view balanced(std::string_view s, size_t &i)
{
    /* s[i] is '(': returns the text inside, leaves i after the matching ')' */
    int depth = 0;
    size_t st = i + 1;
    for (; i < s.size(); i++) {
        if (s[i] == '(') depth++;
        else if (s[i] == ')') { if (--depth == 0) { i++; return s.substr(st, i - 1 - st); } }
    }
    return {};
}

/* a lengthy feature value encoded: px stays, relative units kept as pairs through `word` */
struct Val { double v = 0; std::string unit; bool is_ratio = false; };

std::shared_ptr<ContainerNode> Parser::feature(std::string_view body)
{
    auto n = std::make_shared<ContainerNode>();
    n->kind = ContainerNode::Feature;
    Parser p;
    p.s = body;
    auto num = [&](double &v) -> bool {
        bool rel; std::string u;
        double x;
        size_t save = p.i;
        if (!p.length(x, rel, u)) { p.i = save; return false; }
        /* ratio: a / b */
        p.ws();
        if (u.empty() && p.i < p.s.size() && p.s[p.i] == '/') {
            p.i++;
            double d; bool r2; std::string u2;
            if (!p.length(d, r2, u2) || d == 0) return false;
            v = x / d;
            return true;
        }
        /* store relative lengths as "value unit" in the word */
        if (u == "px" || u.empty()) v = x;
        else if (u == "pt") v = x * 96 / 72;
        else if (u == "pc") v = x * 16;
        else if (u == "in") v = x * 96;
        else if (u == "cm") v = x * 96 / 2.54;
        else if (u == "mm") v = x * 96 / 25.4;
        else if (u == "q") v = x * 96 / 101.6;
        else {
            /* relative: encode as value and resolve at evaluation by unit name */
            n->word += (n->word.empty() ? "" : ",") + u;
            v = x;
            return true;
        }
        n->word += n->word.empty() ? "" : ",";
        n->word += "px";
        return true;
    };
    /* leading value of a range: `400px <= width` */
    p.ws();
    size_t save = p.i;
    double first = 0;
    bool first_is_value = false;
    if (p.i < p.s.size() && (std::isdigit(static_cast<unsigned char>(p.s[p.i])) || p.s[p.i] == '.' || p.s[p.i] == '-' || p.s[p.i] == '+')) {
        first_is_value = num(first);
        if (!first_is_value) { bad = true; return nullptr; }
        int op;
        if (!p.comparison(op)) { bad = true; return nullptr; }
        n->value_first = true;
        n->op1 = op; n->v1 = first; n->has_value = true;
    } else {
        p.i = save;
    }
    std::string name = p.ident();
    if (name.empty()) { bad = true; return nullptr; }
    if (name.rfind("min-", 0) == 0) { n->min_max = -1; name = name.substr(4); }
    else if (name.rfind("max-", 0) == 0) { n->min_max = 1; name = name.substr(4); }
    n->name = name;
    static const char *known[] = { "width", "height", "inline-size", "block-size", "aspect-ratio", "orientation" };
    if (std::find_if(std::begin(known), std::end(known), [&](const char *k) { return name == k; }) == std::end(known)) { bad = true; return nullptr; }
    axes |= name == "width" ? 1u : name == "height" ? 2u : name == "inline-size" ? 4u : name == "block-size" ? 8u : 3u;
    p.ws();
    if (p.i < p.s.size() && p.s[p.i] == ':') {
        if (first_is_value) { bad = true; return nullptr; }
        p.i++;
        p.ws();
        if (name == "orientation") { n->word = p.ident(); if (n->word != "portrait" && n->word != "landscape") { bad = true; return nullptr; } n->has_value = true; n->op1 = 5; }
        else {
            double v; if (!num(v)) { bad = true; return nullptr; }
            n->v1 = v; n->has_value = true;
            n->op1 = n->min_max == -1 ? 4 : n->min_max == 1 ? 2 : 5;
        }
    } else if (!p.eof()) {
        int op;
        if (!p.comparison(op)) { bad = true; return nullptr; }
        double v; if (!num(v)) { bad = true; return nullptr; }
        if (first_is_value) { n->op2 = op; n->v2 = v; }
        else { n->op1 = op; n->v1 = v; n->has_value = true; }
    }
    if (!p.eof()) { bad = true; return nullptr; }
    return n;
}

std::shared_ptr<ContainerNode> Parser::in_parens()
{
    ws();
    if (i < s.size() && s[i] == '(') {
        std::string_view body = balanced(s, i);
        Parser inner;
        inner.s = body;
        /* a nested condition, or a feature */
        inner.ws();
        inner.leaf = leaf;
        bool cond = inner.peek_word("not") || (inner.i < inner.s.size() && inner.s[inner.i] == '(') ||
                    (!leaf && (inner.peek_word("style") || inner.peek_word("scroll-state")));
        std::shared_ptr<ContainerNode> r = cond ? inner.condition() : leaf ? inner.special_leaf(body) : inner.feature(body);
        if (inner.bad || !r) { bad = true; return nullptr; }
        if (cond && !inner.eof()) { bad = true; return nullptr; }
        axes |= inner.axes;
        size = size || inner.size || (!leaf && !cond);
        style = style || inner.style;
        scroll = scroll || inner.scroll;
        return r;
    }
    /* style(...) and scroll-state(...) */
    std::string fn = ident();
    if ((fn == "style" || fn == "scroll-state") && i < s.size() && s[i] == '(' && !leaf) {
        std::string_view body = balanced(s, i);
        Parser inner;
        inner.s = body;
        inner.leaf = fn == "style" ? 1 : 2;
        inner.ws();
        /* the argument is a condition of parenthesised leaves, or one leaf */
        bool cond = inner.peek_word("not") || (inner.i < inner.s.size() && inner.s[inner.i] == '(');
        std::shared_ptr<ContainerNode> r = cond ? inner.condition() : inner.special_leaf(body);
        if (inner.bad || !r || (cond && !inner.eof())) { bad = true; return nullptr; }
        (fn == "style" ? style : scroll) = true;
        return r;
    }
    bad = true;
    return nullptr;
}

std::shared_ptr<ContainerNode> Parser::condition()
{
    ws();
    if (take_word("not")) {
        auto n = std::make_shared<ContainerNode>();
        n->kind = ContainerNode::Not;
        auto k = in_parens();
        if (!k) return nullptr;
        n->kids.push_back(k);
        return n;
    }
    auto first = in_parens();
    if (!first) return nullptr;
    auto n = std::make_shared<ContainerNode>();
    n->kids.push_back(first);
    int mode = 0;
    for (;;) {
        int m = peek_word("and") ? 1 : peek_word("or") ? 2 : 0;
        if (!m) break;
        if (mode && mode != m) { bad = true; return nullptr; }
        mode = m;
        take_word(m == 1 ? "and" : "or");
        auto k = in_parens();
        if (!k) return nullptr;
        n->kids.push_back(k);
    }
    if (!mode) return first;
    n->kind = mode == 1 ? ContainerNode::And : ContainerNode::Or;
    return n;
}

/* `--name`, `--name: value` (style) or `state: value` (scroll-state) */
std::shared_ptr<ContainerNode> Parser::special_leaf(std::string_view body)
{
    auto trim = [](std::string_view v) {
        while (!v.empty() && std::isspace(static_cast<unsigned char>(v.front()))) v.remove_prefix(1);
        while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.remove_suffix(1);
        return v;
    };
    body = trim(body);
    size_t colon = body.find(':');
    std::string_view name = trim(body.substr(0, colon));
    auto n = std::make_shared<ContainerNode>();
    n->kind = leaf == 1 ? ContainerNode::Style : ContainerNode::Scroll;
    if (name.empty()) { bad = true; return nullptr; }
    for (char c : name)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || static_cast<unsigned char>(c) >= 0x80)) { bad = true; return nullptr; }
    if (leaf == 1 && !(name.size() > 2 && name[0] == '-' && name[1] == '-')) { bad = true; return nullptr; } /* custom properties only */
    n->name = std::string(name);
    if (colon != std::string_view::npos) {
        std::string_view v = trim(body.substr(colon + 1));
        if (v.empty() && leaf == 2) { bad = true; return nullptr; }
        /* compare with collapsed whitespace */
        std::string w;
        bool sp = false;
        for (char c : v) {
            if (std::isspace(static_cast<unsigned char>(c))) { sp = true; continue; }
            if (sp && !w.empty()) w.push_back(' ');
            sp = false;
            w.push_back(leaf == 2 ? static_cast<char>(std::tolower(static_cast<unsigned char>(c))) : c);
        }
        n->word = w;
        n->has_value = true;
    } else if (leaf == 2) {
        bad = true;
        return nullptr;
    }
    if (leaf == 2) {
        static const char *states[] = { "stuck", "snapped", "scrollable", "scrolled" };
        if (std::find_if(std::begin(states), std::end(states), [&](const char *k) { return n->name == k; }) == std::end(states)) { bad = true; return nullptr; }
    }
    i = s.size();
    return n;
}

std::string collapse_ws(std::string_view v)
{
    std::string w;
    bool sp = false;
    for (char c : v) {
        if (std::isspace(static_cast<unsigned char>(c))) { sp = true; continue; }
        if (sp && !w.empty()) w.push_back(' ');
        sp = false;
        w.push_back(c);
    }
    return w;
}

bool compare(double a, int op, double b)
{
    switch (op) {
    case 1: return a < b;
    case 2: return a <= b + 1e-9;
    case 3: return a > b;
    case 4: return a + 1e-9 >= b;
    default: return std::fabs(a - b) < 1e-6;
    }
}

double resolve_unit(double v, const std::string &unit, const ContainerInfo &c)
{
    if (unit == "em" || unit == "lh" || unit == "rlh" || unit == "ch" || unit == "ex") return v * c.font_size * (unit == "ch" || unit == "ex" ? 0.5 : 1);
    if (unit == "rem") return v * c.root_font_size;
    if (unit == "vw") return v * c.viewport_w / 100;
    if (unit == "vh") return v * c.viewport_h / 100;
    if (unit == "vmin") return v * std::min(c.viewport_w, c.viewport_h) / 100;
    if (unit == "vmax") return v * std::max(c.viewport_w, c.viewport_h) / 100;
    return v;
}

/* the feature's values may carry units to resolve against the container */
bool eval(const ContainerNode &n, const ContainerInfo &c)
{
    switch (n.kind) {
    case ContainerNode::False: return false;
    case ContainerNode::Not: return !eval(*n.kids[0], c);
    case ContainerNode::And: for (auto &k : n.kids) if (!eval(*k, c)) return false; return true;
    case ContainerNode::Or: for (auto &k : n.kids) if (eval(*k, c)) return true; return false;
    case ContainerNode::Feature: break;
    case ContainerNode::Style: {
        if (!c.custom) return false;
        auto it = c.custom->find(n.name);
        if (!n.has_value) return it != c.custom->end() && !it->second.empty(); /* not the initial (guaranteed-invalid) value */
        if (n.word.empty() || n.word == "initial") return it == c.custom->end();
        return it != c.custom->end() && collapse_ws(it->second) == n.word;
    }
    case ContainerNode::Scroll: /* nothing is stuck, snapped or scrollable: the engine doesn't scroll */
        return n.word == "none";
    }
    double w = c.width, h = c.height;
    bool inline_is_w = !c.vertical;
    double val;
    if (n.name == "width") val = w;
    else if (n.name == "height") val = h;
    else if (n.name == "inline-size") val = inline_is_w ? w : h;
    else if (n.name == "block-size") val = inline_is_w ? h : w;
    else if (n.name == "aspect-ratio") val = (w >= 0 && h > 0) ? w / h : -1;
    else { /* orientation */
        if (w < 0 || h < 0) return false;
        bool portrait = h >= w;
        if (!n.has_value) return true;
        return (n.word == "portrait") == portrait;
    }
    if (val < 0) return false;
    if (!n.has_value) return n.name == "aspect-ratio" ? val > 0 : val != 0;
    /* units: the word lists the unit of each value in order (px or a relative unit) */
    std::string u1 = "px", u2 = "px";
    if (!n.word.empty()) {
        size_t comma = n.word.find(',');
        u1 = n.word.substr(0, comma);
        if (comma != std::string::npos) u2 = n.word.substr(comma + 1);
    }
    double a = n.name == "aspect-ratio" ? n.v1 : resolve_unit(n.v1, u1, c);
    if (!n.op2) return n.value_first ? compare(a, n.op1, val) : compare(val, n.op1, a);
    double b = n.name == "aspect-ratio" ? n.v2 : resolve_unit(n.v2, u2, c);
    return compare(a, n.op1, val) && compare(val, n.op2, b);
}

} // namespace

std::optional<ContainerQuerySet> parse_container_query_set(std::string_view prelude)
{
    ContainerQuerySet set;
    size_t pos = 0;
    int depth = 0;
    std::vector<std::string_view> parts;
    for (size_t i = 0; i <= prelude.size(); i++) {
        if (i < prelude.size() && prelude[i] == '(') depth++;
        else if (i < prelude.size() && prelude[i] == ')') depth--;
        if (i == prelude.size() || (prelude[i] == ',' && depth == 0)) {
            parts.push_back(prelude.substr(pos, i - pos));
            pos = i + 1;
        }
    }
    for (std::string_view part : parts) {
        Parser p;
        p.s = part;
        ContainerQuerySet::Query q;
        p.ws();
        /* a leading name: an ident that isn't `not` or a function / paren */
        if (p.i < p.s.size() && p.s[p.i] != '(' && !p.peek_word("not")) {
            size_t save = p.i;
            std::string nm = p.ident();
            if (nm.empty() || (p.i < p.s.size() && p.s[p.i] == '(')) { p.i = save; }
            else q.name = nm;
        }
        if (!p.eof()) {
            q.condition = p.condition();
            if (!q.condition || p.bad || !p.eof()) return std::nullopt;
        } else if (q.name.empty()) {
            return std::nullopt;
        }
        q.axes = p.axes;
        q.size = p.size;
        q.style = p.style;
        q.scroll = p.scroll;
        set.queries.push_back(std::move(q));
    }
    if (set.queries.empty()) return std::nullopt;
    return set;
}

bool container_query_set_matches(const ContainerQuerySet &set, ElementHandle start, const MatchDom &dom,
                                 const ContainerLookup &lookup)
{
    for (const auto &q : set.queries) {
        for (ElementHandle e = start; e; e = dom.parent(e)) {
            ContainerInfo info;
            if (!lookup(e, info))
                continue;
            /* size features need a size container, scroll-state() a scroll-state one; for style() and a
               name alone, any element (with that name) will do */
            bool size_needed = q.size || (!q.style && !q.scroll && !q.condition);
            if (size_needed && !info.size && !info.inline_size)
                continue;
            if (q.scroll && !info.scroll_state)
                continue;
            if (!q.name.empty() && std::find(info.names.begin(), info.names.end(), q.name) == info.names.end())
                continue;
            unsigned have = info.size ? 15u : (info.vertical ? 2u | 4u : 1u | 4u);
            if (q.size && (q.axes & ~have) != 0)
                continue;
            if (!q.condition || eval(*q.condition, info))
                return true;
            break; /* the nearest suitable container decides */
        }
    }
    return false;
}

} // namespace veyra::css
