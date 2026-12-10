# Testing against web-platform-tests

[web-platform-tests](https://github.com/web-platform-tests/wpt) (WPT) is the cross-browser test suite for
the web platform. Most of it needs a browser: JavaScript, a DOM, a renderer to compare reftest screenshots.
LibVeyra is an engine without those, so it runs the part of WPT that is about **CSS syntax**: the pages under
`css/*/parsing/` that call `test_valid_value`, `test_invalid_value`, `test_valid_selector` and
`test_invalid_selector`, plus `css/selectors/` and the parsing pages of `scroll-animations/` (which sits
outside `css/`).

```
scripts/run_wpt.sh            # clones WPT sparsely (about 50 MB) on first use, extracts, builds, runs
scripts/run_wpt.sh -v         # every disagreement, one line each
scripts/run_wpt.sh -f css-grid   # only pages whose path contains "css-grid"
```

## How it works

1. `scripts/wpt_extract.py` reads the HTML pages and pulls out each call whose arguments are plain string
   literals (calls built from variables or loops are skipped and counted) into a TSV file:
   kind, page, property, value, expected serialization.
2. `engine/css/tests/wpt/wpt_parsing.cc` feeds each case to the engine:
   - a *valid* case passes when `parse_declaration` accepts the value (selectors: `parse_selector_list`);
   - an *invalid* case passes when it is rejected;
   - for valid single-longhand values the serialization is compared with the page's expected text and
     counted separately.
3. It prints a table per spec directory and a total. `wpt_parsing -p <property> <value>` and
   `wpt_parsing -s <selector>` probe one input.

## Results

WPT revision `e5b00f715626d61db54ff95327243ca1ab29502a` (2026-12-10):

| | cases | agree |
|---|---|---|
| declaration validity (`css/*/parsing`, `scroll-animations`) | 8,376 | 97.2% (8,142) |
| selectors (`css/selectors`, `css/*/parsing`) | 445 | 83.6% (372) |
| **all** | **8,821** | **96.5%** (8,514) |

Serialization of valid single-longhand values matches in 3,281 of 3,752 cases (87%). Spec directories at 100%:
scroll-animations (timelines and triggers), compositing, css-borders, css-cascade, css-color-hdr, css-contain, css-forced-color-adjust,
css-gaps, css-overscroll-behavior, css-paint-api, css-position, css-rhythm, css-scroll-anchoring, css-size-adjust,
css-text-decor, css-will-change, css-writing-modes, cssom-view and filter-effects; the full table is the output of
the script.

## What 100% would mean, and why this is not it

- 8,167 of the 8,889 calls in these pages could be extracted; 722 build their arguments in JavaScript.
- Many failures are for features no browser ships yet or only behind flags (`block-step`, `line-clamp` as a
  shorthand, `text-fit`, `:has-slotted()`, class-prefix selectors `.foo-*`, `::scroll-button()`); WPT includes
  them as `.tentative` or for specs in draft.
- Serialization differences are mostly canonical-form details of colors, relative colors and `display`.
- The other WPT kinds are out of reach without a browser: `testharness.js` pages that need `getComputedStyle`
  on a live page, reftests that compare screenshots, and anything that needs script. LibVeyra's own tests cover
  computed values, layout and painting (`ctest --test-dir build`).

Run the numbers yourself; the checkout is pinned only by what you clone, so a newer WPT will move them.
