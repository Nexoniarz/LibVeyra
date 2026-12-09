/* A tiny tree, an HTML-ish parser and a LayoutHost over it, for layout and paint tests. The font
   is fake: every character is half the font size wide. */
#pragma once

#include "../src/layout/layout.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace veyra::css::test {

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
            if (np->tag != "br" && np->tag != "img" && np->tag != "col") parse_html(*np, s, i);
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
    void for_each_class(ElementHandle h, const std::function<void(std::string_view)> &fn) const override
    {
        auto it = n(h)->attrs.find("class");
        if (it == n(h)->attrs.end()) return;
        std::string_view v = it->second;
        size_t i = 0;
        while (i < v.size()) {
            while (i < v.size() && v[i] == ' ') i++;
            size_t st = i;
            while (i < v.size() && v[i] != ' ') i++;
            if (i > st) fn(v.substr(st, i - st));
        }
    }
    bool has_class(ElementHandle h, std::string_view name) const override
    {
        bool found = false;
        for_each_class(h, [&](std::string_view c) { if (c == name) found = true; });
        return found;
    }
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
    bool replaced_size(ElementHandle h, ReplacedInfo &info) const override
    {
        if (n(h)->tag != "img") return false;
        auto w = n(h)->attrs.find("iw"), hh = n(h)->attrs.find("ih");
        if (w != n(h)->attrs.end()) { info.width = std::stod(w->second); info.has_width = true; }
        if (hh != n(h)->attrs.end()) { info.height = std::stod(hh->second); info.has_height = true; }
        return true;
    }
    double measure_text(std::string_view t, const ComputedStyle &s) const override { return double(t.size()) * s.font_px() * 0.5; }
};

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
        for (int pass = 0; pass < 4; pass++) {
            styles.update(&root);
            box = layout_document(dom, styles, &root, width, 600);
            if (!box || !styles.rules().has_container_rules() || !collect_container_sizes(*box, styles)) break;
        }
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

} // namespace veyra::css::test
