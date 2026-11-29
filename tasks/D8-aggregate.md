---
id: d8
name: d8-aggregate
repo: dantes
deps: [d6]
kind: agent
parallel: "D7, D11"
---
# D8: `dantes-aggregate`

## Goal
After a sweep's array job finishes, collect `<results>/<job>/*.json` into one `summary.csv`, and report any tasks that are missing or failed.

## Context
- The result schema is in `docs/result-schema.md` (D6).
- It runs as a Slurm job with `--dependency=afterok:<array_job>` (wired up in D9). It's also runnable by hand.
- Postgres loading is done in D10 by the Python tool, which reads `summary.csv`. Keep this binary free of database dependencies.

## Scope
- `apps/dantes-aggregate/`. Usage: `dantes-aggregate --results /results/<job> --expect N [--out summary.csv]`.
- Columns: `index`, `run_id`, `strategy`, the flattened `params.*` (the union of keys, sorted), `product`, `bar`, `start`, `end`, `fees_bps`, `slippage_bps`, `status`, then every metric (sorted).
- Rows are sorted by index. Missing indices from 0 to N-1 are listed on stderr and also written to `missing.txt`. The exit code is nonzero if anything is missing or errored, but the CSV is still written.
- The output is deterministic.

## Acceptance criteria
- [ ] Tests: a full set, a missing index, an error result, and heterogeneous parameter keys (strategies mixed in one sweep).
- [ ] Two runs give byte-identical CSV.

## Verify
```sh
ctest --preset dev -R aggregate && ctest --preset asan -R aggregate
```

## Hand-off
- The `summary.csv` column contract, documented in `docs/result-schema.md`.
- Exit-code semantics, which D9 uses to mark a sweep as failed.
