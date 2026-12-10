# Architecture

LibVeyra is a CSS engine in C++20: it turns style sheets plus a read-only view of a document tree into
computed styles, a box tree with positions, and a flat list of drawing commands. It does not parse HTML,
run script, load resources or draw pixels; those belong to the host (see [embedding.md](embedding.md)).

Design rules: C++20 and the standard library only, no RTTI, no exceptions, and a fast path everywhere a page
can make it hot.

## The pipeline

```
 CSS text ──► tokenizer ──► parser ──► value grammars ──► RuleSet (indexed)
                                                              │
 host DOM (MatchDom) ──► selector matching ──► cascade ──► compute_style ──► ComputedStyle
                                                                                  │
 host fonts (LayoutHost::measure_text) ──────────────────────────► layout ──► LayoutBox tree
                                                                                  │
                                                                                  ▼
                                                                    paint ──► DisplayList
```

| stage | directory | what it does |
|---|---|---|
| tokenizer, parser | `src/parser` | CSS Syntax Level 3 tokens and rules (style, `@media`, `@supports`, `@layer`, `@container`, `@keyframes`, `@font-face`, `@import`, nesting). Error recovery as the spec says. |
| value grammars | `src/values` | One grammar per property (every known property but `page-orientation`, an `@page` descriptor), shorthand expansion, math functions (`calc()`, `min()`, trigonometry...), colors (all CSS Color 4/5 spaces, `color-mix()`, relative colors), gradients, shapes. `parse_declaration` is the entry point. |
| properties, keywords | `src/properties`, `src/values/keywords.gen.*` | Generated from Blink's property list and the W3C data by `scripts/gen_*.py`. |
| selectors | `src/selectors` | Selectors Level 4 parsing, specificity, serialization and right-to-left matching, including `:is/:where/:not/:has`, `:nth-*(of S)`, `&`, `::part()`, `::slotted()`, `:host()`. |
| cascade | `src/cascade` | Origins, `!important`, `@layer`, nesting, custom properties with `var()` substitution, logical-to-physical mapping. The `RuleSet` indexes rules by id, class, tag and pseudo-element. |
| computed values | `src/compute` | `compute_style`: inheritance, `em/rem/vw/...` to px, `calc()` folding, colors to sRGB, `light-dark()`. Styles share storage with their parent and a global initial table. |
| style engine | `src/style` | Whole-tree and subtree restyle, user-agent sheet, presentational hints, `@font-face`/`@import` collection, animations and transitions (`Animator`). |
| box tree | `src/box` | Anonymous boxes, `display: contents`, generated content, table fix-up, counters. |
| layout | `src/layout` | Block (margin collapsing, floats, clear), inline (line breaking, `text-transform`, spacing, `overflow-wrap`, `vertical-align`), flex, grid, tables (automatic and fixed layout, collapsed borders), bidi reordering, vertical writing modes, subgrid, multi-column, positioned and sticky boxes, `aspect-ratio`, `@container` sizes. |
| paint | `src/paint` | The display list: backgrounds, gradients, borders, `border-image`, shadows, text, decorations, outlines, clips, opacity, transforms, filters, blend modes, masks, clip-paths, stacking order. |
| facade | `src/veyra.cc`, `include/veyra` | `veyra::Engine` for C++ hosts, `veyra_c.h` for C hosts. |

## The host boundary

The engine holds no DOM. A host implements two small interfaces and gives them element handles
(`const void *`):

- `MatchDom` (`src/selectors/match.h`): parent, siblings, first child, tag, id, classes, attributes,
  optional state bits.
- `LayoutHost` (`src/layout/layout.h`): `MatchDom` plus text nodes and `measure_text(text, style)`.
  That one function is where the host's font stack plugs in.

Everything else (loading sheets, images and fonts, painting, input, scheduling) stays outside.

## The value model

A property value is a tagged `Value` (`src/values/value.h`): keyword, numeric with a unit, string, URL,
color, function, list, pair, and so on, with `serialize()` giving CSS text. Keywords are ids from a
generated table, so comparing and switching on them is cheap. `parse_declaration(property, tokens)` returns
the longhands a declaration sets, or nothing when the value is invalid; the parser can use it as its
validity check (`check_declaration`), so invalid declarations are dropped the way browsers drop them.

## Performance notes

Release build, one core:

- Full style pass: about 8 µs per element (20,500 elements, 800 rules). Siblings whose cascades are identical
  (same declarations, same parent) share one computed style; each parent remembers its last 16 distinct ones.
- Layout of 2,000 paragraphs (14,000 lines) with a trivial text measurer: about 30 ms.
- Subtree restyle (`restyle_subtree`) recomputes only the affected part.

What makes it fast: rules are indexed by the rightmost compound's id/class/tag (and pseudo-element) so an
element looks at a handful of candidates; computed styles are arrays of pointers shared with the parent and a
global initial-value table; custom-property maps are shared when an element declares none; keywords are ids from a generated table; the cascade sorts only the rules that matched. Next on the list: an ancestor bloom
filter for descendant selectors and sharing styles between matching siblings.

## Provenance and licences

Large parts follow public specifications and are written against them. Where the structure of a
[Blink](https://chromium.googlesource.com/chromium/src/+/main/third_party/blink/) file helps (the tokenizer,
the value parsers, the selector parser), the C++ is re-expressed on this project's own types, and the source
path and revision are named in the file's header. Blink revision `281b1cd8e528` is the pinned reference.

Rules:

- Only BSD-licensed upstream files are used as a reference for ported code. Blink's LGPL files
  (`layout_box`, `layout_object`, `style_resolver`, `css_selector`, `selector_checker`, `computed_style`) are
  never used, not even transcribed; the equivalents here are original.
- No Chromium infrastructure (WTF, Oilpan, Skia) is brought in.
- Third-party notices are in `engine/css/LICENSE.chromium` and `engine/css/LICENSE.w3c`.


## Layout of the repository

```
CMakeLists.txt            library, tests, WPT runner
engine/css/include/veyra  public headers (C++ and C)
engine/css/src            the engine, one directory per stage (table above)
engine/css/tests          unit tests; tests/wpt has the WPT runner
engine/css/bench          micro-benchmarks
scripts                   generators for the property/keyword tables; WPT scripts
docs                      this documentation
```
