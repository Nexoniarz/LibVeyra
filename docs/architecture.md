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
| tokenizer, parser | `src/parser` | CSS Syntax Level 3 tokens and rules (style rules, nesting, every at-rule the engine uses: `@media`, `@supports`, `@layer`, `@container`, `@scope`, `@starting-style`, `@keyframes`, `@property`, `@function`, `@counter-style`, `@font-face`, `@import`, `@page` and its margin rules). Error recovery as the spec says. |
| value grammars | `src/values` | One grammar per property (every known property but `page-orientation`), shorthand expansion, math functions (`calc()`, `min()`, trigonometry...), colors (all CSS Color 4/5 spaces, `color-mix()`, relative colors), gradients, shapes. `parse_declaration` is the entry point. |
| properties, keywords | `src/properties`, `src/values/keywords.gen.*` | Generated from Blink's property list and the W3C data by `scripts/gen_*.py`. |
| selectors | `src/selectors` | Selectors Level 4 parsing, specificity, serialization and right-to-left matching, including `:is/:where/:not/:has`, `:nth-*(of S)`, `&`, `::part()`, `::slotted()`, `:host()`; the ancestor Bloom filter (`bloom.h`). |
| cascade | `src/cascade` | Origins, `!important`, `@layer`, `@scope`, nesting, custom properties with `var()` substitution, registered properties, `@function`, logical-to-physical mapping. The `RuleSet` indexes rules by id, class, tag and pseudo-element and records each rule's ancestor hashes. |
| computed values | `src/compute` | `compute_style`: inheritance, `em/rem/vw/cq*...` to px, `calc()` folding, colors to sRGB, `light-dark()`. Styles share storage with their parent and a global initial table. |
| style engine | `src/style` | Whole-tree and subtree restyle, user-agent sheet, presentational hints, `@font-face`/`@import` collection, animations, transitions, scroll timelines and triggers (`Animator`, `timeline.cc`), lazily computed pseudo-element styles. |
| layout | `src/layout` | Block (margin collapsing, floats and shapes, clear), inline (UAX #14 line breaking in `linebreak.cc`, dictionary word breaking and hyphenation in `dictionary.cc`, UAX #9 bidi in `bidi.cc`, justification, `vertical-align`, inline box fragments), flex, grid (subgrid, lanes), tables, multi-column, positioned and sticky boxes, vertical writing modes and orthogonal flows, `@container` sizes, generated content and markers; paged media (`pages.cc`: page selectors, sizes, margin boxes; `layout_pages` fragments the document into pages). |
| paint | `src/paint` | The display list: backgrounds, gradients, borders, `border-image`, shadows, text, decorations, outlines, inline box fragments, replaced content with `object-fit`, clips, opacity, transforms (with `preserve-3d` ordered in a BSP tree), filters, blend modes, masks, clip-paths, stacking order. |
| facade | `src/veyra.cc`, `src/veyra_c.cc`, `include/veyra` | `veyra::Engine` for C++ hosts; `veyra_c.h` for C hosts: styles, events, layout, paged layout and the display list as plain C structs. |

`src/box` holds an older stand-alone box-tree module that is not built; layout builds its boxes directly.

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

Release build, one core (`build/engine_bench` and the timings the tests print):

- Full style pass: about 2 µs per element (20,500 elements, 800 rules).
- Layout of 2,000 paragraphs (14,000 lines) with a trivial text measurer: about 30 ms.
- Subtree restyle (`restyle_subtree`) recomputes only the affected part.

What makes it fast:

- **Rule indexing:** rules are indexed by the rightmost compound's id/class/tag (and pseudo-element), so an
  element looks at a handful of candidates.
- **Ancestor Bloom filter:** a counting Bloom filter of the ancestors' tags, ids and classes, kept during the
  top-down walk, rejects descendant and child selectors before the matcher runs.
- **Caches and sharing:**
  - `:nth-child` positions are cached for the pass.
  - Siblings with identical cascades share one computed style.
  - Computed styles are arrays of pointers shared with the parent and a global initial-value table.
  - Custom-property maps are shared when an element declares none.
- **Lazy work:** pseudo-elements that layout does not need (`::selection`, `::placeholder`, `::first-line`...)
  are computed only when asked for; Thai, Lao, Khmer and Myanmar word lists are decoded the first time such
  text appears.
- **Painting:** the painter reserves its list and moves items into it.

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
- Generated Unicode data (`layout/linebreak.gen.inc`, from the UCD by `scripts/gen_linebreak.py`) and the
  word lists (`layout/dictionaries.gen.inc`, from ICU by `scripts/gen_dictionaries.py`) are under the Unicode
  License V3 (`engine/css/LICENSE.unicode`); the American English hyphenation patterns
  (`layout/hyphenation.gen.inc`, from hyph-utf8) keep their own copying notice in the file.


## Layout of the repository

```
CMakeLists.txt            library, install rules, tests, WPT runner
cmake                     package config and pkg-config templates
engine/css/include/veyra  public headers (C++ and C)
engine/css/src            the engine, one directory per stage (table above)
engine/css/tests          unit tests; tests/wpt has the WPT runner
engine/css/bench          benchmarks (engine_bench: style, layout and paint over a generated page)
scripts                   generators (properties, keywords, Unicode line breaking, dictionaries); WPT scripts
docs                      this documentation
```
