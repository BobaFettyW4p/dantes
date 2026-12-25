---
name: verify
description: How to prove a dantes change works before finishing, which checks to run for the paths you touched, and how to report the result. Use before any final message.
---

# Verify before you finish

`scripts/verify.sh <tier>` is the single entrypoint. It prints one `PASS`, `FAIL` or
`SKIP (<reason>)` line per check and a summary line. Exit codes: `0` all passed, `1` a check
failed, `77` something could not run, which means **not verified**, never a pass.
`--list` shows a tier's checks without running them; `--keep-going` continues after a failure.

## Always

1. Run `scripts/verify.sh fast` (dev build with warnings as errors, `ctest`, clang-format). It
   needs no Docker. Fix formatting with `clang-format-18 -i <files>`.
2. Run the `asan` and `tsan` build and test steps exactly as `CLAUDE.md` lists them, and the
   clang-tidy command from `CLAUDE.md`.
3. Add or update GoogleTest tests for behavior you changed.

## Extra checks by touched path

| Touched | Also do |
|---|---|
| `src/engine`, strategies, anything affecting output | Determinism: run `dantes-bt` twice on the same input and `diff` the outputs; they must be byte-identical. |
| `apps/` (CLI) | Run the built binary with the card's sample input or a fixture from `tests/data/` and show the output. |
| `src/` bar storage, `BarStore` | Run the store tests; nothing outside the implementation may use the on-disk layout. |
| sweep, manifest, sbatch or Slurm code | Unit-test script and SQL generation; the sandbox cannot run Slurm or Postgres. |
| `scripts/verify.sh` | Run `scripts/verify-selftest.sh`. |
| `.github/` | Only YAML validity can be checked here. |

## The `full` tier

`scripts/verify.sh full` is `fast`, then asan, tsan and clang-tidy, then `slurm-smoke.sh` and
`e2e-sweep.sh`, which need Docker and a running compose stack. In the sandbox those report
`SKIP (docker unavailable)` and the exit code is `77`. That is expected. The host-side review
runs `full` using the script from `main`.

## Final message

- List each check with its exact result (command and `PASS`/`FAIL`, or the relevant output).
- List separately what could not be run and why (no Docker, Slurm, Postgres, network).
- Never write "verified", "should work" or "tested" without command output to back it. If you
  did not run it, say so.
- If a failure looks unrelated to your change, report it; do not "fix" it.
