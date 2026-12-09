# LibVeyra

A CSS engine: tokenizer, parser, property values, selectors, cascade, computed style,
box tree and layout. Written to be a replaceable CSS layer for **Novaris** (a Ladybird fork),
and the styling backend of **Loguia**. Visual design: **Icyus**.

Formerly the `aperture` CSS engine of Vortex Browser (namespace `aperture::css`, now `veyra::css`).

## Status: partially recovered (2026-12-09)
The original project folder was lost. This repository holds what could be rebuilt from
session records. It does **not build yet**.

- `engine/css/` - recovered engine sources and tests (mixed revisions, mostly 2 Nov 2026).
- `docs/css-engine.md`, `docs/box-tree.md`, `docs/deferred.md` - design, progress and open items.
- `docs/MISSING_HEADERS.md` - headers that were not recovered and must be recreated.
- `recovery/` - fragments, patches and the recovery report. Not part of the build.
- `recovery/REBUILD_PLAN.md` - the phased plan to finish the missing parts.

## Rules (from docs/css-engine.md)
Port only BSD-licensed Blink files (never Blink's LGPL ones), Ladybird (BSD-2) for the gaps;
translate onto own types (C++20, STL); every ported file keeps its source/revision/licence notice.
Upstream pins: Blink `281b1cd8e528` (branch 8078), Ladybird C++ selectors `41ebdb39125d`.

## Host seam
The engine reaches its host only through `doc_dom.h` (and `<aperture/doc/doc.h>` in the
recovered code); that boundary becomes the Ladybird adapter.
