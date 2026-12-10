# Embedding LibVeyra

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

## What is in, and what is not

In (details in the sections below):

- **Style:** the whole pipeline: cascade with origins, layers, `@scope` and nesting; `@media`, `@supports` and
  `@container`; custom and registered properties; `@function`; computed values; incremental restyle.
- **Text:** full Unicode bidi (UAX #9) and line breaking (UAX #14), dictionary word breaking for Thai, Lao,
  Khmer and Myanmar, hyphenation, justification, `text-overflow`, `line-clamp`, and the four vertical and
  sideways writing modes with orthogonal flows.
- **Layout:** block with margin collapsing, floats with shapes, inline formatting, flex, grid with subgrid
  and lanes, tables (automatic and fixed layout, `<col>`, collapsed borders), multi-column with spanners at
  any depth, positioned and sticky boxes, replaced elements with `object-fit`, lists, markers and counters,
  generated content, and paged media with `@page` and margin boxes.
- **Painting:** a display list with backgrounds, gradients, borders, `border-image`, radii, shadows, text and
  decorations, inline box fragments, clips, opacity, transforms and `preserve-3d`, filters, blend modes, masks,
  `clip-path` and outlines.
- **Motion:** animations, transitions, scroll-driven animations and triggers, and their events.
- **Hosting:** `@font-face` / `@import` hand-off, and a C API covering styles, layout and the display list.

No open items. The feature notes below give each area's details, including where it approximates the specification (for example UAX #50 vertical orientation, or cut blocks around nested column spanners).

## Feature notes

- Vertical writing modes: `vertical-rl`, `vertical-lr`, `sideways-rl` and `sideways-lr`. A vertical box is laid out in a horizontal virtual space and rotated into place (blocks from the right or the left; `sideways-lr` runs up the page). Runs have `vertical` set (`x` the baseline's x, `baseline` the start y; `ccw`: sideways-lr, glyphs turned counter-clockwise, starting at the bottom); `text-orientation: mixed` sets CJK and other upright characters (UAX #50, approximately) upright with a 1em advance and turns the rest, `upright` and `sideways` all one way; `text-combine-upright` (`all`, `digits`) puts the text in one upright 1em cell (`combine`). A horizontal-tb box inside vertical text is an orthogonal flow: laid out upright at its fit-content width within the initial containing block, and placed in the vertical flow by its rotated size. Decorations run along vertical runs.
- Floats: `shape-outside` with basic shapes, boxes and images (`url()`: the opaque part of the alpha channel the host gives through `LayoutHost::image_alpha`, above `shape-image-threshold`, stretched over the content box), plus `shape-margin`.
- Text: `text-align` (start, end, left, right, center, `justify` over the inter-word spaces) and `text-align-last` (`text-justify: none` turns justification off); `text-overflow` (`clip`, `ellipsis` or a string, on lines that run past a box that clips its overflow); `line-clamp` / `max-lines` and `-webkit-line-clamp` (the first N lines of the box's own inline content, the last ending in `…`); `tab-size` (spaces or a length).
- Bidirectional text (UAX #9): explicit embeddings, overrides and isolates (X1-X10, from `unicode-bidi` on inline boxes and from control characters), weak and neutral types including bracket pairs (W1-W7, N0-N2), implicit levels and reordering per line; a word whose characters resolve to different levels is split there.
- Line breaking: UAX #14 (Unicode 16, `layout/linebreak.cc`, the class table generated by `scripts/gen_linebreak.py` from the UCD) inside words: after hyphens, around dashes, between ideographs, never before closing punctuation or small kana (with `line-break: strict`), numbers with their prefixes and suffixes kept together, ZWSP / WJ / NBSP, regional indicator pairs. `line-break` (loose, normal, strict, anywhere) and `word-break` (break-all, keep-all) tailor it; Thai, Lao, Khmer and Myanmar break between dictionary words (ICU's word lists, `layout/dictionary.cc`: the split leaving the fewest characters outside words, then the fewest words); soft hyphens break and show `-`, and `hyphens: auto` also hyphenates by Liang's algorithm for the element's `lang` (TeX patterns: American English built in for `en`, others through `css::add_hyphenation_patterns(lang, patterns, exceptions)`); `overflow-wrap` breaks a word that fits nowhere.
- Scroll-driven animations: `animation-timeline: scroll(<scroller> <axis>)`, `view(<axis> <inset>)` and
  timelines named by `scroll-timeline-name` / `view-timeline-name` on the element or an ancestor, or on a
  descendant of an ancestor whose `timeline-scope` names it (or is `all`; exactly one such descendant, else the
  timeline is inactive), with `view-timeline-inset` (`auto` takes the scroller's `scroll-padding`) and
  `animation-range` over `cover`, `contain`, `entry`, `exit`, `entry-crossing` and `exit-crossing`. The host
  owns scrolling: give `Engine::set_scroll_source` a `css::LayoutScrollSource` built from the last layout
  (call `scroll_to(element, x, y)` as the user scrolls) or its own `css::ScrollSource`, and restyle after each
  scroll. The animation's delay and iterations scale into the range; an `auto` duration fills it.
- Triggers: `timeline-trigger` (name, source timeline, activation range, `/` active range) declares a trigger,
  seen like a named timeline (on the element, an ancestor, or a descendant of an ancestor whose `trigger-scope`
  names it). `animation-trigger: --name <enter> <exit>?` gives an animation its own clock: idle (no effect)
  until the trigger first activates, then `play`, `pause`, `reset`, `play-once`, `play-forwards`,
  `play-backwards`, `replay` or `none` run as the trigger activates (its source's progress enters the
  activation range) and deactivates (it leaves the active range, by default the activation range). An `auto`
  source is active from the start. Keep restyling while `animating()` says so, as for time-based animations.

- `@function --name(--param <type>: default, ...) returns <type> { --local: ...; result: ... }`: a call
  `--name(args)` in a property value is replaced at computed-value time, after `var()`, by the result.
  Parameters and locals are custom properties visible to `var()` in the body, over the caller's own;
  calls nest, and `{...}` wraps an argument that holds commas. An unknown function, a missing argument
  without default, or a value that does not match a parameter or return type makes the declaration
  invalid at computed-value time. `@media` and `@supports` rules in the body count where they apply (in body order), as do
  those around the `@function` rule itself.

- `@scope`: `(<start>) to (<end>)` preludes, no prelude (the document), nesting in style rules (`@scope (&)`) and in other `@scope`s. Rules inside get an implied `:scope` descendant prefix unless they name `:scope` or `&`; declarations directly inside style the root. Between rules of equal specificity, the nearer root wins (scope proximity).
- `@property`: `syntax` (the data types, `|` alternatives, `+` and `#` lists, idents, `*`), `inherits` and `initial-value`. A registered property that is unset, or set to a value its syntax rejects, takes the inherited or initial value; `<length>` and `<color>` values compute to px and `rgb()`. Registrations with a missing descriptor, an unknown syntax, or a font-relative initial length are ignored. Registered properties whose syntax is one `<length>`, `<length-percentage>`, `<percentage>`, `<number>`, `<integer>` (rounded), `<angle>` or `<color>` transition (named in `transition-property`, or `all`) and animate in `@keyframes` as that type; `var()` users and inheriting children follow.
- Floats: left/right placement, line shortening, `clear`, containment in block formatting contexts. A block that establishes a BFC (`overflow: hidden`, `display: flow-root`...) is laid out beside the floats of its parent's context, narrowed when its width is auto and moved below them when it does not fit. Floats count in intrinsic (shrink-to-fit) widths: they add up beside the content that follows them until cleared. `shape-outside` (`circle()`, `ellipse()`, `inset()` with radii, `polygon()`, a box keyword) with `shape-margin` narrows lines to the shape instead of the float's margin box; other floats and BFC boxes still avoid the margin box. Images as shapes are not supported.
- `@container`: size queries (width, height, inline-size, block-size, aspect-ratio, orientation, ranges, and/or/not, named containers) against `container-type`/`container-name` ancestors. `Engine::layout(host, root, w, h)` restyles and lays out repeatedly until container sizes settle (max 4 passes). Container query units (`cqw`, `cqh`, `cqi`, `cqb`, `cqmin`, `cqmax`) resolve against the nearest container's content box (`size` for both axes, `inline-size` for the inline one), else the viewport; a style that uses them makes `Engine::layout` settle container sizes as `@container` rules do. `style(--x)` and `style(--x: value)` queries (with `not`/`and`/`or`) test the computed custom properties of the nearest ancestor (any element; the one with the name, if given). `scroll-state()` needs `container-type: scroll-state`; since the engine scrolls nothing, `stuck: none`, `snapped: none` and `scrollable: none` hold and other states do not.
- Tables with `border-collapse: collapse`: shared edges resolve to the strongest border (hidden wins; then width, then style), split in half between the cells; outer edges give the whole border to the cell and the table has none. Row, row-group and column borders do not take part.
- Counters: `counter-reset/-increment/-set`, `counter()`, `counters()`, `attr()` in `::before`/`::after` content (computed in one document-order pass on first use; spec sibling scoping). Lists: `list-style-position: inside`, `start`, `reversed` and `value`. Tables: `table-layout: fixed` (with a specified width) and `<col>` widths. Flex `align-items: baseline` (row, first baseline). Not yet: (no collapsed-border merging at the table's outer edge half-widths: outer edges take the whole border and the table keeps none).
- Multi-column: `column-count`, `column-width`, `column-gap`, balanced columns (also with a height, unless `column-fill: auto` fills them in order), `column-rule`. Splits happen at line and box boundaries; boxes straddling a break keep their first-column rect. `column-span: all` splits the content into column sets with the spanner across them, also when the spanner sits deeper in blocks of the same formatting context (those blocks are cut around it, their borders and padding repeating on each piece); `break-before`/`break-after` (`column`, `page`, `always`...) force a column break and `break-inside: avoid` keeps a box in one column. `orphans` and `widows` (default 2) move a break within a paragraph so enough lines stay on each side; a line taller than a fixed column height (or the page) breaks inside its tallest multi-line inline-block, whose own lines then count for its `orphans` and `widows` (css-break-3 4.1); balancing grows the columns rather than break against them, and a fixed height breaks against them only when nothing else fits.
- `vertical-align` (sub, super, middle, `text-top`, `text-bottom`, `top`, `bottom`, lengths, %), `aspect-ratio`, `width: fit-content(<length>)`. `top`/`bottom` align a whole inline subtree to the line box, which grows to hold it.
- Paged media (`layout_pages`, `Engine::layout_pages`): `@page` rules with page names and `:first`, `:left`, `:right`, `:blank` (most specific wins, then the later rule; `@media`/`@supports` around them apply), `size` (lengths, A5-A3, B5, B4, JIS-B5/B4, letter, legal, ledger, `portrait`/`landscape`), page margins (percentages of the page size), and the sixteen margin boxes sized and placed as css-page-3 5.3 says, with `counter(page)` and `counter(pages)`. The document is laid out at the first page's area width and broken into pages as multi-column breaks into columns (line and box boundaries, `break-*`, orphans, widows); pages stack downwards (`PageOptions::gap` apart). A change of `page` forces a break, and a forced `left`/`right`/`recto`/`verso` break inserts a blank page when the next page has the wrong side. `position: fixed` boxes repeat on every page (placed against each page's area), and `counter(page)` follows the page context's `counter-reset` / `counter-increment` / `counter-set` of `page` (else one more per page). `@page` rules in `@layer` cascade by layer. An element on a named page whose area has another width is laid out at that width (its containing block changes by the difference, keeping the insets around it). Not yet: content of one element re-flowed when it runs onto pages of different widths, `marks`/`bleed`/`page-orientation`.
- Grid: explicit and implicit tracks (px, %, fr, auto, min/max-content, minmax, fit-content, repeat incl. auto-fill/fit), named lines and `grid-template-areas`, line/span/area placement, auto-placement (row/column, dense), gaps, justify/align items/self/content, auto margins on items (they take the free space and stop stretching). Subgrid takes the parent's track sizes and gaps (its items do not feed back into them). `align-self`/`align-items: baseline` lines items in a row up on their first baselines, and the row grows to hold them. `display: grid-lanes` (masonry) places items, in order, into the column lanes where they sit highest (ties within `fit-tolerance`, default 1em, go to the first lane); `grid-column` spans and definite lanes are honoured. With `grid-template-columns: none` and row tracks, the rows are the lanes: items take their fit-content width and stack from the inline start in the lanes where they sit furthest to the start (`grid-row` spans and definite lanes honoured, `align-self` within the lane); an intrinsic lane is sized by every item that could land in it. Not yet: `fr` with indefinite space is approximate, items with negative line numbers before the explicit grid.
- Tables: automatic layout with colspan/rowspan, border-spacing, captions, thead/tfoot ordering, vertical-align top/middle/bottom, specified cell widths (px and %). Cells with `vertical-align: baseline` (the default) share their row's first baseline. Row groups (`thead`, `tbody`, `tfoot`) get a box around their rows, so their backgrounds paint.
- List markers: outside and inside, numbered by the list's `start`, `reversed` and `value`; `::marker` styles the marker and its `content` replaces the `list-style-type` text (`none` removes it; `counter(list-item)` is the item's number). Generated content: counters and `attr()` in `::before`/`::after`; a block-level `::before`/`::after` (`display: block`, e.g. a clearfix) is its own block box with its margins, borders and background, and inline ones also show next to block children. An `inline-block` (or `inline-flex`...) one is an atom on the line, sized by its `width` or its text. Inline ones are inline boxes like a `<span>`; a `url()` in their `content` is an image of the size `LayoutHost::image_size(url)` reports, painted as an `Image` item. Not yet: images in block-level or inline-block generated boxes (their text only).

## Layout

`layout_document(host, engine.engine(), root, viewport_width, viewport_height)`
(`engine/css/src/layout/layout.h`) returns a box tree with absolute positions and, per inline
formatting context, line boxes with text runs. The host implements `LayoutHost`: the MatchDom plus
`first_node`/`next_node`/`is_text`/`text` (children including text) and
`measure_text(text, style)`, the width of a string in the style's font, optionally `metrics`
(ascent/descent). That one function is where your font stack plugs in. About 20 ms for 14,000
lines (2,000 paragraphs) with a trivial measurer, Release build.

## Painting

Inline boxes (`<span>`, inline `::before`) paint their backgrounds, borders and shadows: each line records an `InlineFragment` per inline box on it (`LineBox::inlines`, its border box around the font's ascent and descent), sliced where the box wraps (`box-decoration-break: slice`: the start edge on the first fragment, the end edge on the last; `clone` draws every fragment's edges).

Replaced elements (`Replaced` items: `rect` the content box) also carry `tile`, where their content goes after `object-fit` (fill, contain, cover, none, scale-down) and `object-position`, from the natural size `replaced_size` reported; the host clips it to `rect`.

`build_display_list(*layout_root)` (`engine/css/src/paint/display_list.h`) returns a flat list in
CSS painting order: `FillRect` (with corner radii), `Border` (per side width, style, color),
`BoxShadow` (outer and inset), `Text` (run, baseline, color, style; text shadows come first),
`TextDecoration` (the line rectangles, propagated from ancestors), `Image` and `Gradient` (one item per background layer, bottom layer first: the tile rectangle, repeat per axis, spacing for `space`, clipped to `rect` and its radii; gradients come resolved to geometry and sRGB stops, to interpolate in premultiplied sRGB), `PushClip`/`PopClip` (overflow), `PushOpacity`/
`PopOpacity`, `Outline`. Colors are sRGB bytes; lab, oklch, display-p3 and the other CSS color
spaces are converted. Stacking order follows z-index, positioned boxes and opacity contexts.
`build_display_list(root, sizer)` takes an optional callback that returns a background image's natural size, which `auto`, `cover` and `contain` need. Transforms, filters, blends and clip-paths are bracketed pairs: `PushTransform`/`PopTransform`
(a 4x4 column-major matrix in the coordinates of the items already drawn, origin applied; boxes with
`perspective` push the perspective matrix around their children; the children of a `preserve-3d`
context paint back to front in a BSP tree of their planes (a child that is itself `preserve-3d`, with no opacity, filter,
clip, mask or blending to flatten it, adds its own children to the same tree, painted inside its transform), a plane crossing another split into pieces,
each painted inside its own `PushShapeClip` polygon after its `PushTransform`), `PushFilter`/`PopFilter` (blur, brightness, contrast, grayscale, hue-rotate, invert,
opacity, saturate, sepia, drop-shadow, url), `BackdropFilter` (applied to what is behind the box),
`PushBlend`/`PopBlend` (`mix-blend-mode`), `PushShapeClip`/`PopClip` (`clip-path`: inset, circle,
ellipse, polygon; `path()` and `url()` are not clipped). `transform_matrix()` and
`transformed_bounds()` in `paint/transform.h` give hosts what hit testing needs. A host renders the list with any 2D library: fill, stroke, draw text, clip, a group alpha.

## Speed notes

Styles share values with their parent and with a global initial-value table, so an element
that declares little costs little. The rule set is indexed by id, class and tag of each rule's
rightmost compound. Pseudo-element rules are indexed apart, so an element's own cascade never sees them. Siblings with the
same cascade share one computed style. An ancestor Bloom filter (tags, ids and classes of the ancestors,
kept during the top-down walk) skips rules whose descendant / child compounds cannot match before the
matcher runs, and `:nth-child()` positions are cached for the pass. `::before`, `::after` and `::marker` are
computed with their element; the other pseudo-elements (`::selection`, `::placeholder`, `::first-line`...)
only when `pseudo_style()` asks for them. The display list reserves its items up front and moves them in.
`build/engine_bench [sections] [runs] [rules]` times a style pass, layout and painting.

## Animations and transitions

`Engine::set_time(ms)` sets the clock; `restyle()` / `layout()` then give the styles at that time, and
`animating()` says whether to ask again next frame. `@keyframes` (from/to/percentages, per-keyframe
`animation-timing-function`), `animation-*` (duration, delay, iteration-count incl. infinite, direction,
fill-mode, play-state, multiple animations) and `transition-*` (property lists, `all`, shorthands,
delay, reversing mid-flight from the displayed value) are supported, with `ease*`, `linear`,
`cubic-bezier()`, `steps()` and `linear()` easing. Animated values feed the cascade, so children
inherit them. Interpolated: numbers, same-unit lengths/percentages, colors (sRGB), and lists/functions
of the same shape (transform functions, shadows). Others flip at 50% in animations and don't
transition, unless `transition-behavior: allow-discrete`: then they flip at 50%, except `display` and
`content-visibility`, which keep the visible value for the whole transition. `@starting-style` rules give
an element that appears (first styled, or leaving `display: none`) the style its transitions start from.
Scroll and view timelines run too (see the scroll-driven animations note above).
`animation-composition: add | accumulate` combines each keyframe value with the underlying one (the base value, or what the animations before it in the list set): numbers and same-unit lengths add, colors add per channel, transform lists append (`add`) or sum matching functions' arguments (`accumulate`); other values replace. `@keyframes` inside `@media` / `@supports` count where the condition holds. Events: after each restyle `StyleEngine::take_animation_events()` (`Engine::take_animation_events`, C `veyra_next_event`) gives the `animationstart`, `animationiteration`, `animationend`, `animationcancel`, `transitionrun`, `transitionstart`, `transitionend` and `transitioncancel` that happened, with the element, the animation or property name and `elapsedTime`; the host dispatches them. An event is noticed at the restyle that crosses it (not at its exact time).

## Resources the sheets ask for

`Engine::imports()` lists the `@import`s (url, media query list, supports() text, layer) and
`Engine::font_faces()` the `@font-face` rules (family, `src` list of `url()`/`local()` with `format()`,
weight/stretch/style ranges, `unicode-range`, `font-display`, metric overrides). The engine fetches
nothing: load each import, resolve its url against the importing sheet, and `add_stylesheet` it in order
before the importing sheet. `face_covers(face, code_point)` tests `unicode-range`.

## Masks, border images, sticky

- `mask` / `mask-image` / `-webkit-mask*`: the display list brackets the element with `PushMask`, the mask layers
  (`Image`/`Gradient` items, like backgrounds), `MaskContent`, the content, `PopMask`. The host draws the layers
  into an alpha buffer and multiplies the content by it. Each layer starts with a `MaskLayer` item, bottom layer
  first: `text` is its `mask-mode` and `blend` its `mask-composite` operator (`add`, `subtract`, `intersect`,
  `exclude`) with the layers below; a host that ignores them draws the layers over each other (`add`).
  `PushMask.blend` still holds the first layer's mode. `mask-clip` is `border-box` only.
- `border-image`: a `BorderImage` item replaces the `Border` one. `border_image` holds slice (fraction of the image
  or image px), edge widths (negative: use the slice size), outset and repeat for the host's nine-piece draw.
- `position: sticky`: `apply_sticky(root, scrollport)` shifts sticky boxes for a scroll position (viewport scroller
  only); rebuild the display list after.

## Restyling less

`Engine::restyle_subtree(el)` (C: `veyra_restyle_subtree`) recomputes just `el` and what is under it, against its
parent's existing style. Use it when only that element's classes, attributes or states changed; a change that
sibling selectors (`+`, `~`, `:nth-child`) or `:has()` can see needs the parent restyled instead. Transitions
and animations on the rest of the tree keep running.
