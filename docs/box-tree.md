# Stage 2: the box tree (plan)

Stage 1 gives every element a computed style. Stage 4 will port Blink's
LayoutNG algorithms (block, inline, flex, grid, tables), and they need a tree
of boxes to lay out: which boxes exist, what kind each is, which are
anonymous, and what generated content they hold. Stage 2 builds that tree.
Nothing is drawn by it yet: the old layout keeps rendering until Stage 4.

Written 2026-11-02, before any code. The order of work is at the end.

## What we may use

| part | source | licence |
|------|--------|---------|
| box-tree construction: anonymous boxes, `display: contents`, pseudo-elements, `::first-letter`, buttons, table fix-up | Ladybird `LibWeb/Layout/TreeBuilder.cpp` at 41ebdb39125d (the last C++ revision) | BSD-2 |
| blockification, `display` fix-ups | css-display-3 2.7 and appendix B, CSS 2 9.7 (Blink's `style_adjuster.cc` is LGPL) | spec |
| anonymous boxes, whitespace-only text | CSS 2 9.2, css-display-3 2.5, css-text-3 4 | spec |
| block-in-inline, the shape LayoutNG reads | Blink `inline/inline_items_builder.cc` (`AppendBlockInInline`), `block_node.cc`, `inline/inline_node.cc` | BSD-3 |
| counters' scopes | Blink `css/counters_attachment_context.cc`, `css/style_containment_scope.cc` | BSD-3 |
| list markers | Blink `layout/list/list_marker.cc`, `layout_list_item.cc`, `layout_*_list_marker.cc` | BSD-3 |
| counter styles' algorithms and the predefined styles | css-counter-styles-3 (Blink's `counter_style.cc` is LGPL; `counter_style_map.cc` is BSD) | spec / BSD-3 |
| text inputs' inner boxes | Blink `layout/forms/layout_text_control_single_line.cc`, `_multi_line.cc`, `_inner_editor.cc` | BSD-3 |
| fieldset and legend | Blink `layout/forms/layout_fieldset.cc` | BSD-3 |
| presentational hints (`<td width>`, `<font color>`...) | the HTML spec's Rendering section (15.3), checked against `engine/layout/src/quirks/presentational.c` | spec / ours |

Blink's tree classes themselves (`LayoutObject`, `LayoutBox`, `LayoutInline`,
`LayoutText`, `LayoutBlock`, `LayoutReplaced`, `LayoutImage`,
`LayoutCounter`, `LayoutQuote`) are LGPL. Our `Box` is our own design, but
its accessors are named after the subset of `LayoutObject` that LayoutNG's
BSD files call (`IsInline()`, `ChildrenInline()`, `IsFloating()`,
`IsOutOfFlowPositioned()`, `IsAtomicInlineLevel()`, `IsBlockInInline()`,
`FirstChild()`, `NextSibling()`, `Style()`...), so that Stage 4's ports read
naturally.

`scripts/fetch_reference.sh` fetches only `LibWeb/CSS/` of the C++ Ladybird
revision. Step 0 adds `LibWeb/Layout/` (and `LibWeb/DOM/Node.cpp` if the
builder needs it).

## Where it lives

```
engine/css/src/
  style/          the document's style pass (new)
    style_engine.{h,cc}    cascade + compute for the whole tree, top-down
    hints.cc               presentational hints, as a cascade origin
    adjust.cc              blockification and display fix-ups (in compute)
  box/            the box tree (new)
    box.h                  Box, BoxKind, the accessors LayoutNG uses
    box_tree.{h,cc}        BoxTree: owns the boxes, node -> box map
    builder.cc             DOM + styles -> boxes (after Ladybird's TreeBuilder)
    anonymous.cc           anonymous block and inline wrappers, block-in-inline
    tables.cc              css-tables-3 fix-up
    generated.cc           ::before/::after content, quotes, attr(), images
    counters.cc            counter scopes (counters_attachment_context port)
    counter_styles.cc      css-counter-styles-3: predefined styles, @counter-style
    markers.cc             ::marker and list items (list_marker port)
    replaced.cc            img, video, canvas, iframe, embed, object, svg
    controls.cc            form controls as boxes
    dump.cc                the tree as text, for tests and debugging
  tests/
    style_engine.cc, box_tree.cc, counters.cc, counter_styles.cc,
    controls.cc ... (golden dumps)
```

One library still (`aperture_css`). The box tree depends on `doc` (the DOM)
and on the style code; layout (Stage 4) will depend on it.

## Step 1: the document style pass

Today only the tests run cascade + compute over a document. The browser's
bridge runs the cascade alone, for the old layout. The box tree needs a
computed style for every element and every pseudo-element that exists.

`StyleEngine` (ours):

- Walks the DOM top-down once per update, with the ancestor bloom filter,
  each element's `TreePosition`, the parent's direction, and a
  `ContainerLookup` over the styles computed so far. This is the hand-off
  `@container` has been waiting for.
- For each element, `resolve_style()`, then `compute_style()`. Then, for
  each pseudo-element some rule styles (`RuleSet::styles_pseudo()`), the same
  with the element's style as parent: `::before`, `::after`, `::marker`,
  `::first-letter`, `::first-line` (kept for inline layout),
  `::placeholder`, `::file-selector-button`, `::backdrop`. `::marker`
  always exists for list items, styled or not.
- Holds the results in a map from `ap_node` to `ElementStyles` (the element
  and its pseudo-elements). Shared `ComputedStyle`s keep memory down: an
  element with no declarations of its own shares the parent's inherited
  values already.
- Keeps the `RuleSet`, `PropertyRegistry` and `FunctionRegistry` across
  updates, rebuilt only when a sheet changes. That's the ~8 ms the cascade
  benchmark leaves on the table.
- Presentational hints (`hints.cc`) become declarations in the cascade with
  the author origin and zero specificity, before every author rule, as the
  HTML spec says: `bgcolor`, `width`/`height` on tables, cells and images,
  `align`, `valign`, `border`, `cellpadding`, `cellspacing`, `<font>`,
  `hidden`, `<body text link>`... The old layout's
  `quirks/presentational.c` is the list to match.

Adjustments made while computing (`adjust.cc`, from css-display-3 2.7, its
appendix B, and CSS 2 9.7):

- Blockification: the root element, floats, absolutely positioned boxes,
  and flex and grid items (children of a flex or grid container) get the
  block-level equivalent of their `display` (`inline` -> `block`,
  `inline-flex` -> `flex`, `inline-table` -> `table`...).
- `float` computes to `none` for absolutely positioned boxes.
- `display: contents` computes to `none` on replaced elements and form
  controls (appendix B), and on the root it computes to `block`.
- `position: sticky`, `display: list-item` on `<li>` and the like come from
  the UA sheet; nothing special here.

Done when: `StyleEngine` styles every WPT page under ASan without a crash.
A test checks that its styles equal those of the per-element test drivers.
On the 5,425-element benchmark page, a full pass (cascade + compute) takes
less than twice the cascade alone.

## Step 2: boxes

```
struct Box {
    BoxKind kind;
    Box *parent, *first_child, *last_child, *prev, *next;
    const ap_node *node;                  /* nullptr: anonymous */
    std::optional<PseudoElement> pseudo;  /* ::before, ::marker... */
    std::shared_ptr<const ComputedStyle> style;
    uint32_t flags;                       /* Inline, ChildrenInline, Anonymous,
                                             BlockInInline, Floating,
                                             OutOfFlow, AtomicInline ... */
    /* per kind, in a union or a side table: text, replaced data, table
       spans, control state */
};
```

Kinds, after the LayoutNG classes they'll be laid out by:

| kind | what makes it |
|------|---------------|
| `View` | the initial containing block, the root's parent |
| `BlockFlow` | `block`, `flow-root`, `inline-block`, `list-item`, table cells' and captions' contents, anonymous blocks |
| `Inline` | `inline` elements, `::first-letter` |
| `Text` | text nodes, generated strings, counters and quotes once resolved |
| `LineBreak` | `<br>`, `<wbr>` (a break opportunity) |
| `FlexibleBox`, `Grid` | `flex`, `inline-flex`, `grid`, `inline-grid`, `grid-lanes` |
| `Table`, `TableSection`, `TableRow`, `TableCell`, `TableColumn`, `TableCaption` | the table displays, after fix-up |
| `ListMarker` (inside, outside) | `::marker` |
| `Replaced` (image, canvas, video, iframe, embed, svg) | replaced elements, `content: url()` |
| `TextControl` (single, multi line), `Button`, `Fieldset` | form controls, `<fieldset>` |
| `Ruby`, `RubyText` | `ruby`, `ruby-text` (laid out as inline at first) |

`BoxTree` owns the boxes (an arena: the tree is rebuilt whole per update
for now) and maps each `ap_node` to its first box. `ap_page_node_at`,
`ap_page_node_rect` and the other shell queries will need this map.

## Step 3: building the tree

`builder.cc`, after Ladybird's `TreeBuilder::update_layout_tree`, walking the
DOM with the styles from Step 1:

- `display: none`: no boxes for the element or its subtree.
  `display: contents`: no box, its children go to its parent (text in it
  styled by an anonymous inline with the element's inherited style, as
  Ladybird's `display_contents_text_needs_style_wrapper`).
- Each element gets the box its outer and inner `display` name, inserted
  where the anonymous-box rules say:
  - A block container's in-flow children are either all block-level or all
    inline-level. When both appear, runs of inline-level children get an
    anonymous `BlockFlow` (CSS 2 9.2.1.1; Ladybird's `insertion_parent_for_*`).
  - A block-level box inside an inline box stays inside it, wrapped in an
    anonymous `BlockFlow` marked block-in-inline. That's how LayoutNG lays
    it out (`InlineItem::kBlockInInline`), rather than splitting the inline
    in two as CSS 2 describes.
  - Floats and absolutely positioned boxes stay where they are in the tree
    (LayoutNG places them from their containing block). They count as
    neither block- nor inline-level for the rule above.
  - Flex and grid containers: each in-flow child is an item; contiguous
    text is wrapped in an anonymous block item, whitespace-only text is
    dropped (css-flexbox-1 4, css-grid-2 6).
- Whitespace-only text nodes are dropped where they can't render: between
  block-level siblings, at the start and end of block containers whose
  children are blocks, and inside table structure (css-text-3 4, CSS 2
  9.2.2.1, Ladybird's `is_ignorable_whitespace`). Collapsing whitespace
  inside text is inline layout's job (Blink's `InlineItemsBuilder`).
- Anonymous boxes get a style made by `anonymous_style(parent, display)`
  (new, in `compute/`): the parent's inherited properties, the rest
  initial, `display` as given.

Done when: golden dumps match for the CSS 2 9.2 and css-display-3 examples,
written as tests. Every WPT page builds a tree under ASan, and a checker
asserts the invariants (block-or-inline children, parent and sibling links,
every element with a box mapped).

## Step 4: tables

css-tables-3 3.3 "fix-up", as Ladybird's `fixup_tables`: remove irrelevant
boxes (whitespace, children of columns), generate missing wrappers (rows
around cells, sections around rows, tables around stray table-internal
boxes), and table-wrapper boxes for captions. Column spans and row spans are
read into the box (`colspan`, `rowspan`, `span` attributes, clamped as the
HTML spec says).

Done when: the CSS 2 17.2.1 and css-tables-3 fix-up examples dump as their
specs draw them.

## Step 5: generated content, counters, list markers

- `::before`/`::after`: a box when `content` computes to something other
  than `none`/`normal`. Its children come from the content list: strings ->
  `Text`; `attr()` -> `Text`; `url()`/images -> `Replaced`; `counter()`,
  `counters()` -> `Text` once counters are known; quotes from `quotes` and
  the nesting depth. `content: url(...)` on an element replaces its
  children (Ladybird's `create_content_replacement_if_needed`).
- Counters: one pass in tree order over boxes that exist (css-lists-3 4:
  `counter-reset`, `counter-set`, `counter-increment`, the implicit
  `list-item` counter, `reversed()`, style containment's scopes). Port of
  `counters_attachment_context.cc` and `style_containment_scope.cc`.
- Counter styles: the predefined ones (`decimal`, `disc`, `circle`,
  `square`, the roman, alpha, greek, CJK, ethiopic... styles of
  css-counter-styles-3 6/7), the algorithms (cyclic, fixed, symbolic,
  alphabetic, numeric, additive), `pad`, `range`, `negative`, `fallback`,
  `speak-as`, and `@counter-style` rules from the `RuleSet` (they parse
  already). `symbols()`, too.
- `::marker` for `display: list-item`: outside or inside by
  `list-style-position`, its content from `content` if set, else
  `list-style-image`, else the counter style's text with its suffix (port of
  `list_marker.cc`).
- `::first-letter`: an `Inline` box around the first letter's text, split
  off the first text box (css-pseudo-4 2.2; Ladybird's
  `create_first_letter_wrapper_if_needed`). `::first-line` needs line
  breaking, so it stays a style that inline layout applies.

Done when: WPT's css-lists and css-counter-styles tests that only check text
(`getComputedStyle`, counter values) pass through the dump. The
counter-style algorithms match the spec's examples.

## Step 6: replaced elements and form controls

- Replaced: `<img>` (natural size from the host's image callback, as
  `ap_layout_config.image` today; a broken image with `alt` becomes an
  inline with the alt text, as browsers do), `<video>`, `<canvas>`,
  `<iframe>`, `<embed>`, `<object>` (fallback content when it has nothing
  to show), inline `<svg>` (handed to the host as the old layout does).
- Form controls as ordinary CSS boxes, styled by the UA sheet (Ladybird's
  `Default.css` already has their rules):
  - text-like `<input>`s and `<textarea>`: `TextControl` around an inner
    editor block holding the value or the `::placeholder` (Blink's
    `layout_text_control_*` and `_inner_editor`, BSD);
  - `<button>` and button `<input>`s: `Button`, an anonymous inner block
    centring its content (Ladybird's `wrap_in_button_layout_tree_if_needed`);
  - checkbox, radio, range, color, progress, meter: atomic boxes whose look
    comes from `appearance`, with a fixed natural size;
  - `<select>`: a `Button`-like box showing the selected option's text and
    the arrow (a list box when `multiple` or `size > 1`);
  - `<input type=file>`: `::file-selector-button` plus the file name text.
- `<fieldset>`/`<legend>`: Blink's `layout_fieldset.cc` (BSD) shape, an
  anonymous content box under the rendered legend.

Done when: the old layout's `control_box()` cases each have a dump test.
A page of every control builds without falling back to anything.

## Step 7: tools and wiring

- `dump.cc`: the tree as indented text (kind, element or pseudo,
  anonymous, display, a few flags, text in quotes), like Blink's
  `ShowLayoutTree`. `AP_CSS_BOXTREE=1` makes the browser print it after
  each load. A `vortex boxtree page.html` command does the same headless.
- The bridge: with the `StyleEngine` in place, the old layout's cascade can
  take its `ContainerLookup`, so `@container` starts working in the browser
  before Stage 4 (computed sizes only, as in the tests).
- `VORTEX_CSS=new` (the CMake option `docs/css-engine.md` promises) is
  added in Stage 4, when there's a layout to switch to. Until then the box
  tree runs beside the old layout only when asked (`AP_CSS_BOXTREE`), so
  pages cost nothing extra.

## Not in Stage 2

- Incremental updates: the tree is rebuilt whole on each update, as the old
  layout does today. `BoxTree`'s node map and per-box dirty bits leave room
  for Blink-style partial rebuilds later.
- Shadow trees: only chirp's JavaScript DOM has shadow roots. The flat tree
  (slots, `:host`, `::part`) needs the C document to mirror them first.
- Fragmentation (columns, pages), `::first-line` (inline layout),
  `content-visibility`, the top layer and `::backdrop` boxes (dialogs and
  popovers, with the top layer), MathML.

## Order of work, and how we'll know

1. Step 0: fetch Ladybird's C++ `LibWeb/Layout/`; licence notes in
   `engine/css/LICENSE.ladybird` (already there).
2. Step 1, style pass and adjustments: the biggest risk to speed, so it
   comes first and gets the benchmark.
3. Steps 2-3, boxes and the builder: the core.
4. Step 7's dump and invariant checker: built alongside Steps 2-3, since
   every later step tests through them.
5. Step 4, tables.
6. Step 5, generated content, counters, markers.
7. Step 6, replaced elements and controls.
8. The `@container` hand-off to the bridge.

Each step is its own commits, with its tests ratcheted the way the WPT
counts are. The score table in `docs/conformance.md` doesn't move in
Stage 2 (nothing is drawn by the new engine yet); the WPT computed-value
count may rise a little, from presentational hints and blockification.

## Open questions

- Form controls' look: Chrome-like defaults from the UA sheet (the plan as
  written), or Niveus-styled controls? It only changes the UA sheet's rules,
  not the boxes, so it can be decided late.
- Counter styles: write the predefined ones from css-counter-styles-3 by
  hand (planned), or embed the spec's `@counter-style` sheet
  (W3C Software and Document License, permissive) and parse it at startup?
- Presentational hints as a cascade origin (planned, as the HTML spec
  describes) also changes what the old layout sees through the bridge.
  Keep the old layout's own hint code until Stage 6 deletes it, or switch
  it over in Step 1?
