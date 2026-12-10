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
 * the next call into the engine. All functions return 0 or NULL on failure. Layout and painting (with a
 * veyra_layout_host for text and fonts) are at the end of this header. */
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
void veyra_set_reduced_motion(veyra_engine *v, int reduced);  /* prefers-reduced-motion */
void veyra_set_default_font_size(veyra_engine *v, double px); /* font-size: medium, the initial size (16) */
/* the built-in browser defaults (on by default); a toolkit with its own look turns them off */
void veyra_set_user_agent_sheet(veyra_engine *v, int on);

/* styles `root` and everything under it; call again after the tree, states or sheets change */
void veyra_restyle(veyra_engine *v, const void *root);

/* restyle just `el` and its subtree (its classes, attributes or states changed; not for sibling-selector changes).
   `el` may be new, as long as its parent was styled. */
void veyra_restyle_subtree(veyra_engine *v, const void *el);
/* drop what the engine keeps for an element you are about to free (its styles, transitions, animations) */
void veyra_forget(veyra_engine *v, const void *el);

/* animations and transitions: a clock in ms, then restyle; veyra_animating says whether to go on */
void veyra_set_time(veyra_engine *v, double ms);
int veyra_animating(const veyra_engine *v);
/* 1 while the element's own animations or transitions still move (restyle it each frame until 0) */
int veyra_element_animating(const veyra_engine *v, const void *el);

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
/* 1 if a rule (or an animation or transition) declared the property for the element, or, for an inherited
   property, for the ancestor it inherits it from; 0 when it holds its initial value */
int veyra_is_declared(const veyra_engine *v, const void *el, const char *property);
/* 1 if the property's computed value is exactly this keyword ("none", "flex", "bold"...) */
int veyra_is_keyword(const veyra_engine *v, const void *el, const char *property, const char *keyword);

/* @import urls and @font-face sources of the sheets added so far, as "kind\tdata" lines in buf
   (kind: import, face-family, face-src). Returns the full length. */
size_t veyra_resources(const veyra_engine *v, char *buf, size_t cap);

/* ---- layout and painting ----
 *
 *   veyra_layout_host host = { ... };                  // text nodes, measure_text (+ optional hooks)
 *   veyra_layout *l = veyra_layout_document(v, &host, root, 800, 600);   // restyles, then lays out
 *   const veyra_paint_item *items; size_t n = veyra_display_list(l, &items);
 *   for (i < n) draw(items[i]);                         // fill, border, text, clip, transform...
 *   veyra_layout_free(l);
 *
 * A layout reads the engine's styles: free it (or lay out again) after any restyle or sheet change. */

typedef struct veyra_rect { double x, y, w, h; } veyra_rect;

/* the font text is set in: computed values (family is the font-family list as CSS text) */
typedef struct veyra_font {
    const char *family;
    double size;           /* px */
    double weight;         /* 1..1000 */
    int italic;            /* font-style: italic or oblique */
    double letter_spacing; /* px */
} veyra_font;

typedef struct veyra_layout_host {
    void *user;
    /* every node, elements and text: the first child node, the next sibling node (NULL at the end) */
    const void *(*first_node)(void *user, const void *parent);
    const void *(*next_node)(void *user, const void *node);
    int (*is_text)(void *user, const void *node);
    /* a text node's UTF-8 text and its length in bytes */
    const char *(*text)(void *user, const void *text_node, size_t *len);
    /* the advance width in px of UTF-8 text set in the font */
    double (*measure_text)(void *user, const char *text, size_t len, const veyra_font *font);
    /* optional: ascent and descent in px (default 0.9em and 0.3em) */
    void (*metrics)(void *user, const veyra_font *font, double *ascent, double *descent);
    /* optional: an element whose content you draw (an image...): return 1 and set what you know of its natural
       size (a negative width / height: unknown; ratio width / height, 0: unknown) */
    int (*replaced_size)(void *user, const void *el, double *width, double *height, double *ratio);
    /* optional: the natural size of an image a style names (content: url()) */
    int (*image_size)(void *user, const char *url, double *width, double *height);
    /* optional: an image's alpha channel for shape-outside: width * height bytes, valid until the next call */
    int (*image_alpha)(void *user, const char *url, int *width, int *height, const uint8_t **alpha);
} veyra_layout_host;

typedef struct veyra_layout veyra_layout;

/* lays the document out at a viewport size (restyling first; with @container rules, until sizes settle) */
veyra_layout *veyra_layout_document(veyra_engine *v, const veyra_layout_host *host, const void *root, double width,
                                    double height);
/* for print: pages of the given default size (what @page size: auto means), stacked downwards `gap` apart */
veyra_layout *veyra_layout_pages(veyra_engine *v, const veyra_layout_host *host, const void *root, double page_width,
                                 double page_height, double gap);
void veyra_layout_free(veyra_layout *l);

/* an element's first box: its border box and content box, absolute. 0 if it has none. */
int veyra_layout_box(veyra_layout *l, const void *el, veyra_rect *border, veyra_rect *content);
/* paged layouts: how many pages, and one page's box and the area its content flows in */
size_t veyra_layout_page_count(const veyra_layout *l);
int veyra_layout_page(const veyra_layout *l, size_t index, veyra_rect *page, veyra_rect *area);
/* position: sticky against a scrollport (x, y is the scroll offset); rebuilds the display list next time */
void veyra_layout_scroll(veyra_layout *l, double x, double y, double width, double height);

/* what a paint item is (in painting order; Push / Pop pairs nest) */
enum {
    VEYRA_PAINT_FILL_RECT, VEYRA_PAINT_BORDER, VEYRA_PAINT_BOX_SHADOW, VEYRA_PAINT_TEXT, VEYRA_PAINT_TEXT_DECORATION,
    VEYRA_PAINT_IMAGE, VEYRA_PAINT_GRADIENT, VEYRA_PAINT_PUSH_CLIP, VEYRA_PAINT_POP_CLIP, VEYRA_PAINT_PUSH_TRANSFORM,
    VEYRA_PAINT_POP_TRANSFORM, VEYRA_PAINT_PUSH_FILTER, VEYRA_PAINT_POP_FILTER, VEYRA_PAINT_BACKDROP_FILTER,
    VEYRA_PAINT_PUSH_BLEND, VEYRA_PAINT_POP_BLEND, VEYRA_PAINT_PUSH_SHAPE_CLIP, VEYRA_PAINT_PUSH_MASK, VEYRA_PAINT_MASK_LAYER,
    VEYRA_PAINT_MASK_CONTENT, VEYRA_PAINT_POP_MASK, VEYRA_PAINT_PUSH_OPACITY, VEYRA_PAINT_POP_OPACITY,
    VEYRA_PAINT_BORDER_IMAGE, VEYRA_PAINT_OUTLINE, VEYRA_PAINT_REPLACED
};
/* border and decoration line styles */
enum {
    VEYRA_LINE_NONE, VEYRA_LINE_HIDDEN, VEYRA_LINE_SOLID, VEYRA_LINE_DASHED, VEYRA_LINE_DOTTED, VEYRA_LINE_DOUBLE,
    VEYRA_LINE_GROOVE, VEYRA_LINE_RIDGE, VEYRA_LINE_INSET, VEYRA_LINE_OUTSET
};
/* filter functions */
enum {
    VEYRA_FILTER_BLUR, VEYRA_FILTER_BRIGHTNESS, VEYRA_FILTER_CONTRAST, VEYRA_FILTER_GRAYSCALE, VEYRA_FILTER_HUE_ROTATE,
    VEYRA_FILTER_INVERT, VEYRA_FILTER_OPACITY, VEYRA_FILTER_SATURATE, VEYRA_FILTER_SEPIA, VEYRA_FILTER_DROP_SHADOW,
    VEYRA_FILTER_URL
};

typedef struct veyra_radii { double tl_x, tl_y, tr_x, tr_y, br_x, br_y, bl_x, bl_y; } veyra_radii;

typedef struct veyra_filter {
    int kind;
    double amount;              /* blur: px (std deviation); hue-rotate: degrees; others: 1 = unchanged */
    double dx, dy, blur;        /* drop-shadow */
    uint32_t color;             /* drop-shadow, 0xRRGGBBAA */
    const char *url;            /* url() */
} veyra_filter;

typedef struct veyra_gradient {
    int kind;                   /* 0 linear, 1 radial, 2 conic */
    int repeating;
    double x0, y0, x1, y1;      /* linear: the line from t = 0 to t = 1, in tile coordinates */
    double cx, cy, rx, ry;      /* radial: center and radii; conic: center */
    double from_deg;            /* conic: where t = 0 starts, clockwise from up */
    size_t stop_count;
    const double *stop_t;       /* 0..1 */
    const uint32_t *stop_color; /* 0xRRGGBBAA */
} veyra_gradient;

typedef struct veyra_shape {    /* clip-path, or a piece of a 3D plane */
    int kind;                   /* 0 inset (rect, radii), 1 ellipse (cx, cy, rx, ry), 2 polygon (points) */
    veyra_rect rect;
    veyra_radii radii;
    double cx, cy, rx, ry;
    size_t point_count;
    const double *points;       /* x, y pairs */
    int evenodd;
} veyra_shape;

typedef struct veyra_border_image {
    double slice[4];            /* top, right, bottom, left: a fraction of the image when slice_percent, else image px */
    int slice_percent[4];
    int fill;
    double width[4];            /* the border-image area's edges in px; negative: the slice's size */
    double outset[4];
    const char *repeat_x, *repeat_y; /* stretch, repeat, round, space */
} veyra_border_image;

typedef struct veyra_paint_item {
    int kind;                   /* VEYRA_PAINT_* */
    veyra_rect rect;
    veyra_radii radii;
    uint32_t color;             /* 0xRRGGBBAA */
    double widths[4];           /* border, outline: top, right, bottom, left */
    uint32_t colors[4];
    int styles[4];              /* VEYRA_LINE_* */
    double shadow_dx, shadow_dy, shadow_blur, shadow_spread; /* box and text shadows */
    int inset;
    const char *text;           /* text (UTF-8, text_len bytes) */
    size_t text_len;
    double baseline;            /* text: the baseline's y (vertical text: its x) */
    int vertical, upright, combine, ccw; /* vertical text: see the C++ TextRun */
    veyra_font font;            /* text */
    const void *element;        /* the element it belongs to (NULL for generated content) */
    int line_style;             /* text decoration: VEYRA_LINE_* */
    double opacity;             /* push opacity */
    double matrix[16];          /* push transform: 4x4, column-major, in the coordinates of what is already drawn */
    const char *blend;          /* push blend: a mix-blend-mode name; push mask: the first layer's mask-mode;
                                   mask layer: its mask-composite operator */
    const char *mode;           /* mask layer: its mask-mode (alpha, luminance, match-source) */
    const char *url;            /* image, border image */
    veyra_rect tile;            /* image, gradient: one tile, absolute; replaced: where object-fit puts the content */
    int repeat_x, repeat_y;     /* image, gradient: 0 once, 1 tiled */
    double gap_x, gap_y;        /* background-repeat: space */
    const veyra_filter *filters; /* push filter, backdrop filter */
    size_t filter_count;
    const veyra_shape *shape;   /* push shape clip */
    const veyra_gradient *gradient;
    const veyra_border_image *border_image;
} veyra_paint_item;

/* the drawing commands in painting order (paged layouts: each page's box with its margin boxes, then the
   document). The items and everything they point to stay valid until the layout changes or is freed. */
size_t veyra_display_list(veyra_layout *l, const veyra_paint_item **items);

#ifdef __cplusplus
}
#endif
#endif
