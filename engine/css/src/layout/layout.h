/* Block and inline layout (CSS 2.1 normal flow, css-sizing, css-text basics).
 *
 * Input: a LayoutHost (the MatchDom plus text nodes and font measurement) and the styles the
 * StyleEngine computed. Output: a tree of boxes with absolute positions, and for every inline
 * formatting context its line boxes with text runs placed. Painting reads this.
 *
 * Done: block flow with margin collapsing, auto/percent/px/calc sizes, min/max, box-sizing,
 * auto-margin centering, inline text with greedy line breaking, white-space handling,
 * text-align, text-indent, line-height, baseline alignment, inline-block, <br>, display:none,
 * intrinsic widths (min/max-content, fit-content), flexbox (row/column and reverse, wrap,
 * grow/shrink with min/max clamping, gaps, order, justify-content, align-items/self/content,
 * auto margins, anonymous text items, inline-flex).
 * Also: floats, positioning, grid (with subgrid), tables, multi-column, bidirectional text (items on a
 * line are reordered by UAX #9, see bidi.h) and vertical writing modes (a vertical-rl/lr or sideways box is laid out
 * as horizontal text in a virtual space and rotated into place; its children's width/height are read as
 * inline/block size; a horizontal box inside one is an orthogonal flow, laid out upright and placed by its
 * rotated size). Also: UAX #14 line breaking (linebreak.h) with dictionary breaking for Thai, Lao, Khmer and
 * Myanmar and Liang hyphenation (dictionary.h), tailored by line-break, word-break and hyphens. */
#pragma once

#include "../style/style_engine.h"
#include "pages.h"

#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace veyra::css {

struct Rect {
    double x = 0, y = 0, w = 0, h = 0;
    double right() const { return x + w; }
    double bottom() const { return y + h; }
};

struct Edges {
    double top = 0, right = 0, bottom = 0, left = 0;
    double horizontal() const { return left + right; }
    double vertical() const { return top + bottom; }
};

struct FontMetrics {
    double ascent = 0, descent = 0; /* px, from the baseline */
};

/* What the host knows about a replaced element's content (an image, a video, a canvas). */
struct ReplacedInfo {
    double width = 0, height = 0;  /* intrinsic size in px, valid where has_width/has_height */
    bool has_width = false, has_height = false;
    double ratio = 0;              /* width / height when it has one but no size; 0 if unknown */
};

/* The tree as layout sees it: elements and text nodes. Element handles are the MatchDom's;
   text nodes are handles of the host's own (never passed to MatchDom functions). */
class LayoutHost : public MatchDom {
public:
    virtual ElementHandle first_node(ElementHandle parent) const = 0; /* first child, element or text */
    virtual ElementHandle next_node(ElementHandle node) const = 0;
    virtual bool is_text(ElementHandle node) const = 0;
    virtual std::string_view text(ElementHandle text_node) const = 0;
    /* the width in px of the text set in the style's font (size, family, weight, letter-spacing) */
    virtual double measure_text(std::string_view text, const ComputedStyle &style) const = 0;
    virtual FontMetrics metrics(const ComputedStyle &style) const;
    /* true for an element whose content the host draws itself: layout sizes it from `info`
       (and CSS width/height/min/max) and gives it no children */
    virtual bool replaced_size(ElementHandle element, ReplacedInfo &info) const
    {
        (void)element; (void)info;
        return false;
    }
    /* an image's alpha channel, row by row (width * height bytes, 0 transparent .. 255 opaque), for
       shape-outside: <image>; false if the host cannot give it (the float then wraps as its margin box) */
    virtual bool image_alpha(std::string_view url, int &width, int &height, std::vector<uint8_t> &alpha) const
    {
        (void)url; (void)width; (void)height; (void)alpha;
        return false;
    }
    /* the natural size of an image a style names (content: url() in ::before / ::after); false if unknown
       (it then takes no room) */
    virtual bool image_size(std::string_view url, ReplacedInfo &info) const
    {
        (void)url; (void)info;
        return false;
    }
};

struct TextRun {
    std::string text;
    double x = 0, width = 0;
    double baseline = 0;               /* y of the baseline, absolute */
    double ascent = 0, descent = 0;
    ElementHandle node = nullptr;      /* the text node's parent element */
    const ComputedStyle *style = nullptr;
    /* A run in a vertical writing mode: `x` is the physical x of the baseline, `baseline` the physical y where the
       text starts, `width` its length down the page; ascent points to the right and glyphs are drawn rotated a
       quarter turn clockwise (`upright`: stacked upright, text-orientation: upright). Its decorations run down the
       page beside it (underline on the descent side, the left). */
    bool vertical = false, upright = false;
    /* text-combine-upright: the text sits horizontally in one upright 1em cell (scale it to fit) */
    bool combine = false;
    /* sideways-lr: the run goes up the page (`baseline` is where it starts, at the bottom) and glyphs turn a
       quarter counter-clockwise, ascent to the left */
    bool ccw = false;
    bool rtl = false;                  /* a right-to-left run: text is in logical order, the host shapes and draws it reversed */
    /* text-decoration in effect (it propagates from ancestors): bits 1 underline, 2 overline,
       4 line-through; deco_style is the innermost decorating element's style, which says the
       line's color, style and thickness */
    uint8_t deco = 0;
    const ComputedStyle *deco_style = nullptr;
};

struct LayoutBox;

/* the part of an inline box (a <span>, an inline ::before) on one line: its border box there. A box split
   over lines is sliced (box-decoration-break: slice): only its first fragment has its start edge, only its last
   its end edge. Painted (background, borders, shadows) under the line's text. */
struct InlineFragment {
    Rect rect;                         /* absolute border box */
    const ComputedStyle *style = nullptr;
    ElementHandle node = nullptr;      /* null for a pseudo-element's */
    bool first = true, last = true;    /* has its left / right edge (in line order) */
};

struct LineBox {
    Rect rect;                         /* absolute */
    double baseline = 0;               /* absolute y */
    std::vector<TextRun> runs;
    std::vector<LayoutBox *> atoms;    /* inline-blocks on this line, already positioned */
    std::vector<InlineFragment> inlines; /* inline boxes on this line, outermost first */
};

struct LayoutBox {
    ElementHandle node = nullptr;      /* null for an anonymous box */
    const ComputedStyle *style = nullptr;
    bool anonymous = false;
    bool inline_block = false;         /* an atomic inline, owned by the line's context */
    std::vector<LayoutBox *> floats;   /* floated boxes placed by this box's inline content (owned in atoms) */
    bool has_marker = false;           /* a list item with an outside marker */
    TextRun marker;                    /* its text, placed left of the first line */
    struct Sticky {                    /* position: sticky: insets (NaN: auto) and what apply_sticky has shifted */
        bool on = false;
        double top = 0, right = 0, bottom = 0, left = 0;
        double dx = 0, dy = 0;
    } sticky;
    std::vector<Rect> column_rules;    /* multicol: the rules between columns, absolute */
    bool replaced = false;             /* the host draws the content box (an image...) */
    std::string image;                 /* a generated image (content: url()): its url, drawn over the content box */
    double natural_w = 0, natural_h = 0; /* replaced: the content's natural size as the host gave it (0: none) */
    Rect border;                       /* the border box, absolute */
    Edges margin, border_width, padding;
    unsigned char border_src_side[4] = { 0, 1, 2, 3 };  /* ... and which of that style's sides */
    const ComputedStyle *border_src[4] = { nullptr, nullptr, nullptr, nullptr }; /* collapsed borders: the style whose color and line style a side takes (top, right, bottom, left) */
    std::vector<std::unique_ptr<LayoutBox>> children; /* block-level children */
    /* layout-internal: a horizontal box inside vertical text holds its own layout here until rotation */
    std::unique_ptr<LayoutBox> orthogonal;
    std::vector<std::unique_ptr<LayoutBox>> atoms;    /* inline-blocks in this box's inline content */
    std::vector<LineBox> lines;        /* the inline formatting context, when the box has inline content */

    Rect content() const
    {
        return { border.x + border_width.left + padding.left, border.y + border_width.top + padding.top,
                 border.w - border_width.horizontal() - padding.horizontal(),
                 border.h - border_width.vertical() - padding.vertical() };
    }
    Rect margin_box() const
    {
        return { border.x - margin.left, border.y - margin.top, border.w + margin.horizontal(), border.h + margin.vertical() };
    }
};

/* Lays out the document under `root` at the given viewport width. The styles must be current
   (StyleEngine::update) for the same tree. Returns null if the root is display:none. */
std::unique_ptr<LayoutBox> layout_document(const LayoutHost &host, const StyleEngine &styles, ElementHandle root,
                                           double viewport_width, double viewport_height = 0);

/* Shifts the document's position: sticky boxes for a scrollport (in the same coordinates as the
   layout: x, y is the scroll offset). Idempotent: call it again for each scroll position, then
   rebuild the display list. Sticks to the viewport scroller only (no nested scroll containers yet). */
void apply_sticky(LayoutBox &root, const Rect &scrollport);

/* Records the content sizes of the document's query containers (container-type: size or
   inline-size) for @container size queries. True when they changed since the last call, so the
   styles are stale: restyle and lay out again (a page settles in a pass or two). */
bool collect_container_sizes(const LayoutBox &root, StyleEngine &styles);

/* a length-percentage value in px against `base`; false for auto and anything layout must decide */
bool resolve_length(const Value &v, double base, double &out);

/* ---- paged media (css-page-3) ---- */

struct PageOptions {
    double width = 816, height = 1056; /* the page box `size: auto` gives, px (US letter at 96 dpi) */
    double gap = 0;                    /* space between the pages as they are stacked downwards */
};

struct Page {
    int number = 1;                    /* 1-based position */
    long counter = 1;                  /* counter(page): the number, unless the page context resets or steps `page` */
    std::string name;                  /* the used page name ("" for none) */
    bool first = false, left = false;  /* :first, :left (else :right) */
    bool blank = false;                /* inserted by a forced left/right break: no content (:blank) */
    Rect rect;                         /* the page box, absolute: pages stack downwards from y = 0 */
    Rect area;                         /* the page area the content flows into */
    std::shared_ptr<const ComputedStyle> style;  /* the page context */
    std::array<std::shared_ptr<const ComputedStyle>, kMarginBoxCount> margin_styles;
    /* the page box (style = the page context, border = rect, so its background paints) with the generated
       margin boxes as its children; build_display_list() paints it like any box */
    std::unique_ptr<LayoutBox> box;
    std::array<LayoutBox *, kMarginBoxCount> margin_boxes {}; /* into box->children; null when not generated */
};

struct PagedLayout {
    std::unique_ptr<LayoutBox> root;   /* the document, its fragments moved into the pages' areas */
    std::vector<Page> pages;
};

/* Lays the document out for print: at the first page's area width, then breaks it into pages (as multi-column
   breaks into columns: at line and box boundaries, honouring break-before/after/inside, orphans and widows) and
   moves each fragment into its page's area. A change of the `page` property forces a break; a forced left,
   right, recto or verso break inserts a blank page when needed. Each page's context comes from the @page rules
   (StyleEngine::sheets()), with its size, margins and margin boxes (counter(page), counter(pages)).
   Boxes split across pages keep their first page's part, clipped to that page's area. position: fixed boxes
   repeat on every page (copies placed against each page's area, appended to the root's children). An element on a named page of
   another area width is laid out at that width. Not yet: one element re-flowed across pages of different widths. Paint: the display lists of
   each page's box, then the root's. */
PagedLayout layout_pages(const LayoutHost &host, const StyleEngine &styles, ElementHandle root, const PageOptions &options = {});

} // namespace veyra::css
