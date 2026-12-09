# Using LibVeyra from a browser or toolkit

The engine never owns a DOM. A host (Loguia, your own browser, a test) gives it a read-only view
of its tree and gets computed styles back.

## What a host writes

1. **A `MatchDom`** (`engine/css/src/selectors/match.h`): about ten small virtual functions on
   element handles (`const void *`): `parent`, `previous_sibling`, `next_sibling`, `first_child`,
   `local_name`, `id`, `has_class`, `for_each_class`, `attribute`, `has_content`. Optional:
   `states` (hover/focus/checked... as bits), `is_rtl`. Elements only, no text nodes.
2. **Calls** (`engine/css/include/veyra/veyra.h`):

```cpp
MyDom dom;                       // your MatchDom
veyra::Engine engine(dom);
engine.add_stylesheet(css_text); // each <style>, <link> result, in document order
engine.set_viewport(w, h);
engine.set_dark_mode(prefers_dark);
engine.restyle(root_element);    // again whenever the tree, classes/attributes or sheets change

std::string c = engine.computed(el, "color");       // CSS text
const veyra::ComputedStyle *s = engine.style(el);   // typed: s->get(PropertyId::Width)
```

`style="..."` attributes are read through `MatchDom::attribute(el, "style")`.
Pseudo-element styles (`::before`, `::after`, `::marker`, `::selection`...) exist only where a
rule matched them: `engine.pseudo_style(el, StyledPseudo::Before)`.

## What you get

Computed values per element: `var()` substituted, `inherit`/`initial`/`unset` resolved, `em`, `rem`,
`vw`, `pt`, `calc()` folded to px, colors concrete (`light-dark()` and `prefers-color-scheme`
follow `set_dark_mode`), logical properties (`margin-inline-start`) mapped to physical sides by the
writing mode, `bold` as 700, borders with no style at 0 width. Percentages and `auto` stay for
layout. `currentcolor` stays a keyword in border and text-decoration colors: resolve it against
`color`.

## What it does not do yet

- List markers: outside only, numbered by preceding list-item siblings (no `start`, `reversed`, `value`, `counter-*`; `inside` is not laid out). Generated content: only inline `::before`/`::after` strings and quotes (no counters, attr(), list markers or block-level pseudos).
- Floats: left/right placement, line shortening, `clear`, containment in block formatting contexts. Not yet: boxes that establish a BFC avoiding floats beside them, floats in intrinsic (shrink-to-fit) widths, `shape-outside`.
- `@container`: size queries (width, height, inline-size, block-size, aspect-ratio, orientation, ranges, and/or/not, named containers) against `container-type`/`container-name` ancestors. `Engine::layout(host, root, w, h)` restyles and lays out repeatedly until container sizes settle (max 4 passes). Not yet: `style()` and `scroll-state()` queries (false), container query units (`cqw`...).
- Tables with `border-collapse: collapse`: shared edges resolve to the strongest border (hidden wins; then width, then style), split in half between the cells; outer edges give the whole border to the cell and the table has none. Row, row-group and column borders do not take part.
- Counters: `counter-reset/-increment/-set`, `counter()`, `counters()`, `attr()` in `::before`/`::after` content (computed in one document-order pass on first use; spec sibling scoping). Lists: `list-style-position: inside`, `start`, `reversed` and `value`. Tables: `table-layout: fixed` (with a specified width) and `<col>` widths. Flex `align-items: baseline` (row, first baseline). Not yet: counters in `::marker`, `content: url()` in generated boxes, (no collapsed-border merging at the table's outer edge half-widths: outer edges take the whole border and the table keeps none).
- Multi-column: `column-count`, `column-width`, `column-gap`, balanced and fixed-height fill, `column-rule`. Splits happen at line and box boundaries; boxes straddling a break keep their first-column rect; no `column-span`, no `break-*` control.
- `vertical-align` (sub, super, middle, lengths, %), `aspect-ratio`, `width: fit-content(<length>)`. Not yet: `text-top`/`top`/`bottom` alignment.
- Tables: automatic layout with colspan/rowspan, border-spacing, captions, thead/tfoot ordering, vertical-align top/middle/bottom, specified cell widths (px and %). `border-collapse: collapse` is approximated (spacing 0, borders not merged); no `table-layout: fixed`, `<col>` widths, row-group backgrounds or baseline alignment.
- Grid: explicit and implicit tracks (px, %, fr, auto, min/max-content, minmax, fit-content, repeat incl. auto-fill/fit), named lines and `grid-template-areas`, line/span/area placement, auto-placement (row/column, dense), gaps, justify/align items/self/content. Not yet: subgrid, masonry, baseline alignment, auto margins on items, `fr` with indefinite space is approximate, items with negative line numbers before the explicit grid.
- Layout beyond block, inline, flex, positioning, floats, tables and grid: no images or
  other replaced elements yet. Transforms and filters are parsed but not applied.
- `@import` (the host loads the sheet and calls `add_stylesheet` in order), `@font-face`,
  `@keyframes` playback, transitions, `@container`, `@scope`, `@starting-style`.
- Incremental restyle: `restyle()` styles the whole subtree. (About 11 µs/element on a 20,000
  element test with 800 rules, Release build; no invalidation yet.)
- 145 of 637 properties have no value grammar (see `css-engine.md`).

## Layout

`layout_document(host, engine.engine(), root, viewport_width, viewport_height)`
(`engine/css/src/layout/layout.h`) returns a box tree with absolute positions and, per inline
formatting context, line boxes with text runs. The host implements `LayoutHost`: the MatchDom plus
`first_node`/`next_node`/`is_text`/`text` (children including text) and
`measure_text(text, style)`, the width of a string in the style's font, optionally `metrics`
(ascent/descent). That one function is where your font stack plugs in. About 20 ms for 14,000
lines (2,000 paragraphs) with a trivial measurer, Release build.

## Painting

`build_display_list(*layout_root)` (`engine/css/src/paint/display_list.h`) returns a flat list in
CSS painting order: `FillRect` (with corner radii), `Border` (per side width, style, color),
`BoxShadow` (outer and inset), `Text` (run, baseline, color, style; text shadows come first),
`TextDecoration` (the line rectangles, propagated from ancestors), `Image` and `Gradient` (one item per background layer, bottom layer first: the tile rectangle, repeat per axis, spacing for `space`, clipped to `rect` and its radii; gradients come resolved to geometry and sRGB stops, to interpolate in premultiplied sRGB), `PushClip`/`PopClip` (overflow), `PushOpacity`/
`PopOpacity`, `Outline`. Colors are sRGB bytes; lab, oklch, display-p3 and the other CSS color
spaces are converted. Stacking order follows z-index, positioned boxes and opacity contexts.
`build_display_list(root, sizer)` takes an optional callback that returns a background image's natural size, which `auto`, `cover` and `contain` need. Transforms, filters, blends and clip-paths are bracketed pairs: `PushTransform`/`PopTransform`
(a 4x4 column-major matrix in the coordinates of the items already drawn, origin applied; boxes with
`perspective` push the perspective matrix around their children; there is no preserve-3d depth
sorting), `PushFilter`/`PopFilter` (blur, brightness, contrast, grayscale, hue-rotate, invert,
opacity, saturate, sepia, drop-shadow, url), `BackdropFilter` (applied to what is behind the box),
`PushBlend`/`PopBlend` (`mix-blend-mode`), `PushShapeClip`/`PopClip` (`clip-path`: inset, circle,
ellipse, polygon; `path()` and `url()` are not clipped). `transform_matrix()` and
`transformed_bounds()` in `paint/transform.h` give hosts what hit testing needs. A host renders the list with any 2D library: fill, stroke, draw text, clip, a group alpha.

## Speed notes

Styles share values with their parent and with a global initial-value table, so an element
that declares little costs little. The rule set is indexed by id, class and tag of each rule's
rightmost compound. The next speedups are an ancestor bloom filter for descendant selectors and
reusing a parent's style for children that match no rule.

## Animations and transitions

`Engine::set_time(ms)` sets the clock; `restyle()` / `layout()` then give the styles at that time, and
`animating()` says whether to ask again next frame. `@keyframes` (from/to/percentages, per-keyframe
`animation-timing-function`), `animation-*` (duration, delay, iteration-count incl. infinite, direction,
fill-mode, play-state, multiple animations) and `transition-*` (property lists, `all`, shorthands,
delay, reversing mid-flight from the displayed value) are supported, with `ease*`, `linear`,
`cubic-bezier()`, `steps()` and `linear()` easing. Animated values feed the cascade, so children
inherit them. Interpolated: numbers, same-unit lengths/percentages, colors (sRGB), and lists/functions
of the same shape (transform functions, shadows). Others flip at 50% in animations and don't
transition. Not yet: `transition-behavior: allow-discrete`, `@starting-style`, scroll/view timelines,
`animation-composition`, `animation-range`, keyframe lists in `@media`, events (`animationend`...).
Each tick restyles the whole tree (no incremental restyle yet).

## Resources the sheets ask for

`Engine::imports()` lists the `@import`s (url, media query list, supports() text, layer) and
`Engine::font_faces()` the `@font-face` rules (family, `src` list of `url()`/`local()` with `format()`,
weight/stretch/style ranges, `unicode-range`, `font-display`, metric overrides). The engine fetches
nothing: load each import, resolve its url against the importing sheet, and `add_stylesheet` it in order
before the importing sheet. `face_covers(face, code_point)` tests `unicode-range`.

## Masks, border images, sticky

- `mask` / `mask-image` / `-webkit-mask*`: the display list brackets the element with `PushMask`, the mask layers
  (`Image`/`Gradient` items, like backgrounds), `MaskContent`, the content, `PopMask`. The host draws the layers
  into an alpha buffer (`PushMask.blend` holds the first layer's `mask-mode`) and multiplies the content by it.
  `mask-composite` and per-layer modes are not applied; `mask-clip` is `border-box` only.
- `border-image`: a `BorderImage` item replaces the `Border` one. `border_image` holds slice (fraction of the image
  or image px), edge widths (negative: use the slice size), outset and repeat for the host's nine-piece draw.
- `position: sticky`: `apply_sticky(root, scrollport)` shifts sticky boxes for a scroll position (viewport scroller
  only); rebuild the display list after.

## Restyling less

`Engine::restyle_subtree(el)` (C: `veyra_restyle_subtree`) recomputes just `el` and what is under it, against its
parent's existing style. Use it when only that element's classes, attributes or states changed; a change that
sibling selectors (`+`, `~`, `:nth-child`) or `:has()` can see needs the parent restyled instead. Transitions
and animations on the rest of the tree keep running.
