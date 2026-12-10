/* LibVeyra's C interface: the same engine for hosts written in C (Loguia, ...).
 *
 *   static const void *parent(void *u, const void *e) { ... }       // return NULL at the top
 *   ... fill a veyra_dom with your callbacks, `user` goes to each ...
 *
 *   veyra_engine *v = veyra_new(&dom);
 *   veyra_add_stylesheet(v, "button { color: red }", 0);            // 0: NUL-terminated
 *   veyra_set_viewport(v, 800, 600);
 *   veyra_restyle(v, root);
 *   uint32_t rgba; veyra_get_color(v, button, "color", &rgba);      // 0xRRGGBBAA
 *   double px;     veyra_get_number(v, button, "padding-top", &px); // px, or the plain number
 *
 * Elements are your own pointers, opaque to the engine. Strings you return must stay valid until
 * the next call into the engine. All functions return 0 or NULL on failure. */
#ifndef VEYRA_C_H
#define VEYRA_C_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* element state bits for `states` (what :hover, :focus, :checked, :disabled ask) */
enum {
    VEYRA_HOVER = 1u << 0, VEYRA_ACTIVE = 1u << 1, VEYRA_FOCUS = 1u << 2, VEYRA_FOCUS_VISIBLE = 1u << 3,
    VEYRA_FOCUS_WITHIN = 1u << 4, VEYRA_LINK = 1u << 6, VEYRA_CHECKED = 1u << 7, VEYRA_INDETERMINATE = 1u << 8,
    VEYRA_DISABLED = 1u << 9, VEYRA_ENABLED = 1u << 10, VEYRA_REQUIRED = 1u << 11, VEYRA_READ_ONLY = 1u << 13,
    VEYRA_READ_WRITE = 1u << 14, VEYRA_PLACEHOLDER_SHOWN = 1u << 15, VEYRA_TARGET = 1u << 16
};

typedef struct veyra_dom {
    void *user;
    /* tree: elements only; NULL where there is none */
    const void *(*parent)(void *user, const void *el);
    const void *(*prev_sibling)(void *user, const void *el);
    const void *(*next_sibling)(void *user, const void *el);
    const void *(*first_child)(void *user, const void *el);
    /* lowercase tag, id and the space-separated class list ("" or NULL for none) */
    const char *(*tag)(void *user, const void *el);
    const char *(*id)(void *user, const void *el);
    const char *(*classes)(void *user, const void *el);
    /* an attribute's value by lowercase name, NULL if absent (may be NULL itself: no attributes) */
    const char *(*attribute)(void *user, const void *el, const char *name);
    /* VEYRA_* bits (may be NULL) */
    uint32_t (*states)(void *user, const void *el);
    /* has an element or non-empty text child, for :empty (may be NULL: assumed true) */
    int (*has_content)(void *user, const void *el);
} veyra_dom;

typedef struct veyra_engine veyra_engine;

veyra_engine *veyra_new(const veyra_dom *dom); /* the callbacks are copied */
void veyra_free(veyra_engine *v);

/* author CSS; len 0 means NUL-terminated. Returns the sheet's index for veyra_clear_sheets bookkeeping. */
int veyra_add_stylesheet(veyra_engine *v, const char *css, size_t len);
void veyra_clear_stylesheets(veyra_engine *v);
void veyra_set_viewport(veyra_engine *v, double width, double height);
void veyra_set_dark_mode(veyra_engine *v, int dark);

/* styles `root` and everything under it; call again after the tree, states or sheets change */
void veyra_restyle(veyra_engine *v, const void *root);

/* restyle just `el` and its subtree (its classes, attributes or states changed; not for sibling-selector changes) */
void veyra_restyle_subtree(veyra_engine *v, const void *el);

/* animations and transitions: a clock in ms, then restyle; veyra_animating says whether to go on */
void veyra_set_time(veyra_engine *v, double ms);
int veyra_animating(const veyra_engine *v);

/* animation and transition events, after a restyle: one at a time, in order. Returns 0 when there are none.
   type: 0 animationstart, 1 animationiteration, 2 animationend, 3 animationcancel, 4 transitionrun,
   5 transitionstart, 6 transitionend, 7 transitioncancel. name (the animation or property) is valid until
   the next call. */
typedef struct veyra_event {
    int type;
    const void *element;
    const char *name;
    double elapsed; /* seconds */
} veyra_event;
int veyra_next_event(veyra_engine *v, veyra_event *out);

/* computed values. A property name is any CSS name ("padding-top", "--my-var"); 0 if the element is
   unstyled or the property unknown / not of that kind. */
int veyra_get_number(const veyra_engine *v, const void *el, const char *property, double *out);
int veyra_get_color(const veyra_engine *v, const void *el, const char *property, uint32_t *rgba);
/* the value as CSS text: copied into buf (NUL-terminated, truncated to cap); returns its full length */
size_t veyra_get_text(const veyra_engine *v, const void *el, const char *property, char *buf, size_t cap);
/* 1 if the property's computed value is exactly this keyword ("none", "flex", "bold"...) */
int veyra_is_keyword(const veyra_engine *v, const void *el, const char *property, const char *keyword);

/* @import urls and @font-face sources of the sheets added so far, as "kind\tdata" lines in buf
   (kind: import, face-family, face-src). Returns the full length. */
size_t veyra_resources(const veyra_engine *v, char *buf, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
