# Deferred: what was left for later, on purpose

One list of everything the CSS engine's stages put off, so nothing gets lost
in the stage docs ([css-engine.md](css-engine.md), [box-tree.md](box-tree.md)).
Strike an item when it's done; add one whenever something is skipped.

## Needs layout (Stage 4)

- Resolved values that are used values: `getComputedStyle` widths, margins,
  paddings and insets in px, `transform-origin` and `perspective-origin`,
  grid tracks (`*-withcontent.html`), `anchor()`/`anchor-size()` positions.
- `@container` sizes from layout (now: only fixed `width`/`height`), and
  `cq*` units from real containers.
- `::first-line` (needs line breaking).
- Broken images' alt text (needs the image loader's state).
- Font metrics for `ex`, `ch`, `cap`, `ic` (css-values-4 fallbacks for now)
  and `font-size-adjust: from-font` (0.5 / 1 for now). Stage 3 brings metrics.

## Style (Stage 1 leftovers)

- `random()`, `random-item()`: a moving draft (WPT wants UA-generated keys).
- `style()` range queries, in `if()` and `@container` (a newer draft).
- `@custom-media`: a test-only flag in Chrome; parsed as an unknown at-rule.
- `@container` inside an `@function` body.
- `CSS.registerProperty()` (chirp's JavaScript side).
- Shadow DOM in selectors and the box tree (`:host`, `::slotted()`,
  `::part()`, the flat tree): only chirp's JS DOM has shadow roots; the C
  document has to mirror them first.
- `vertical-align` as a shorthand (the old layout reads the longhand: do it
  at the switch-over).
- `palette-mix()` hue-method serialization (WPT's expectations look swapped).
- `path()` made absolute in computed values.
- Math in `cubic-bezier()` arguments (`sibling-index()` there).
- Presentational hints for `<body link vlink alink>` (they style links, not
  the body).
- `revert` from a presentational hint should skip the hint origin.
- Visited-link colors in computed styles (the style pass computes the
  unvisited style only).
- Container style queries with `var()` in the queried value.

## Box tree (Stage 2 leftovers)

- Counter styles defined by algorithm only: the longhand CJK ones,
  `ethiopic-numeric` (fall back to `cjk-decimal`).
- `reversed()` counters without a value, outside `<ol reversed>`.
- `quotes: auto` per language (English quotes for now).
- `::backdrop` and the top layer (dialogs, popovers).
- Incremental rebuilds (the tree is rebuilt whole per update).
- MathML, `content-visibility`, fragmentation (columns, pages).
- Ruby laid out as inline boxes only.
- `<input>` types with their own UI (date, color pickers): plain text boxes.

## Old engine (delete at the switch-over, Stage 6)

- `engine/prism`, `engine/layout/src/layout.c` and friends,
  `quirks/presentational.c`, the cascade bridge's Prism contract.
