# LibVeyra

A CSS engine in C++20. It tokenizes and parses style sheets, matches selectors against a document the host
describes, runs the cascade, computes values, lays boxes out (block, inline, flex, grid, tables, multi-column,
positioned) and produces a flat display list a host can draw with any 2D library. It has no DOM, no HTML
parser, no script and no renderer of its own: it is a library for browsers, toolkits and GUIs that want a real
CSS implementation without taking a whole web engine.

- **C++20, standard library only.** No RTTI, no exceptions, no third-party runtime dependencies.
- **Fast.** About 2 µs per element for a full style pass (20,500 elements, 800 rules) and about 30 ms to lay
  out 14,000 lines of text, on one core (`engine_bench` times style, layout and paint).
- **Embeddable.** A small C++ facade (`veyra::Engine`) and a plain C API (`veyra_c.h`: styles, layout and the
  display list, for C99 hosts).
- **Tested.** 18 unit and integration test programs, an ASan/UBSan build option, and a runner for the CSS
  parsing tests of web-platform-tests (96.6% agreement on 8,822 cases; see [docs/wpt.md](docs/wpt.md)).

## What it implements

| area | |
|---|---|
| syntax | CSS Syntax 3 tokenizer and parser, nesting, `@media`, `@supports`, `@layer`, `@container`, `@keyframes`, `@font-face`, `@import` |
| selectors | Selectors 4: combinators, attributes, `:is() :where() :not() :has()`, `:nth-*(of S)`, `&`, `::part()`, `::slotted()`, `:host()`, pseudo-elements |
| values | every known property but `page-orientation`, an `@page` descriptor, all shorthands, `calc()` and the math functions, CSS Color 4/5 (every color space, `color-mix()`, relative colors, `light-dark()`), gradients, shapes, `var()` |
| cascade | origins, `!important`, layers, custom properties, logical properties, inheritance |
| layout | block with margin collapsing, floats, inline formatting (UAX #9 bidi, UAX #14 line breaking, dictionary word breaking, hyphenation), vertical writing modes, flexbox, grid, tables (automatic, fixed, collapsed borders), multi-column, paged media (`@page`, margin boxes), absolute/fixed/sticky positioning, counters, lists, generated content, `aspect-ratio`, container queries |
| paint | backgrounds, gradients, borders, `border-image`, shadows, text and decorations, clips, opacity, transforms, filters, blend modes, masks, `clip-path`, outlines, stacking order |
| motion | `@keyframes` animations and transitions with the full easing set |

Details and approximations are in
[docs/embedding.md](docs/embedding.md#what-is-in-and-what-is-not).

## Build and test

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release        # add -DVEYRA_SANITIZE=ON for ASan + UBSan
cmake --build build -j
ctest --test-dir build                                # 18 test programs
scripts/run_wpt.sh                                    # web-platform-tests parsing cases
```

Needs a C++20 compiler (Clang or GCC), CMake 3.20 and, for the generators in `scripts/`, Python 3.
`shell.nix` has a Nix shell with Clang.

## Versions

`YY.MM.VV[.HH]`: year, month, the release in that month and an optional hotfix or patch, each two digits
(`26.12.01`, `26.12.01.02`). The shared library's ABI number is separate and changes only on incompatible
interface changes.

## Install and link

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON   # or OFF (default): a static library
cmake --build build -j
cmake --install build --prefix /usr/local
```

This installs `libveyra_css` (shared builds are versioned: `libveyra_css.so.0` -> `.so.26.12.01`, so hosts linked
to it get compatible updates by reinstalling the library; the `.0` is the ABI number, which changes only when
the interface breaks), the headers under `include/veyra/include`
(`veyra/veyra_c.h` for C, `veyra/veyra.h` for C++), `libveyra.pc` and a CMake package:

```cmake
find_package(LibVeyra 26.12 REQUIRED)            # this version or any newer one
target_link_libraries(app veyra::css)          # works for C and C++ targets
```

```sh
cc -std=c99 app.c $(pkg-config --cflags --libs libveyra)          # shared
cc -std=c99 app.c $(pkg-config --static --cflags --libs libveyra) # static (adds the C++ runtime)
```

As a subproject (`add_subdirectory`), the tests and install rules are off by default
(`VEYRA_BUILD_TESTS`, `VEYRA_INSTALL`) and the target is `veyra::css` too.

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

// layout and painting: implement LayoutHost::measure_text with your font stack
std::unique_ptr<veyra::css::LayoutBox> boxes = engine.layout(host, root, 1280, 800);
auto list = veyra::css::build_display_list(*boxes);          // FillRect, Border, Text, Image, PushClip...
```

From C, `veyra_c.h` offers the same through a callback table; `engine/css/tests/c_api_test.c` is a complete
example. [docs/embedding.md](docs/embedding.md) covers the host interfaces, layout, painting, animations and
resources; [docs/loguia.md](docs/loguia.md) shows the C route.

## Documentation

- [docs/architecture.md](docs/architecture.md) – the pipeline, the directories, the value model, performance, licences.
- [docs/embedding.md](docs/embedding.md) – writing a host; what each stage gives you; limits.
- [docs/loguia.md](docs/loguia.md) – using the engine from C (the Loguia GUI toolkit).
- [docs/wpt.md](docs/wpt.md) – testing against web-platform-tests and the current results.

## Repository

```
engine/css/include/veyra   public headers (veyra.h, veyra_c.h)
engine/css/src             the engine, one directory per stage
engine/css/tests           tests; tests/wpt is the WPT runner
scripts                    table generators and the WPT scripts
```

## Licence and provenance

The engine follows public specifications. Where a BSD-licensed Chromium (Blink) file helped shape the code,
the source path and revision are in the file header, and the notices are in `engine/css/LICENSE.chromium`
and `engine/css/LICENSE.w3c`. Blink's LGPL files are not used. The line-breaking data (Unicode Character
Database) and the Thai, Lao, Khmer and Myanmar word lists (ICU) are under the Unicode License V3
(`engine/css/LICENSE.unicode`); the American English hyphenation patterns (hyph-utf8, Gerard D.C. Kuiken)
carry their notice in `layout/hyphenation.gen.inc`. See
[docs/architecture.md](docs/architecture.md#provenance-and-licences).
