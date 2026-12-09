/* The public facade: what a host writes to use the engine. */
#include "../include/veyra/veyra.h"

#include <cstdio>
#include <map>

namespace {

/* a host's tree: the minimum MatchDom needs */
struct El {
    std::string tag, id, cls;
    std::map<std::string, std::string> attrs;
    El(std::string t, std::string i = "", std::string c = "") : tag(std::move(t)), id(std::move(i)), cls(std::move(c)) {}
    El *parent = nullptr, *prev = nullptr, *next = nullptr, *first = nullptr, *last = nullptr;
    void append(El *c)
    {
        c->parent = this;
        c->prev = last;
        if (last) last->next = c; else first = c;
        last = c;
    }
};

struct Dom : veyra::MatchDom {
    static const El *e(veyra::ElementHandle h) { return static_cast<const El *>(h); }
    veyra::ElementHandle parent(veyra::ElementHandle h) const override { return e(h)->parent; }
    veyra::ElementHandle previous_sibling(veyra::ElementHandle h) const override { return e(h)->prev; }
    veyra::ElementHandle next_sibling(veyra::ElementHandle h) const override { return e(h)->next; }
    veyra::ElementHandle first_child(veyra::ElementHandle h) const override { return e(h)->first; }
    std::string_view local_name(veyra::ElementHandle h) const override { return e(h)->tag; }
    std::string_view id(veyra::ElementHandle h) const override { return e(h)->id; }
    bool has_class(veyra::ElementHandle h, std::string_view c) const override
    {
        std::string s = " " + e(h)->cls + " ";
        return s.find(" " + std::string(c) + " ") != std::string::npos;
    }
    void for_each_class(veyra::ElementHandle h, const std::function<void(std::string_view)> &fn) const override
    {
        std::string_view s = e(h)->cls;
        size_t i = 0;
        while (i < s.size()) {
            size_t j = s.find(' ', i);
            if (j == std::string_view::npos) j = s.size();
            if (j > i) fn(s.substr(i, j - i));
            i = j + 1;
        }
    }
    bool attribute(veyra::ElementHandle h, std::string_view n, std::string_view &v) const override
    {
        auto it = e(h)->attrs.find(std::string(n));
        if (it == e(h)->attrs.end()) return false;
        v = it->second;
        return true;
    }
    bool has_content(veyra::ElementHandle h) const override { return e(h)->first != nullptr; }
};

int fail = 0;
void expect(const char *what, const std::string &got, const std::string &want)
{
    if (got != want) { fail++; std::printf("FAIL %s: got '%s' want '%s'\n", what, got.c_str(), want.c_str()); }
}

} // namespace

int main()
{
    El html("html"), body("body"), card("div", "card", "card big"), title("h2"), text("p", "", "muted");
    html.append(&body);
    body.append(&card);
    card.append(&title);
    card.append(&text);

    Dom dom;
    veyra::Engine engine(dom);
    engine.add_stylesheet(R"(
        :root { --accent: #3366ff; --pad: 12px }
        .card { padding: var(--pad); border: 1px solid var(--accent); border-radius: 8px; background: white }
        .card > h2 { color: var(--accent); margin: 0 0 .5em }
        .muted { opacity: .6; font-size: 0.875rem }
        @media (prefers-color-scheme: dark) { .card { background: #111 } }
        @media (max-width: 600px) { .card { padding: 4px } }
    )");
    engine.set_viewport(1280, 800);
    engine.restyle(&html);

    expect("padding from var", engine.computed(&card, "padding-top"), "12px");
    expect("border color", engine.computed(&card, "border-top-color"), "rgb(51, 102, 255)");
    expect("radius", engine.computed(&card, "border-top-left-radius"), "8px");
    expect("light background", engine.computed(&card, "background-color"), "rgb(255, 255, 255)");
    expect("child sees var", engine.computed(&title, "color"), "rgb(51, 102, 255)");
    expect("em margin (h2 is 24px)", engine.computed(&title, "margin-bottom"), "12px");
    expect("rem font", engine.computed(&text, "font-size"), "14px");
    expect("unknown property", engine.computed(&text, "not-a-property"), "");

    engine.set_dark_mode(true);
    engine.restyle(&html);
    expect("dark background", engine.computed(&card, "background-color"), "rgb(17, 17, 17)");

    engine.set_viewport(500, 800);
    engine.restyle(&html);
    expect("narrow padding", engine.computed(&card, "padding-top"), "4px");

    engine.add_stylesheet(".card { padding: 1px !important }");
    engine.restyle(&html);
    expect("added sheet", engine.computed(&card, "padding-top"), "1px");
    engine.clear_stylesheets();
    engine.restyle(&html);
    expect("cleared", engine.computed(&card, "padding-top"), "0px");
    expect("UA sheet remains", engine.computed(&body, "margin-top"), "8px");

    std::printf("facade: %d failed\n", fail);
    return fail ? 1 : 0;
}
