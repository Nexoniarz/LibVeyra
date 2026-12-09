# reference/ (gitignored, re-fetchable)

- `blink/`  : github.com/chromium/chromium @ 281b1cd8e528ca574a4449695d0c1068a71a98cc (2026-10-30),
  sparse: third_party/blink/renderer/core/{css,layout,style}. Fetch:
  `git init; git remote add origin https://github.com/chromium/chromium; git sparse-checkout set --cone <dirs>;
   git fetch --depth 1 --filter=blob:none origin <sha>; git checkout FETCH_HEAD`
- `ladybird-cpp-selectors/` : github.com/LadybirdBrowser/ladybird @ 41ebdb39125d31186816de245226586938eee1d6
  (last C++ selector engine before the move to Rust).
