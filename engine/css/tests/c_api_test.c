/* The C interface, compiled as C: a three-node tree and the calls Loguia would make. */
#include "../include/veyra/veyra_c.h"
#include <stdio.h>
#include <string.h>

typedef struct node { const char *tag, *id, *classes; struct node *parent, *prev, *next, *first; uint32_t states; } node;

static const void *n_parent(void *u, const void *e) { (void)u; return ((const node *)e)->parent; }
static const void *n_prev(void *u, const void *e) { (void)u; return ((const node *)e)->prev; }
static const void *n_next(void *u, const void *e) { (void)u; return ((const node *)e)->next; }
static const void *n_first(void *u, const void *e) { (void)u; return ((const node *)e)->first; }
static const char *n_tag(void *u, const void *e) { (void)u; return ((const node *)e)->tag; }
static const char *n_id(void *u, const void *e) { (void)u; return ((const node *)e)->id; }
static const char *n_classes(void *u, const void *e) { (void)u; return ((const node *)e)->classes; }
static uint32_t n_states(void *u, const void *e) { (void)u; return ((const node *)e)->states; }

static int fail;
#define CHECK(c, msg) do { if (!(c)) { fail++; printf("FAIL %s\n", msg); } } while (0)

int main(void)
{
    node html = { "html", "", "", 0, 0, 0, 0, 0 }, body = { "body", "", "", &html, 0, 0, 0, 0 };
    node panel = { "div", "main", "panel dark", &body, 0, 0, 0, 0 }, button = { "button", "ok", "primary", &panel, 0, 0, 0, 0 };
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

    button.states = VEYRA_DISABLED;
    veyra_restyle(v, &html);
    CHECK(veyra_get_number(v, &button, "opacity", &px) && px == 0.5, "disabled opacity");

    char res[256];
    veyra_resources(v, res, sizeof res);
    CHECK(strstr(res, "import\tbase.css") != NULL, "import listed");

    veyra_free(v);
    printf("c_api: %d failed\n", fail);
    return fail != 0;
}
