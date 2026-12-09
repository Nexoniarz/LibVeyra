# Vortex CSS engine - rebuild plan

Grounded in what was recovered (docs/css-engine.md, your memory notes, the recovered tests and files).
Sizes are the 2 Nov line counts, "~" = estimate. No time estimates: step size varies a lot.

## Direction decided 2026-12-09: LibVeyra inside a modular Ladybird fork
- **Names (decided 2026-12-09):** engine = **LibVeyra** (was `aperture`, briefly "PrismCSS"); browser = **Novaris**; GUI = **Loguia** (also the main GUI for the Ladybird fork, and Loguia uses LibVeyra as its styling backend for the whole look); visual design = **Icyus**. The Phase 0 rename script targets `libveyra` / `veyra::css`.
- Fork Ladybird, make its CSS layer a replaceable module, and plug the recovered engine in as the new CSS library. The engine is **renamed LibVeyra** (was `aperture`: namespace `aperture::css`, target `aperture_css`, headers `aperture/css/`). Do the rename once, by script, in Phase 0.
- This fixes "the rest of the browser is lost": Ladybird supplies DOM, HTML parser, JS, networking, paint, shell. The engine's DOM seam (`doc_dom.h`, tests/fake_dom.h) becomes the adapter boundary.
- Licences fit: Ladybird is BSD-2, the Blink ports are BSD-3. Keep every source/revision/licence notice and ship the Chromium licence text with LibVeyra.
- Milestones (visible results early, as you wanted):
  - M1 LibVeyra builds and passes its own tests standalone (Phases 0-6 below).
  - M2 Adapter + shadow mode in the fork: parse -> cascade -> computed values run next to Ladybird's own and are compared on WPT/real pages (same switch idea as the old `AP_CSS_CASCADE`). Then switch style over.
  - M3 Hook the box tree/layout. First keep Ladybird's own layout fed by LibVeyra styles; replace layout with LibVeyra layout (Phase 7) last, behind a flag, suite by suite.
- Risks to settle in Phase 0: Ladybird's own types (AK, ErrorOr, StyleValue) vs LibVeyra's STL types need a conversion layer; CSSOM/JS bindings are tied to Ladybird's CSS classes; Ladybird keeps changing, so pin a revision and rebase rarely.

## Direction v2 (2026-12-09, supersedes "Direction decided" above)
The user will not maintain a whole browser (JS, web platform, WASM). So:
- **LibVeyra = the styling engine of Loguia** (GUI look, Icyus), NOT a web engine. Target: the CSS subset Loguia/Icyus use (selectors, cascade, custom properties, values, block/inline/flex/grid/positioning, text). No WPT-percentage chase; tables, floats, multicol etc. are optional/later.
- **Novaris = web engine from upstream, unmodified, + Loguia chrome.** Start with CEF (as SchGlide, the user's existing browser: skeleton, old Loguia, Icyus). Possible later backend: Ladybird's engine used as-is (never copied/forked; needs Rust toolchain at build time) behind a thin engine interface.
- Dropped: copying/forking Ladybird as the base. Its Rust migration (style/layout/JS, from Feb 2026) and the maintenance burden make it a poor base. LibVeyra may still copy BSD-2 code from Ladybird (reference/ladybird-cpp-selectors) with notices.
- Host seam: `doc_dom.h` gets an adapter for Loguia's widget tree.
- Open: SchGlide path and the language of its Loguia part.

## Key facts that make this cheaper than a rewrite
1. Most missing code was a **port of public, BSD-licensed upstream code**, at pinned revisions:
   - Blink (Chromium) `third_party/blink/renderer/core/css/...` at `281b1cd8e528` (branch 8078, "Chrome 156") - revision taken from the header of the recovered `parser.cc.orig`.
   - Ladybird `LibWeb/CSS` at `41ebdb39125d` (last commit before selectors moved to Rust) - for selector matching and `Default.css`.
   - W3C webref (initial values, grammar), WPT (tests), HarfBuzz, woff2.
   So the job is "port again against the same upstream", not "invent again".
2. The **rules** are recorded (docs/css-engine.md, css-plan note): never use Blink's LGPL files (layout_box, layout_object, style_resolver, css_selector, selector_checker, computed_style ...); port onto own types (C++20, STL, no WTF/Oilpan/Skia); each ported file starts with a source/revision/licence notice; spec-only properties go in `scripts/css_spec_extras.py` (recovered, complete) + `values/spec_only.cc` (recovered).
3. **Yardstick survives**: tests (tokenizer 255 Blink cases, parser, values, cascade, selectors, media, box_tree, layout) + WPT reftests + the recorded scores (docs/conformance.md baseline 21.5%, flexbox 602/894 = 67.3% on 7 Nov). Every phase below ends with a measurable gate.

## Not covered by this plan (be aware)
The engine plugs into the rest of Vortex (`ap_page` API, HTML parser, DOM, paint, shell, V8, networking). Those are **not** recovered beyond a handful of shell C files, `platform/src/wayland.c`, `engine/lens/src/ico.c`, `engine/font/src/webfont.cc`. The engine's tests use a fake DOM (`tests/fake_dom.h`, `doc_dom`), so it can be rebuilt and tested standalone first.
Missing build glue to recreate: `engine/css/CMakeLists.txt`, `scripts/fetch_reference.sh`, `scripts/license_scan.sh`, public header `include/aperture/css/css.h` (derive from its users), `shell.nix` (recovered).

## Phase 0 - Safety and skeleton
- `git init` in a fresh folder, commit the recovered files as-is (one commit per source folder), **then push to a second disk or a private remote after every phase**. (No backup is what caused this.)
- Fetch references at the pinned revisions into `reference/` (sparse checkout; Blink only `core/css` + `core/layout`). Needs network downloads.
- Recreate CMake skeleton so recovered files + tests configure (the old ctest suite names: css.layout, css.substitute ... 79 tests).
- Gate: configure succeeds; recovered tests compile where their inputs exist.

## Phase 1 - Generators (regenerates ~27k lines)
- `properties.gen.*` from Blink `css_properties.json5` (+ spec extras): expect **605 properties, 120 shorthands, 119 aliases** (recorded numbers = free check).
- `keywords.gen.*`, `keyword_fast_path.gen.cc`, `value_ids.gen.h`, `pseudo.gen.*`, `named_colors.gen.inc`, `longhand_helpers.gen.cc`; `scripts/gen_css_values.py` (fragments L110-226 recovered), `gen_counter_styles.py` (recovered).
- Test data `wpt_values / wpt_computed / wpt_shorthands / wpt_selectors / blink_media_query *.gen.inc` regenerated from WPT/Blink tests.
- Recovered helpers: `job_leftovers/kw.cc`, `kwset.cc`, `mine` (property list), `sweep_binary_symbols.txt`.
- Gate: counts match the recorded numbers.

## Phase 2 - Tokenizer + parser (~1,750 lines)
- `parser.cc`: have 1042-line version (30 Oct); later 1093-line version differs - re-add later features from the css-engine.md progress notes (nesting, @layer/@import ordering, keyframe keys, 256-depth limit).
- `tokenizer.cc/.h`, `token.cc`, `supports.cc`: port from Blink.
- Gate: all **255 tokenizer tests**, parser tests, and the ASan/UBSan sweep (27,106 sheets: `job_leftovers/extract.py` shows how the sweep input was made).

## Phase 3 - Property values (`values/`, ~11k lines, the biggest mechanical block)
Order: `consume`/`property_parser` -> `longhands` (3.4k, mostly table-driven) -> `shorthands` + `serialize_shorthand` -> `color` -> `images` -> `shapes` -> `grid` -> `backgrounds`, `border_image`, `font_variant`, `position`, `gap_decorations`, `anchor`, `syntax`, `variables`, `value`, `resolve`.
Have whole: `math.cc`, `spec_only.cc`, `compute/colors.cc`. Fragments: shapes (469 lines), color, images, longhands.
- Gate: `tests/values.cc` + `wpt_values` + `wpt_shorthands` pass counts (recorded in docs/css-engine.md).

## Phase 4 - Selectors, cascade, media (~8k lines)
- `selectors/` from Ladybird @41ebdb39125d (`match`, `parse`, `selector`, `pseudo`), `ua/default.css` from Ladybird `Default.css`.
- `cascade/`: `cascade`, `rule_set`, `map`, `priority`, `substitute` (var()/env, 1.3k), `property_registry`, `cascade_bridge.cc` (fragments).
- `media/`: `media_query`, `media_query_evaluator`, `conditional`; container queries (recovered).
- Gate: `tests/selectors`, `match`, `cascade`, `cascade_bridge`, `substitute`, `media_query`, `supports` + `wpt_selectors`, `blink_media_query`.

## Phase 5 - Compute + style engine
- Have: `compute_value.cc`, `colors.cc`, `style_engine.*`, `hints.*`, `container_query.*`. Fragments: `computed.cc`. Rebuild `computed.h/.cc` (own design, not Blink's LGPL `ComputedStyle`; ~70-line header fragment recovered).
- Gate: `tests/compute.cc` (recovered, ~420 lines), `wpt_computed`.

## Phase 6 - Box tree
- Recovered: `box.h`, `box_tree.h`, `builder.cc` (554, 2 Nov), `generated.*`, `tables.*`, `counter_styles.*`, `dump.cc`, `docs/box-tree.md`, `tests/box_tree.cc`, `tests/counter_styles.cc`.
- Gate: those two tests; the builder is probably only missing later edits (see codex_patches).

## Phase 7 - Layout (hardest; >=10k lines)
Order: `layout.h`, `sizes`, `block`, `inline` (+ items), `out_of_flow`, `replaced`, `flex`, `floats`, `table`, `grid`, then `bridge.cc` (>=3.8k lines of glue).
- Use: zip fragments (flex 275-480, replaced 155-321, sizes, block, layout.h), `bash_stitched/partial/` (bridge 1100 lines, block, grid, inline), `codex_patches/` (grid + layout-test hunks), `docs/deferred.md` (what was knowingly unfinished) and the `tests/layout.cc` BlockFlow dump expectations as the spec of the output format.
- Port from Blink LayoutNG (BSD files only); algorithms are re-derivable from the spec + WPT.
- Gate: reftests `vortex --guest reftest` per WPT suite; recorded targets e.g. css-flexbox 602/894.

## Phase 8 - Text, paint, switch-over (later, as in original stages 3, 5, 6)

## Suggested order of work, by payoff
1. Phase 0 + 1 (safety, regenerate 27k lines) 2. Phase 2 3. Phase 3 4. Phases 4-6 5. Phase 7.
Phases 1-6 are mostly mechanical against known upstream; Phase 7 is where real design effort goes.
