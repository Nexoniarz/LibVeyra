# LibVeyra

**A complete, embeddable CSS engine in C++20, with a C99 API.**

LibVeyra takes style sheets and a read-only view of your document tree and gives back everything a browser's
style and layout engine would: computed styles, positioned boxes, and a flat, ordered list of drawing commands
you can render with any 2D library. It does not parse HTML, run script or draw pixels, so it fits a browser, a
GUI toolkit, an e-book reader, a PDF generator or a game UI without dragging a whole web engine along.

- **Modern CSS, end to end.** Selectors 4 with `:has()`, nesting, cascade layers, `@scope`, container queries,
  `@property`, `@function`, CSS Color 5, grid with subgrid and grid lanes, scroll-driven animations and
  triggers, paged media with margin boxes, vertical writing modes, full Unicode bidi and line breaking.
- **Fast.** About 2 µs per element for a full style pass (20,500 elements, 800 rules) thanks to rule indexing,
  an ancestor Bloom filter, style sharing and lazy pseudo-elements; about 30 ms to lay out 14,000 lines.
- **Small and self-contained.** C++20 and the standard library only: no RTTI, no exceptions, no third-party
  runtime dependencies. Builds as a static or a versioned shared library.
- **Two front doors.** A C++ facade (`veyra::Engine`) and a plain C API (`veyra_c.h`) that covers styles,
  layout, paged layout and the display list, for C99 hosts such as the Loguia toolkit.
- **Tested.** 18 unit and integration test programs, an ASan/UBSan build, and a runner for the CSS parsing
  tests of web-platform-tests (96.6% agreement on 8,822 cases, see [docs/wpt.md](docs/wpt.md)).

## What it implements

| area | |
|---|---|
| syntax | CSS Syntax 3 tokenizer and parser with error recovery; nesting; `@media`, `@supports`, `@layer`, `@container`, `@scope`, `@starting-style`, `@keyframes`, `@property`, `@function`, `@counter-style`, `@font-face`, `@import`, `@page` with margin rules |
| selectors | Selectors 4: all combinators, attributes with case flags, `:is()` `:where()` `:not()` `:has()`, `:nth-*(An+B of S)`, `&`, `:scope`, `:lang()`, `:dir()`, state pseudo-classes, `::part()`, `::slotted()`, `:host()`, pseudo-elements |
| values | every property in the platform's list (but `page-orientation`) with its full grammar, all shorthands, `calc()` and every math function, `var()`, `attr()`, custom functions, CSS Color 4/5 (all color spaces, `color-mix()`, relative colors, `light-dark()`), gradients, basic shapes, images |
| cascade | origins, `!important`, cascade layers, `@scope` proximity, nesting, custom properties and registered properties (`@property` syntax checking, typed interpolation), logical properties, inheritance |
| text | Unicode bidi (UAX #9: embeddings, overrides, isolates, bracket pairs); line breaking (UAX #14, Unicode 16 data) with `line-break` and `word-break`; dictionary word breaking for Thai, Lao, Khmer and Myanmar; hyphenation (`hyphens: auto` with TeX patterns, soft hyphens); `text-align: justify`, `text-align-last`, `text-overflow`, `line-clamp`, `tab-size`, `text-transform`, spacing, decorations |
| writing modes | `vertical-rl`, `vertical-lr`, `sideways-rl`, `sideways-lr`; `text-orientation` (mixed, upright, sideways); `text-combine-upright`; orthogonal flows |
| layout | block with margin collapsing, floats with `shape-outside` (shapes, boxes, images), inline formatting with atomic inlines and inline box fragments; flexbox; grid (tracks, areas, auto-placement, subgrid, baseline rows, `display: grid-lanes` in either axis); tables (automatic and fixed, collapsed borders); multi-column (balancing, `column-fill`, spanners at any depth, orphans and widows); positioned, fixed and sticky boxes; `aspect-ratio`; container queries and units; counters, lists, `::marker`, generated content (inline, inline-block, block, images) |
| paged media | `@page` selectors (`:first`, `:left`, `:right`, `:blank`, named pages), `size`, page margins, the sixteen margin boxes with `counter(page)` and `counter(pages)`, page breaks with orphans and widows, blank pages for left/right breaks, fixed boxes on every page |
| paint | a display list in CSS painting order: backgrounds (images, gradients, repeat, size, position, clip), borders with radii, `border-image`, box and text shadows, outlines, inline box backgrounds and borders (`box-decoration-break`), `object-fit`, clips and `clip-path`, opacity, 2D and 3D transforms with `preserve-3d` (BSP ordering, split planes, nested 3D contexts), filters and `backdrop-filter`, blend modes, masks, stacking contexts |
| motion | `@keyframes` animations and transitions with every easing, `animation-composition`, discrete transitions, `@starting-style`, scroll-driven animations (`scroll()`, `view()`, named timelines, `timeline-scope`, ranges), animation triggers, and the animation and transition events |

The details of each area, and the few places where the engine approximates a specification, are in
[docs/embedding.md](docs/embedding.md).

## Use it

```cpp
#include <veyra/veyra.h>

MyDom dom;                          // implements veyra::css::MatchDom: parent, siblings, tag, id, classes...
veyra::Engine engine(dom);
engine.add_stylesheet(css_text);    // each <style> and <link>, in document order
engine.set_viewport(1280, 800);
engine.restyle(root);               // again after the tree, classes or sheets change

std::string color = engine.computed(el, "color");            // CSS text
const veyra::ComputedStyle *s = engine.style(el);            // typed access

// layout and painting: implement LayoutHost (text nodes and measure_text) with your font stack
std::unique_ptr<veyra::css::LayoutBox> boxes = engine.layout(host, root, 1280, 800);
auto list = veyra::css::build_display_list(*boxes);          // FillRect, Border, Text, Image, PushClip...

auto pages = engine.layout_pages(host, root);                // for print: @page sizes, margin boxes
```

From C:

```c
#include <veyra/veyra_c.h>

veyra_engine *v = veyra_new(&dom);                     /* your tree as a table of callbacks */
veyra_add_stylesheet(v, css, 0);
veyra_layout *l = veyra_layout_document(v, &host, root, 1280, 800);
const veyra_paint_item *items;
size_t n = veyra_display_list(l, &items);              /* fills, borders, text with its font, clips... */
veyra_layout_free(l);
```

`engine/css/tests/c_api_test.c` is a complete C99 example. [docs/embedding.md](docs/embedding.md) covers the
host interfaces, layout, painting, animations and resources; [docs/loguia.md](docs/loguia.md) walks through
the C route.

## Build and test

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release        # -DVEYRA_SANITIZE=ON: ASan + UBSan; -DVEYRA_WERROR=ON: warnings fail
cmake --build build -j
ctest --test-dir build                                # 18 test programs
build/engine_bench                                    # style, layout and paint timings
scripts/run_wpt.sh                                    # web-platform-tests parsing cases
```

Needs a C++20 compiler (Clang or GCC), CMake 3.20 and, for the generators in `scripts/`, Python 3.
`shell.nix` has a Nix shell with Clang.

## Install and link

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON   # or OFF (default): a static library
cmake --build build -j
cmake --install build --prefix /usr/local
```

This installs `libveyra_css` (a shared build is versioned: `libveyra_css.so.0` -> `.so.26.12.02.01`, so hosts get
compatible updates by reinstalling the library; the `.0` is the ABI number, which changes only when the
interface breaks), the headers under `include/veyra/include` (`veyra/veyra_c.h` for C, `veyra/veyra.h` for
C++), `libveyra.pc` and a CMake package:

```cmake
find_package(LibVeyra 26.12 REQUIRED)          # this version or any newer one
target_link_libraries(app veyra::css)          # for C and C++ targets
```

```sh
cc -std=c99 app.c $(pkg-config --cflags --libs libveyra)           # shared
cc -std=c99 app.c $(pkg-config --static --cflags --libs libveyra)  # static (adds the C++ runtime)
```

As a subproject (`add_subdirectory`), the tests and install rules are off by default (`VEYRA_BUILD_TESTS`,
`VEYRA_INSTALL`) and the target is `veyra::css` too.

## Versions

`YY.MM.VV[.HH]`: year, month, the release in that month and an optional hotfix or patch, each two digits
(`26.12.01`, `26.12.01.02`). The shared library's ABI number is separate and changes only on incompatible
interface changes.

## Documentation

- [docs/architecture.md](docs/architecture.md) – the pipeline, the directories, the value model, performance, licences.
- [docs/embedding.md](docs/embedding.md) – writing a host; what each stage gives you, feature by feature.
- [docs/loguia.md](docs/loguia.md) – using the engine from C (the Loguia GUI toolkit).
- [docs/wpt.md](docs/wpt.md) – testing against web-platform-tests and the current results.

## Repository

```
engine/css/include/veyra   public headers (veyra.h, veyra_c.h)
engine/css/src             the engine, one directory per stage
engine/css/tests           tests; tests/wpt is the WPT runner
engine/css/bench           benchmarks (engine_bench: style, layout, paint)
scripts                    generators for the generated tables (properties, keywords, Unicode data,
                           dictionaries) and the WPT scripts
cmake                      package and pkg-config templates
```

## Licence and provenance

The engine follows public specifications. Where a BSD-licensed Chromium (Blink) file helped shape the code,
the source path and revision are in the file header, and the notices are in `engine/css/LICENSE.chromium`
and `engine/css/LICENSE.w3c`. Blink's LGPL files are not used. The line-breaking data (Unicode Character
Database) and the Thai, Lao, Khmer and Myanmar word lists (ICU) are under the Unicode License V3
(`engine/css/LICENSE.unicode`); the American English hyphenation patterns (hyph-utf8, Gerard D.C. Kuiken)
carry their notice in `layout/hyphenation.gen.inc`. See
[docs/architecture.md](docs/architecture.md#provenance-and-licences).
