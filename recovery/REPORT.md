# Vortex Browser – recovery report (2026-12-09)

Scope: only the NVMe (nvme0n1: /, /home, /nix), only Vortex material.
The project folder ~/Dokumenty/Projects/Vortex_Browser no longer exists; no btrfs snapshots, Trash empty, no git remote found.

## What was rebuilt, and from what
| Folder | Source | Quality |
|---|---|---|
| rebuilt_files/ (64 files, 27 in engine/css) | ~/.claude-2 transcripts: Write calls + successful Edit replays + file-history backups + heredocs | Whole files. State as of that edit, mostly 2 Nov. Later shell-side edits (sed -i etc.) NOT captured. |
| bash_stitched/full/ | cat/sed output in transcripts | docs/css-engine.md (464 lines) etc. Complete. |
| bash_stitched/partial/ | sed/cat/rg ranges | Fragments only: layout/block.cc, bridge.cc, out_of_flow.cc, inline/, grid.cc, cascade/, values/ ... |
| codex_patches/ (32) | ~/.codex/archived_sessions (7 Nov session) | Diffs, not full files: grid.cc, layout tests, deferred.md. No full-file adds. |
| from_your_zip/ | your zip, unchanged | flex.cc, replaced.cc, sizes.cc, block.cc, layout.h, hints.cc (newer revision than rebuilt_files). |

## Not recoverable from these sources
Sessions from 30 Oct – 1 Nov (when the engine was first written) are gone from .claude-2, so most of cascade/, parser/, selectors/, values/longhands, layout/flex.cc, layout/block.cc (full), bridge.cc (full) exist only as fragments.
Different fragments may come from different revisions - nothing here is guaranteed to build.

~/.config/vortex/ (profile: cookies, history, bookmarks) was left untouched.

## Second sweep (added same day)
- job_leftovers/: from ~/.claude/jobs/ac776494/tmp - parser.cc.orig (COMPLETE 1042-line CSS parser, Blink port, 30 Oct), kw.cc / kwset.cc (property keyword tables), helper scripts, and the symbol list (244 aperture:: symbols) of the compiled `sweep` test binary.
- Searched with no further Vortex source found: whole NVMe filesystems by file name and by content (engine namespace strings), /tmp, ~/.cache, btrfs snapshots/Trash, all Codex rollouts, Claude project dirs. Codex shell outputs could not be reliably attributed to files (chained/piped commands), so none were kept.
- Remaining option: raw-block carving of nvme0n1p2 (needs root), as in the earlier zip.
