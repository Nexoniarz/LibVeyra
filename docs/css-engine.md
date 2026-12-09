# The CSS engine (replacing Prism and old layout)

Vortex's HTML parser, DOM, JavaScript (V8), networking, Shield and UI stay as
they are. Only the CSS half of Aperture is being replaced:

- **style**: reading CSS, matching selectors, the cascade, computed values
  (today: `engine/prism`)
- **layout and paint**: where every box and line of text goes, and drawing it
  (today: `engine/layout`)

The old code grew without a yardstick and patched bugs one screenshot at a
time. The new engine is ported from Chrome's Blink (Chromium branch 8078 =
Chrome 156, the same as our V8), so it behaves the way the web expects.

## Where the code comes from

| part | source | licence |
|------|--------|---------|
| CSS tokenizer, parser, property parsing | Blink `core/css/parser`, `core/css/properties` | BSD-3 |
| property list (every property, inherited or not, shorthands) | Blink `css_properties.json5` | BSD-3 |
| initial values, value grammar | W3C webref (the specs' data) | MIT |
| cascade (origins, layers, `!important`, custom properties) | Blink `core/css/resolver/style_cascade*` | BSD-3 |
| selector matching | Ladybird `LibWeb/CSS`, from an older revision: newer Ladybird has it in Rust (Blink's is LGPL) | BSD-2 |
| computed style storage | our own design (Blink's `ComputedStyle` is LGPL) | ours |
| default stylesheet | Ladybird `Default.css` (Blink's `html.css` is LGPL) | BSD-2 |
| layout: block, inline, flex, grid, tables, positioning | Blink `core/layout` (LayoutNG) | BSD-3 |
| text shaping, web fonts | HarfBuzz, woff2 | MIT |
| paint | Blink `core/paint` | BSD-3 |

**Rules**
- A Blink file may be ported only if `scripts/license_scan.sh` lists it as
  `ok`.
- Files listed `lgpl` are never used, not even transcribed.
- Files listed `?` have no header. Chromium's own data lists among them
  (`*.json5` and the small `.css` sheets) fall under Chromium's top-level BSD
  `LICENSE`. These two are excluded:
  - `open_type_caps_support_mpl.cc` (MPL);
  - `hyphenator_aosp.*` (from Android).
- Each ported file starts with a notice naming its source path, revision and
  licence.
- Ported code is translated onto our own types (C++20, the STL, no RTTI, no
  exceptions). Chromium's WTF, Oilpan and Skia are never brought in, so Vortex
  stays small and stays itself.

`scripts/fetch_reference.sh` fetches all reference sources, pinned, into
`reference/`. Nothing there is compiled.

## How it is switched in

The rest of the browser uses CSS only through `aperture/prism/prism.h` and
`aperture/layout/layout.h`. The new engine implements those same two headers.

The CMake option `VORTEX_CSS` picks the engine: `old` (the default for now)
or `new`. `vortex reftest` scores either one.

Until then, the new tokenizer, parser and property grammars already stand in
front of Prism: Prism asks `veyra_css_declaration_valid()`
(`engine/css/include/veyra/css/css.h`) about every declaration and drops
the ones the new engine rejects. Custom properties and names it doesn't know
pass. `VORTEX_OLD_CSS=1` turns this off. On the WPT reftests this changed
nothing for the worse (2026-10-31: css-flexbox 271 -> 272, css-text 97 -> 100,
the other suites equal).

Since 2026-11-01 the new **cascade** stands in for Prism's by default, under
the old layout; `AP_CSS_CASCADE=old` (or `0`) in the environment brings
Prism's back. Prism's API stays, so the shell, chirp and layout are
unchanged: `prism_cascade()` hands its sheets (kept as text, parsed by the
new engine once per standard/quirks mode) to `veyra_css_cascade()`
(`src/cascade_bridge.cc`) and fills its result table from it. What the
layout gets is Prism's contract: for each element, the declarations that
apply as written, in cascade order (origins, `!important`, layers, `@scope`
proximity, specificity, order, `style=""`), the last of each property
winning. Declarations with `var()` (and `env()`, `attr()`, `if()`, custom
functions) come substituted as a whole, as Prism did; `revert*` ones as each
longhand's resolved value. No user-agent sheet is added: the old layout
keeps its own defaults.

- `:visited` follows selectors-4's privacy rules: the page's cascade runs as
  if no link were visited, and a second pass for elements in a visited link
  takes only the colours Blink allows (`PropertyInfo::visited`, from Blink's
  `-internal-visited-*` companions).
- `::before` and `::after`, which Prism never had: the bridge cascades them
  when some rule styles them (`veyra_css_styles_pseudo_of`, through
  `prism_styles_pseudo_of`), and the old layout puts their `content` (strings,
  `attr()`, quotes; not yet counters or images) in the line, or on a line of
  its own as a block. An empty block that clears (a clearfix) goes below
  the floats. Absolutely positioned ones are left out: mostly drawn
  overlays the old layout can't place.
- Tests: the prism and layout tests also run on Prism's cascade
  (`*.old_cascade` in ctest, `OLD_CASCADE` in `cmake/Aperture.cmake`);
  `tests/cascade_bridge.cc` covers the bridge.

WPT reftests, Prism's cascade against the new (2026-11-01, same binary): no
test that passed fails, in any of the nine suites; css-fonts 144 -> 154,
css-pseudo 97 -> 100, css-content 9 -> 10, the others equal.

Speed, on a 5,425-element page with 3,000 generated rules
(`build/tmp/cascade_bench.c`, Release): ~112 ms against Prism's ~39 ms
(it was ~436 ms at first); with no rules, 6.9 ms against 0.5 ms. Both apply
exactly the same declarations. What did it: an ancestor bloom filter
(Prism's, carried over: `AncestorFilter` in `rule_set.h`), each element's
namespace found once (`DocDom`), rules' declarations flattened once
(`FlatDeclaration`), and sparse per-element tables (`CascadeMap`,
`CascadedStyle`) instead of one slot per longhand. The layout runs the
cascade on each load, resize, image arrival and DOM change (not on hover).
What's left is spread out (matching, collecting, sorting); a RuleSet kept
across calls would save ~8 ms more.

When the new engine scores at least as well as the old on every WPT suite, and
real sites (pandor.pl, DuckDuckGo, YouTube) look right, it becomes the only
engine. Prism and the old `layout.c` are then deleted.

## Stages

1. **Style**: property table, tokenizer, parser, property values, selectors,
   cascade, computed values, `::before`/`::after`.
2. **Box tree**: generated content, anonymous boxes, form controls as ordinary
   CSS boxes.
3. **Text**: HarfBuzz shaping, `@font-face`, WOFF/WOFF2, CFF outlines.
4. **Layout**: block and inline, then flex, positioned, grid, tables.
5. **Paint**: fragments to `ap_page` items, with stacking contexts.
6. **Switch over** and delete the old engine.

The score after each stage goes in `docs/conformance.md`.

## Progress

- 2026-10-30, Stage 0 done:
  - Reference sources are pinned.
  - The licence scan sorts Blink's files: 2447 BSD, 305 LGPL, 21 without a header.
  - WPT baseline: 21.5%.
- Stage 1 so far:
  - Property table generated: 605 properties, 120 of them shorthands, plus 119 aliases.
  - Tokenizer ported. All 255 of Blink's tokenizer test cases pass (`engine/css/tests/tokenizer.cc`).
  - Parser ported (`engine/css/src/parser/parser.cc`): rules, every at-rule
    Chrome 156 ships, nesting with nested declarations, `!important`,
    keyframe keys, `@layer`/`@import` ordering, error recovery.
    - Preludes stay token ranges until their parsers exist.
    - Blink's parser tests for these cases pass (`engine/css/tests/parser.cc`).
    - Under ASan/UBSan, 27,106 sheets parse cleanly: the 295 `.css` files
      in WPT and Ladybird, and the 26,811 `<style>` blocks in WPT.
    - Blocks nested more than 256 deep are dropped, so a hostile sheet
      can't overflow the stack.
  - Property values (`engine/css/src/values/`), 2026-10-31:
    - Ported from Blink: the parse flow (`css_property_parser`), the type
      consumers (`css_parsing_utils`), the math functions' grammar,
      `<color>` (`css_color_function_parser`) with relative colors,
      `color-mix()` and `alpha()`, `<image>` and gradients
      (with their serialization, `css_gradient_value`), basic shapes,
      `path()`, `shape()` and `ray()` (`css_basic_shape_values`), filters,
      grid (track lists, `repeat()`, areas, lines, and the grid shorthands),
      easing functions (`linear()`, `steps()`, `cubic-bezier()`), font
      settings and palettes (`palette-mix()`), background and mask layers
      (with the `background` and `mask` shorthands), and what `-webkit-`
      aliases accept beyond the standard name (Blink's alias parsing),
      the `place-*` shorthands, counters, `list-style-type` and `content`,
      `animation-range`, `animation-timeline` (`scroll()`, `view()`), the
      `animation` and `transition` shorthands, the `font-variant-*` longhands,
      `font-language-override`, the `font-variant` and `font-synthesis` shorthands,
      `list-style`, `text-box` and `text-box-edge`, `overflow-clip-margin`,
      `border-image` and `-webkit-mask-box-image` (not yet `-webkit-border-image`,
      whose value Blink builds in LGPL code), `cursor` (the hot spot written
      as integers, from css-ui-4, since Blink's serializer is LGPL), `offset`
      (with `offset-position` and `offset-anchor`), `position-area`,
      `position-try-fallbacks` and `position-try`, `position-visibility`,
      `margin-trim`, `hyphenate-limit-chars`, `anchor-scope`, `text-fit`,
      `scroll-marker-group`, the `view-transition-*` longhands,
      `text-emphasis-position`, `text-overflow`, `clip`, `flex-wrap`, `size`,
      gap decorations (`column-rule-*`, `row-rule-*` lists with `repeat()`,
      and the `column-rule`, `row-rule` and `rule` shorthands), `font` (a
      system font such as `caption` sets every longhand to a pending value,
      resolved with the computed style, as Blink's
      `css_pending_system_font_value` does),
      the keyword fast path
      (generated from `css_parser_fast_paths.cc`), `var()`/`env()`/`attr()`
      handling, and the grammars of 420 of the 485 longhands and 83 of the
      120 shorthands.
    - Licences: Chromium's BSD-3 (`engine/css/LICENSE.chromium`); a few
      ported files carry older Apple/Google BSD notices, kept verbatim in
      `engine/css/LICENSE.webkit`.
    - Our own, because Blink's are LGPL: the SVG path data parser (for
      `path()` and `d`, from the SVG 2 grammar), the value type (`value.h`), math
      types and simplification (from css-values-4), and serialization (from
      CSSOM and css-color-4).
    - Every declaration is now parsed by its property's grammar, and invalid
      values are dropped.
    - A property whose grammar isn't ported yet keeps its value as written
      (`Declaration::unported`), so pages lose nothing meanwhile.
    - Shorthands are serialized from their longhands
      (`serialize_shorthand.cc`, CSSOM's getPropertyValue). Our own code:
      Blink's `style_property_serializer` is LGPL, and Ladybird's serializer
      has moved out of C++. Written from CSSOM and the shorthands' specs,
      with WPT as the judge where they leave it open, since Chrome's code
      can't be read here:
      - every longhand must be set; CSS-wide keywords only when all agree;
        var() pending in all of them gives the text written; `font:
        caption` gives `caption`;
      - an `initial` a shorthand filled in (`implicit`) counts as left out,
        one the author wrote doesn't;
      - values left out are those equal to the longhand's initial value
        (the specs' data);
      - layered shorthands (`background`, `mask`, `animation`,
        `transition`) need lists of the same length. `background`'s color
        comes first in its last layer, as WPT expects.
    - Yardstick: the WPT parsing tests (9274 cases, `engine/css/tests/values.cc`,
      from `scripts/gen_wpt_values.py`; it also reads the fuzzy color
      checks and unrolls loops over literal lists).
      - Valid longhand values: 4403 of 4697 serialize as WPT expects, and
        every property WPT tests has its grammar (none left unported).
      - Invalid values: 3554 of 3568 are rejected.
      - Where Chrome 156 lacks a feature WPT tests, Vortex follows WPT and the
        spec (decided 2026-10-31; before that it followed Chrome):
        - Chrome's *experimental* features are on: `scripts/gen_css_properties.py`
          turns on every runtime flag marked `stable` or `experimental`. That
          brings grid lanes (`grid-lanes`, `display: grid-lanes`, intrinsic
          sizes in an auto `repeat()`), `line-clamp`,
          `text-decoration-inset`/`-skip-spaces`, `flow-start`/`flow-end`
          alignment, `reversed()` counters, several `text-transform`
          keywords at once, `full-width`/`full-size-kana`, `anchor-visible`,
          `view-transition-name: auto`, `text-emphasis-position: auto`,
          string `text-overflow`, `timeline-scope: all`, the accent color
          keywords, `rec2100-linear` and `contrast-color()`.
        - Where an experimental Blink branch contradicts WPT, WPT wins:
          `caret-color` takes a second value only after a color (`red auto`,
          not `auto red`).
        - Properties only the specs have are listed in
          `scripts/css_spec_extras.py` (with the keywords they need, which go
          after Blink's) and parsed by `values/spec_only.cc`:
          `hanging-punctuation`, `text-align-all`, `text-group-align`,
          `word-space-transform`, `hyphenate-limit-lines`, `max-lines`,
          `continue`, `block-ellipsis`, `font-synthesis-position`,
          `image-resolution`, `fit-tolerance`, the `box-shadow-*` and
          `border-*-clip` longhands, and the shorthands `border-clip`,
          `border-{top,right,bottom,left}-radius`,
          `border-{block,inline}-{start,end}-radius`, `min-size`, `max-size`.
          Blink's `box-shadow`, `line-clamp`, `text-align` and
          `font-synthesis` keep Blink's shape (longhands) for now, so their
          new spec longhands stand alone.
        - Where WPT contradicts the spec, the spec wins: a negative
          `<resolution>` stays invalid (`image-resolution: snap -8dpcm
          from-image`).
        - Still Chrome's, not yet WPT's: transform functions print as Blink
          spells them (`scaleX(2)`); `step-start` stays a keyword;
          `palette-mix()` is Chrome 156's, not the newer draft; `counter(x,
          none)` is valid; `overflow-clip-margin: calc()` alone is invalid;
          `hyphenate-limit-chars` keeps its value as written; `size` is
          `@page`'s page size; a trailing comma after gap decorations passes.
          Not yet done: `run-in`, `ruby-base`, `text-autospace`'s newer values,
          `text-spacing`, `vertical-align` as a shorthand, `anchor-valid`,
          `sibling-index()` in colors.
      - Math: `abs()` and `sign()` fold only numbers and absolute units, as
        Blink's `CanEagerlySimplify` does (`sign(1em)` waits, since 1em may
        be 0). Open: Blink applies the same rule to `min()`, `max()`, `mod()`,
        `hypot()` and the rest, while ours (from css-values-4) still folds
        same-unit relative values (`min(1em, 2em)` -> `calc(1em)`), which WPT's
        percentage cases expect. To settle with the computed values.
      - Shorthand serialization: 965 of the 1009 valid shorthand values
        serialize as WPT expects. Misses: `text-box` edges, `flex: content`,
        `font-synthesis: position`, `overflow: no-display`, `place-*` with
        `safe normal`, and unitless `0` in `border-clip` (written `0px`).
      - Shorthand expansion: WPT's `test_shorthand_value` cases (230 of
        them, `engine/css/tests/wpt_shorthands.gen.inc`) set a shorthand and
        read each longhand back: 669 of 730 longhands match. A longhand the
        value leaves out gets what Blink gives it: the longhand's
        `InitialValue()` where Blink overrides it (animation, transition,
        grid, border sides, `flex-flow`, mask, the `border-image` that
        `border` resets), otherwise the keyword `initial` (so `background:
        none` gives `background-attachment: initial`, as in Chrome, where WPT
        wants `scroll`). The other misses are the `*-position` shorthands
        inside `background`/`mask`.
      - These numbers may only go up. The test fails if they drop.
    - Not yet: `sibling-index()`/`sibling-count()` (they need to know the
      value is in an element's style). Not planned: `paint()`, which needs
      CSS Paint API worklets.
    - Legacy quirks live in `engine/css/src/quirks/`: so far IE's `cursor: hand`,
      read as `pointer` in quirks mode.
  - Selectors (`engine/css/src/selectors/`), ported from Ladybird's C++
    `Selector.cpp`, `SelectorEngine.cpp` and parser at revision 41ebdb39125d
    (the last before Ladybird moved selectors to Rust; pinned as
    `LADYBIRD_CPP_SELECTORS_REV` in `scripts/fetch_reference.sh`):
    - Parsing and serialization: WPT's selector parsing tests
      (`engine/css/tests/wpt_selectors.gen.inc`, from
      `scripts/gen_wpt_selectors.py`) give valid 310/311, invalid 174/175.
      The one valid miss is `:has-slotted(div + div)`: the tentative test
      accepts it but rejects `:has-slotted(div > span)`, and the css-shadow
      draft has no argument at all, so we keep the argument compound-only.
      The invalid miss is garbage with an unclosed `[` inside `:is(`.
    - The pseudo-class and pseudo-element tables are generated by
      `scripts/gen_css_selectors.py` from Ladybird's `PseudoClasses.json`
      and `PseudoElements.json` plus the newer ones from the specs
      (`::scroll-button()`, `::picker()`, `:target-current`...).
    - What may follow a pseudo-element (`::before:hover`, `::part(x)::before`,
      `::search-text:current`, `::scroll-button(up):disabled`) is our own
      rule set in `parse.cc`, written from the specs, since Blink's is in
      its LGPL `css_selector.cc`.
    - Also beyond Ladybird: no pseudo-elements inside `:not()`/`:is()`,
      compound-only `:host()`/`::slotted()`/`:has-slotted()`, and the
      tentative `.prefix-*` class selector.
    - Matching (`match.cc`) sees the document only through `MatchDom`, so
      tests use a fake DOM (`engine/css/tests/match.cc`) and the browser
      will plug in `ap_node`. The DOM answers the element-state
      pseudo-classes (`:hover`, `:checked`, `:disabled`...); the matcher
      does the rest. `:has()` is matched with our own anchor check. Not yet:
      shadow DOM (`:host`, `::slotted()`, `::part()`), nested
      pseudo-elements in matching, the `||` column combinator, and the
      ancestor bloom filter and `:has()` fast paths.
    - `@namespace`: prefixes are resolved to URIs while parsing, from the
      sheet's own rules (the last for a prefix wins), as Blink's
      `DetermineNamespace` does; an undeclared prefix makes the selector
      invalid. With a default namespace, type selectors are in it and a
      compound without one gets an implicit `ns|*` (`.foo` is
      `ns|*.foo`), except for the subject inside `:is()`, `:where()`,
      `:not()` and `:has()` (Blink's `PrependTypeSelectorIfNeeded` and
      `resist_default_namespace_`). Not yet: namespaced attribute
      selectors match by the sheet's prefix (`[xlink|href]` looks for an
      `xlink:href` attribute), as `MatchDom` has no attribute namespaces.
  - Cascade (`engine/css/src/cascade/`):
    - `priority.h` and `map.cc` port Blink's `CascadePriority` and
      `CascadeMap` (BSD, 281b1cd8e528) onto the STL; their unit tests are
      translated in `engine/css/tests/cascade.cc`. Blink's rule collection
      (`rule_set.cc`, `element_rule_collector`, `style_resolver`) is LGPL,
      so `rule_set.cc` and `cascade.cc` are ours: Ladybird-style buckets
      (id, class, tag, universal), rules sorted by origin, layer,
      specificity and position, `style=""` last with the inline bit.
    - `@layer` order, nesting (`&` as `:is(parent)`, implicit `& `),
      `revert`, `revert-layer` and `revert-rule`, and logical properties
      mapped to physical with the element's writing mode and direction
      (`direction.cc`, from css-logical and css-writing-modes; collected
      again when the element sets its own, as Blink does).
    - `@supports` is evaluated by `parser/supports.cc`, a port of Blink's
      `css_supports_parser.cc`, against our own property and selector
      parsers (its tests translated in `tests/supports.cc`; Blink's
      rejection of `:has()` inside `:host()` is dropped, as WPT's
      `parse-slotted.html` accepts `::slotted(:has(...))`). `selector()`
      sees the sheet's `@namespace` prefixes. `::details-content` is
      part-like, as `::part()` is.
    - Media queries (`engine/css/src/media/`) port Blink's
      `conditional_exp_node`, `conditional_parser`, `media_query_exp`,
      `media_query`, `media_query_parser` and `media_query_evaluator` (BSD;
      the WebKit-era notices are in `LICENSE.webkit`). `MediaQuerySet` is
      ours (Blink's `media_list.cc` is LGPL), and so is `MediaValues`,
      what queries are evaluated against: viewport and device size, DPR,
      color depth, pointer and hover, the `prefers-*` settings, scripting,
      display mode... The features are mediaqueries-5's that Chrome has at
      stable or experimental (custom media is a test flag, so off;
      `navigation-controls` has no status, so off). Lengths, `calc()` and
      relative units resolve through `values/resolve.cc` (a
      `LengthResolver` after Blink's `CSSLengthResolver`). `@media` uses
      `RuleConditions::media` if set, else `RuleConditions::media_values`
      (by default an 800x600 screen). Blink's media_query_set,
      media_query_evaluator and media_condition tests (their tables
      copied in `tests/blink_media_query.gen.inc`) all pass.
    - Nesting: inside `:has()`, an `&` standing for a parent selector with
      a `:has()` of its own is contextually invalid (csswg-drafts #9600):
      it matches nothing and adds no specificity.
    - Substitution (`substitute.cc`) ports Blink's `style_cascade.cc`
      resolving parts and `cascade_resolver.cc`'s cycle stack:
      custom properties computed with their `var()`s, `env()`,
      `inherit()` and `attr()` (raw-string, units, `type(<syntax>)`, url
      taint) substituted into other properties, shorthands' pending
      longhands re-parsed, empty comments inserted where tokens would
      merge, the 2 MiB limit, fallback only when the value is null
      (csswg #11500). When `var()` sets `writing-mode` or `direction`,
      the element is cascaded again with them. A `revert`, `revert-layer`
      or `revert-rule` that substitution produces goes back through the
      cascade from the declaration it came from (`CascadedStyle::reverted`,
      which keeps the matched declarations and the map). `if()` is ours
      from css-values-5 (Blink's rests on its media and container query
      trees): Kleene `and`/`or`/`not`, `else`, `supports()` through
      `parser/supports.cc`, `media( <media-feature> | <media-condition> )`
      through the media query port (a media type is unknown), and
      `style()` comparing custom properties as specified,
      so range queries and registered values that need computing
      (`1em` against `30px`) are unknown for now. `attr(x foo)`, a unit
      css-values-5 doesn't know, is invalid at parse time (Blink takes it
      and falls back later).
    - `@property`: `values/syntax.cc` ports Blink's `<syntax>` parsers
      (`css_syntax_definition.cc`, `css_syntax_string_parser.cc`, the
      string one read as tokens) and `property_registry.cc` its
      `PropertyRegistration` (the last valid rule in cascade order wins;
      initial values must parse and be computationally independent).
      Registered properties are checked against their syntax, inherit only
      when they say so, and fall back to their initial value; a universal
      syntax can still be guaranteed-invalid, as in Blink. Values stay
      specified (`1in`, where Blink computes `96px`) until computed values.
      Blink's style_cascade_test cases for all this are translated in
      `tests/substitute.cc`.
    - The user-agent stylesheet (`src/ua/default.css`) is Ladybird's
      `Default.css` at 41ebdb39125d, and in quirks mode its
      `QuirksMode.css` (`src/quirks/quirks_mode.css`) follows; both are
      compiled in by `cmake/embed_css.cmake` and parsed once
      (`cascade/ua_sheet.cc`, `add_ua_sheets()`). Blink's `html.css` is
      LGPL. Changed from Ladybird's: its own keywords became Blink's
      (`-libweb-center` is `-webkit-center`, `-libweb-inherit-or-center`
      is `-internal-center`), its `-libweb-ButtonFace*` colors are
      `color-mix()`es, and the XHTML default namespace is declared, as in
      the HTML spec's sheet. `tests/ua_sheet.cc` checks that no selector
      or declaration in either is lost to our parsers. That check found
      `overflow-clip-margin: 0`, which Chrome rejects (with `calc()`), but
      the spec and WPT take; we now do too.
    - `@scope` (css-cascade-6): the prelude is Blink's `StyleScope::Consume`
      (`style_scope.cc`, BSD), with `<scope-start>` relative to the style
      rule or `@scope` it's nested in. Selectors in the block and in
      `<scope-end>` without `:scope` or `&`, or starting with a combinator,
      get an implicit `:where(:scope)` ancestor; `&` there is
      `:where(:scope)` too (`CSSScopeifiedParentPseudoClass`, stable), and
      so are bare declarations. Matching is ours, from the spec, since
      Blink's is in its LGPL `selector_checker.cc` and rule collector: the
      scoping roots are the element's inclusive ancestors matching
      `<scope-start>` (under an outer scope's root when nested), less those
      with a limit (an ancestor matching `<scope-end>`, `:scope` the root)
      between; the rule matches with `:scope` set to each, and the nearest
      is its proximity, which sorts after specificity (unscoped:
      infinitely far). Without `<scope-start>` the root is
      `SheetInput::implicit_scope_root` (a `<style>`'s parent), else the
      root element. As in Blink, an `@media` directly in `@scope` holds
      no bare declarations. An invalid prelude drops the rule when the
      RuleSet is built (the parser keeps it, as it does invalid selectors);
      WPT's `at-scope-parsing.html` cases are in `tests/cascade.cc`.
    - `@import`: `RuleConditions::import` hands the RuleSet the imported
      sheet (the browser resolves the URL against the importing sheet and
      fetches it; tests use a map), whose rules go in place of the rule
      when its media list and `supports()` hold (`supports()` takes a
      declaration or a condition, as in Blink's `ConsumeImportRule`).
      `layer`/`layer(x)` puts them in a layer; `scope(...)` (css-cascade-6,
      Blink's experimental `CSSScopeImport`) scopes them, the sheet's
      selectors left as written (`&` at its top level is `:scope`), as in
      WPT's `scope-import-*.html`. Each sheet keeps its own `@namespace`
      prefixes; an import of a sheet already in the chain is skipped.
    - `@function` (css-mixins-1, Blink's stable `CSSFunctions`): the
      prelude is Blink's `ConsumeFunctionRule`/`ConsumeFunctionParameters`
      (`cascade/function_registry.cc`); the rule's data is ours (Blink's
      `StyleRuleFunction` is in its LGPL `style_rule.h`). The cascade picks
      one rule per name, as for `@property`. A `--name(...)` call in a
      value is substituted like `var()` (Blink's `ResolveFunctionInto`):
      arguments are typed in the caller's frame (one that doesn't fit takes
      the default), defaults and locals resolve in the function's, `var()`
      looks through locals, arguments and calling frames before the
      element, `inherit()` and a local's `inherit` see the calling frame,
      a local's `initial` the argument of its name, and the body's
      `@media`/`@supports` apply when they hold. Recursion makes a call
      invalid; locals in a cycle are only guaranteed-invalid. Typed
      results stay specified (`calc(20px)` where Blink computes `20px`).
      Blink's `CSSFunction*` cases are in `tests/substitute.cc`. Not yet:
      `@container` in a body, named arguments (reserved: rejected).
      Whoever builds the `SubstitutionContext` (Stage 2's wiring) collects
      a `FunctionRegistry` beside the `PropertyRegistry`, or every call is
      invalid. `@mixin`/`@apply` (Blink's experimental `CSSMixins`) are
      deferred: Blink expands them in its LGPL `rule_set.cc` and
      `style_rule.cc`, and the spec's expansion section is still a TODO.
    - Not yet: `style()` ranges, `@container`,
      `@starting-style`, `@custom-media`, high-priority ordering,
      `CSS.registerProperty()`.
      Unknown to the selector tables: `::-webkit-scrollbar` and friends.
    - Side by side with Prism (`build/tmp/cascade_diff`, every element of
      a WPT suite, each physical longhand's cascaded value): identical on
      css-backgrounds, box, display, flexbox, grid, sizing, logical and
      writing-modes apart from cases where Prism is wrong (`:first-of-type`
      on `<html>`, `@supports`, `:lang()` extended ranges, `:dir(ltr, rtl)`,
      `revert-layer` left unresolved). Where they differ in css-conditional,
      selectors and css-nesting, every case checked so far sides with us, apart from tests
      that change the page by script. The rest of the css-cascade
      differences are `@scope`, which we don't do yet; in css-conditional
      it's `@container`.

## Value grammars: what is missing (generated 2026-12-09)

Properties with no grammar yet (they accept nothing, so declarations of them are dropped when `check_declaration` is the parser check). The list is `longhand_supported()` / `shorthand_supported()` over every property; keyword-only longhands count as supported.

animation-range-start animation-range-end timeline-trigger-activation-range-start 
timeline-trigger-activation-range-end math-depth -webkit-writing-mode zoom border-image-outset 
border-image-slice cx cy flex-line-count interest-delay interest-delay-start interest-delay-end margin-trim 
offset-distance overflow-inline overflow-block overscroll-behavior-inline overscroll-behavior-block 
page-orientation perspective-origin reading-order r scroll-timeline-axis shape-image-threshold shape-margin 
stroke-dashoffset stroke-miterlimit stroke-width text-box view-timeline-axis x y app-region 
-webkit-border-horizontal-spacing -webkit-border-image -webkit-border-vertical-spacing -webkit-box-flex 
-webkit-box-ordinal-group -webkit-box-reflect -webkit-mask-box-image-outset -webkit-mask-box-image-slice 
mask-clip mask-origin -webkit-mask-position-x -webkit-mask-position-y mask-repeat 
-webkit-perspective-origin-x -webkit-perspective-origin-y text-emphasis-position text-emphasis-style 
-webkit-text-stroke-width -webkit-transform-origin-x -webkit-transform-origin-y -webkit-transform-origin-z 
corner-start-start-shape corner-start-end-shape corner-end-start-shape corner-end-end-shape all 
animation-range border-image column-rule-inset-cap column-rule-inset-end column-rule-inset-start 
column-rule-inset-junction contain-intrinsic-size container corner-top-shape corner-right-shape 
corner-bottom-shape corner-left-shape corner-block-start-shape corner-block-end-shape 
corner-inline-start-shape corner-inline-end-shape corner-shape font-variant font-synthesis grid grid-template 
marker offset page-break-after page-break-before page-break-inside position-try row-rule-inset-cap 
row-rule-inset-end row-rule-inset-start row-rule-inset-junction rule rule-break rule-color rule-inset-cap 
rule-inset-junction rule-inset-end rule-inset-start column-rule-inset row-rule-inset rule-inset rule-width 
rule-style rule-visibility-items scroll-timeline view-timeline -webkit-column-break-after 
-webkit-column-break-before -webkit-column-break-inside row-rule columns mask -webkit-mask-box-image 
mask-position text-emphasis timeline-trigger timeline-trigger-activation-range timeline-trigger-active-range 
-webkit-text-stroke hanging-punctuation text-align-all text-group-align word-space-transform 
hyphenate-limit-lines max-lines continue block-ellipsis font-synthesis-position image-resolution 
fit-tolerance box-shadow-color box-shadow-offset box-shadow-blur box-shadow-spread box-shadow-position 
border-top-clip border-right-clip border-bottom-clip border-left-clip border-block-start-radius 
border-block-end-radius border-inline-start-radius border-inline-end-radius 

Supported shorthands: margin/padding/inset and their block/inline forms, scroll-margin/padding, border and its sides, border-width/style/color, border-radius, outline, column-rule, flex, flex-flow, gap, overflow, overscroll-behavior, place-*, font, background, background-position, transition, animation, text-decoration, list-style, white-space, text-wrap, grid-row/column/area, text-spacing and the spec-only ones. Gradients are kept as source text until images.cc exists.
