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

    /* resources the sheets ask for */
    engine.add_stylesheet("@import url(\"base.css\") layer(base) screen and (min-width: 1px); @import 'other.css';"
                          "@font-face { font-family: \"Fira\"; src: local('Fira Sans'), url(fira.woff2) format('woff2'), url(fira.ttf);"
                          " font-weight: 300 700; font-style: oblique 10deg 20deg; unicode-range: U+0-7F, U+4??; font-display: swap; size-adjust: 110% }");
    auto imports = engine.imports();
    if (imports.size() != 2 || imports[0].url != "base.css" || imports[0].layer != "base" || !imports[0].layered ||
        imports[0].media != "screen and (min-width: 1px)" || imports[1].url != "other.css") {
        fail++;
        std::printf("FAIL imports (%zu)\n", imports.size());
    }
    auto faces = engine.font_faces();
    if (faces.size() != 1) { fail++; std::printf("FAIL faces %zu\n", faces.size()); }
    else {
        const auto &f = faces[0];
        if (f.family != "Fira" || f.sources.size() != 3 || !f.sources[0].local || f.sources[0].location != "Fira Sans" ||
            f.sources[1].location != "fira.woff2" || f.sources[1].format != "woff2" || f.sources[2].location != "fira.ttf")
            { fail++; std::printf("FAIL face sources\n"); }
        if (f.weight_min != 300 || f.weight_max != 700 || f.style != veyra::css::FontFaceRule::Style::Oblique ||
            f.oblique_min != 10 || f.oblique_max != 20 || f.display != "swap" || f.size_adjust != 1.1)
            { fail++; std::printf("FAIL face descriptors\n"); }
        if (!veyra::css::face_covers(f, 'a') || veyra::css::face_covers(f, 0x80) || !veyra::css::face_covers(f, 0x4A0))
            { fail++; std::printf("FAIL unicode-range\n"); }
    }

    std::printf("facade: %d failed\n", fail);
    return fail ? 1 : 0;
}
