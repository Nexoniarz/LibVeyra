/* The C interface, compiled as C: a three-node tree and the calls Loguia would make. */
#include "../include/veyra/veyra_c.h"
#include <stdio.h>
#include <string.h>

typedef struct node {
    const char *tag, *id, *classes;
    struct node *parent, *prev, *next, *first; /* elements */
    uint32_t states;
    const char *text;                         /* a text node's text (tag NULL) */
    struct node *first_node, *next_node;      /* every node, text included, for layout */
} node;

static const void *n_parent(void *u, const void *e) { (void)u; return ((const node *)e)->parent; }
static const void *n_prev(void *u, const void *e) { (void)u; return ((const node *)e)->prev; }
static const void *n_next(void *u, const void *e) { (void)u; return ((const node *)e)->next; }
static const void *n_first(void *u, const void *e) { (void)u; return ((const node *)e)->first; }
static const char *n_tag(void *u, const void *e) { (void)u; return ((const node *)e)->tag; }
static const char *n_id(void *u, const void *e) { (void)u; return ((const node *)e)->id; }
static const char *n_classes(void *u, const void *e) { (void)u; return ((const node *)e)->classes; }
static uint32_t n_states(void *u, const void *e) { (void)u; return ((const node *)e)->states; }

static const void *n_first_node(void *u, const void *e) { (void)u; return ((const node *)e)->first_node; }
static const void *n_next_node(void *u, const void *e) { (void)u; return ((const node *)e)->next_node; }
static int n_is_text(void *u, const void *e) { (void)u; return ((const node *)e)->text != NULL; }
static const char *n_text(void *u, const void *e, size_t *len)
{
    const char *t = ((const node *)e)->text;
    (void)u;
    *len = strlen(t);
    return t;
}
/* a fake font: every byte is half the font size wide */
static double n_measure(void *u, const char *t, size_t len, const veyra_font *f) { (void)u; (void)t; return (double)len * f->size * 0.5; }
static const char *seen_family;
static double n_measure_seen(void *u, const char *t, size_t len, const veyra_font *f)
{
    seen_family = f->family;
    return n_measure(u, t, len, f);
}

static int fail;
#define CHECK(c, msg) do { if (!(c)) { fail++; printf("FAIL %s\n", msg); } } while (0)

int main(void)
{
    node html = { "html", "", "", 0, 0, 0, 0, 0, 0, 0, 0 }, body = { "body", "", "", &html, 0, 0, 0, 0, 0, 0, 0 };
    node panel = { "div", "main", "panel dark", &body, 0, 0, 0, 0, 0, 0, 0 }, button = { "button", "ok", "primary", &panel, 0, 0, 0, 0, 0, 0, 0 };
    html.first = &body; body.first = &panel; panel.first = &button;

    veyra_dom dom;
    memset(&dom, 0, sizeof dom);
    dom.parent = n_parent; dom.prev_sibling = n_prev; dom.next_sibling = n_next; dom.first_child = n_first;
    dom.tag = n_tag; dom.id = n_id; dom.classes = n_classes; dom.states = n_states;
    veyra_engine *v = veyra_new(&dom);
    CHECK(v != NULL, "new");
    veyra_add_stylesheet(v,
        "@import url(base.css);"
        ".panel button { color: #102030; background-color: rgb(10 20 30 / 50%); padding: 4px 8px; border-radius: 6px }"
        "button.primary:hover { color: red }"
        "button:disabled { opacity: .5 }"
        ".panel { --gap: 3px; margin-top: calc(2px + 3px) }"
        "button { transition: color 1s linear }", 0);
    veyra_set_viewport(v, 800, 600);
    veyra_restyle(v, &html);

    uint32_t rgba = 0;
    double px = 0;
    CHECK(veyra_get_color(v, &button, "color", &rgba) && rgba == 0x102030ffu, "color");
    CHECK(veyra_get_color(v, &button, "background-color", &rgba) && rgba == 0x0a141e80u, "background with alpha");
    CHECK(veyra_get_number(v, &button, "padding-left", &px) && px == 8, "padding-left");
    CHECK(veyra_get_number(v, &button, "padding-top", &px) && px == 4, "padding-top");
    CHECK(veyra_get_number(v, &button, "border-top-left-radius", &px) && px == 6, "radius");
    CHECK(veyra_get_number(v, &panel, "margin-top", &px) && px == 5, "calc");
    CHECK(!veyra_get_number(v, &button, "no-such-property", &px), "unknown property");
    CHECK(veyra_is_keyword(v, &button, "display", "inline-block"), "display keyword");

    char text[64];
    size_t n = veyra_get_text(v, &panel, "--gap", text, sizeof text);
    CHECK(n == 3 && strcmp(text, "3px") == 0, "custom property text");

    /* states reach :hover */
    button.states = VEYRA_HOVER;
    veyra_set_time(v, 0);
    veyra_restyle(v, &html);
    veyra_set_time(v, 500);
    veyra_restyle(v, &html);
    CHECK(veyra_get_color(v, &button, "color", &rgba), "hover color");
    CHECK((rgba >> 24) > 0x10 && (rgba >> 24) < 0xff, "transition runs between the two colors");
    CHECK(veyra_animating(v), "animating mid-transition");
    veyra_set_time(v, 1500);
    veyra_restyle(v, &html);
    CHECK(veyra_get_color(v, &button, "color", &rgba) && rgba == 0xff0000ffu, "hover color at the end");
    {
        veyra_event ev;
        int run = 0, start = 0, end = 0;
        while (veyra_next_event(v, &ev)) {
            if (ev.element == &button && strcmp(ev.name, "color") == 0) {
                run += ev.type == 4;
                start += ev.type == 5;
                end += ev.type == 6;
            }
        }
        CHECK(run == 1 && start == 1 && end == 1, "transition events");
    }

    /* declared or initial; a new element styled on its own against its styled parent; forgetting it */
    CHECK(veyra_is_declared(v, &button, "color") && veyra_is_declared(v, &button, "padding-left"), "declared");
    CHECK(!veyra_is_declared(v, &button, "margin-top") && !veyra_is_declared(v, &panel, "color"), "not declared");
    veyra_set_default_font_size(v, 20);
    veyra_restyle(v, &html);
    CHECK(veyra_get_number(v, &panel, "font-size", &px) && px == 20, "default font size");
    veyra_set_default_font_size(v, 16);
    veyra_restyle(v, &html);
    {
        node extra = { "span", "", "", &button, 0, 0, 0, 0, 0, 0, 0 };
        button.first = &extra;
        veyra_restyle_subtree(v, &extra);
        CHECK(veyra_get_color(v, &extra, "color", &rgba), "new element styled");
        {
            uint32_t mine = 0, parent = 1;
            veyra_get_color(v, &extra, "color", &mine);
            veyra_get_color(v, &button, "color", &parent);
            CHECK(mine == parent, "new element inherits its parent's color");
            CHECK(veyra_is_declared(v, &extra, "color") && !veyra_is_declared(v, &extra, "padding-left"), "declared through inheritance only");
        }
        veyra_forget(v, &extra);
        CHECK(!veyra_get_color(v, &extra, "color", &rgba), "forgotten");
        button.first = 0;
    }

    button.states = VEYRA_DISABLED;
    veyra_restyle(v, &html);
    CHECK(veyra_get_number(v, &button, "opacity", &px) && px == 0.5, "disabled opacity");

    char res[256];
    veyra_resources(v, res, sizeof res);
    CHECK(strstr(res, "import\tbase.css") != NULL, "import listed");

    veyra_free(v);

    /* layout and painting through C: html > body > div#box > "hello world", and a p */
    {
        node lhtml, lbody, lbox, ltext, lp, lptext;
        veyra_dom ldom;
        veyra_layout_host host;
        veyra_engine *e;
        veyra_layout *l;
        veyra_rect border, content, page, area;
        const veyra_paint_item *items = NULL;
        size_t count, i;
        int fill = 0, text = 0, family = 0;
        memset(&lhtml, 0, sizeof lhtml); memset(&lbody, 0, sizeof lbody); memset(&lbox, 0, sizeof lbox);
        memset(&ltext, 0, sizeof ltext); memset(&lp, 0, sizeof lp); memset(&lptext, 0, sizeof lptext);
        lhtml.tag = "html"; lbody.tag = "body"; lbox.tag = "div"; lbox.id = "box"; lp.tag = "p";
        ltext.text = "hello world"; lptext.text = "second";
        lbody.parent = &lhtml; lbox.parent = &lbody; lp.parent = &lbody; ltext.parent = &lbox; lptext.parent = &lp;
        lhtml.first = &lbody; lbody.first = &lbox; lbox.next = &lp; lp.prev = &lbox;
        lhtml.first_node = &lbody; lbody.first_node = &lbox; lbox.next_node = &lp; lbox.first_node = &ltext; lp.first_node = &lptext;
        memset(&ldom, 0, sizeof ldom);
        ldom.parent = n_parent; ldom.prev_sibling = n_prev; ldom.next_sibling = n_next; ldom.first_child = n_first;
        ldom.tag = n_tag; ldom.id = n_id; ldom.classes = n_classes;
        memset(&host, 0, sizeof host);
        host.first_node = n_first_node; host.next_node = n_next_node; host.is_text = n_is_text; host.text = n_text;
        host.measure_text = n_measure_seen;
        e = veyra_new(&ldom);
        veyra_add_stylesheet(e, "body { margin: 0; font-family: Inter, sans-serif } #box { padding: 10px; background: #336699 }"
                                "@page { size: 300px 200px; margin: 20px }", 0);
        veyra_set_viewport(e, 800, 600);
        veyra_restyle(e, &lhtml);
        CHECK(veyra_is_keyword(e, &lbox, "display", "block"), "user-agent sheet on");
        veyra_set_user_agent_sheet(e, 0);
        veyra_restyle(e, &lhtml);
        CHECK(veyra_is_keyword(e, &lbox, "display", "inline"), "user-agent sheet off");
        veyra_set_user_agent_sheet(e, 1);
        l = veyra_layout_document(e, &host, &lhtml, 800, 600);
        CHECK(l != NULL, "layout");
        CHECK(veyra_layout_box(l, &lbox, &border, &content), "box of an element");
        CHECK(border.w == 800 && content.x == 10 && content.w == 780, "box geometry");
        CHECK(border.h == 19.2 + 20, "box height from its text");
        CHECK(veyra_layout_box(l, &lp, &border, NULL) && border.y > 39, "second block below");
        count = veyra_display_list(l, &items);
        for (i = 0; i < count; i++) {
            if (items[i].kind == VEYRA_PAINT_FILL_RECT && items[i].color == 0x336699ffu && items[i].rect.w == 800) fill = 1;
            if (items[i].kind == VEYRA_PAINT_TEXT && items[i].text_len == 11 && strncmp(items[i].text, "hello world", 11) == 0 &&
                items[i].font.size == 16 && items[i].rect.x == 10)
                text = 1;
        }
        family = seen_family && strstr(seen_family, "Inter") != NULL;
        CHECK(fill, "background in the display list");
        CHECK(text, "text in the display list");
        CHECK(family, "font family given to measure_text");
        veyra_layout_free(l);

        l = veyra_layout_pages(e, &host, &lhtml, 816, 1056, 10);
        CHECK(l != NULL && veyra_layout_page_count(l) == 1, "paged layout");
        CHECK(veyra_layout_page(l, 0, &page, &area) && page.w == 300 && area.x == 20, "page geometry");
        CHECK(veyra_layout_box(l, &lbox, &border, NULL) && border.x == 20 && border.y == 20, "content in the page area");
        veyra_layout_free(l);
        veyra_free(e);
    }

    printf("c_api: %d failed\n", fail);
    return fail != 0;
}
