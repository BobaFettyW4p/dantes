---
id: c4
name: c4-capture-rotation
repo: cratchet
deps: [c1]
kind: agent
parallel: "C2, C3 (use a separate worktree)"
---
# C4: Daily rotation for capture files

## Goal
A long-running `cratchet run` with capture enabled writes `capture/<YYYY-MM-DD>.jsonl` (UTC), rolling over at midnight with no lost or split frames, so captures become the archive of record.

## Context
- `capture_writer` and `capture_reader` live in `include/cratchet/capture.hpp` and `src/capture.cpp`. The pipeline's optional recorder writes through `capture_writer`.
- The day is decided by the frame's **receive timestamp** (already recorded per frame), not by the wall clock at write time. That keeps rotation deterministic in tests.

## Scope
- Add a rotating writer mode, configured with a capture directory instead of a file, and keep the single-file mode for tests and back-compat. On a day change: flush, close, then open the new file. Open files in append mode, so a restart on the same day continues the file.
- Expose this in config/CLI as `capture_dir`, alongside the existing single-file option.
- Optional, only if trivial: gzip closed files. Otherwise list it as a follow-up.

## Out of scope
Uploading or retention policies, and k8s volume manifests.

## Acceptance criteria
- [ ] A test feeds frames spanning a UTC midnight and asserts two files, with every frame present exactly once and in order.
- [ ] A restart on the same day appends, and doesn't truncate.
- [ ] `capture_reader` can read the rotated files, both one by one and as a concatenated date range.

## Verify
Also run the "Before you finish" checks in the repo's `CLAUDE.md` (WERROR, clang-format-18, clang-tidy-18).
```sh
cmake --preset dev && cmake --build --preset dev && ctest --preset dev -R capture
ctest --preset asan
```

## Hand-off
The file naming `capture/<YYYY-MM-DD>.jsonl` (UTC) and the `capture_dir` config key. D4 reads these files.
