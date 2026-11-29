---
id: d6
name: d6-bt-cli
repo: dantes
deps: [d5]
kind: agent
parallel: "D4, D11"
---
# D6: `dantes-bt` CLI, manifest format and result schema

## Goal
A single-run binary that a Slurm array task can call. It reads line *i* of a manifest, runs the engine, and writes one result JSON.

## Context
Slurm calls `dantes-bt --manifest m.jsonl --index $SLURM_ARRAY_TASK_ID --results /results/<job>`. See PLAN.md → *Architecture*.

## Manifest (`docs/result-schema.md` documents both formats)
One JSON object per line. Line *i* is task index *i* (0-based).
```json
{"run_id":"sweep42-0007","strategy":"sma_cross","params":{"fast":10,"slow":50},
 "product":"BTC-USD","bar":"1m","start":"2024-01-01T00:00:00Z","end":"2025-01-01T00:00:00Z",
 "fees_bps":60,"slippage_bps":5,"initial_cash":"10000","allow_short":false,
 "data_root":"/data/bars"}
```

## Result (`<results>/<index>.json`)
```json
{"schema_version":1,"run_id":"...","index":7,"manifest":{...echo of the line...},
 "dantes_version":"<git sha>","status":"ok",
 "metrics":{"total_return":...,"cagr":...,"sharpe":...,"max_drawdown":...,"trades":...,"win_rate":...,"exposure":...},
 "n_bars":525600}
```
- Keys are sorted, floats are formatted with a fixed `%.10g`, and there are **no timestamps or durations**, so output is byte-identical across runs. Slurm's `sacct` holds runtime.
- Optional `--equity-csv`: also write `<index>.equity.csv`.
- Write to `<index>.json.tmp`, then rename, so a requeued task never leaves a half-written file.
- If the bars are missing or the parameters are invalid: write a `{"status":"error","error":"..."}` result **and** exit nonzero, so `afterok` correctly blocks the aggregate job.

## Scope
`apps/dantes-bt/`, `src/manifest.cpp`, `src/result_writer.cpp`, `docs/result-schema.md`, and tests.

## Acceptance criteria
- [ ] Running the same index twice gives byte-identical files.
- [ ] Bad index, malformed line, unknown strategy and missing data each give a clear error, a nonzero exit, and an error result where possible.
- [ ] An end-to-end test: write bars to a temp store (using D2), write a 3-line manifest, run all 3 indices, then validate the JSON against the documented schema.

## Verify
```sh
ctest --preset dev -R 'bt|manifest|result' && ctest --preset asan -R 'bt|manifest|result'
```

## Hand-off
- The manifest and result schemas in `docs/result-schema.md`, and the exact `dantes-bt` CLI flags.
- D8, D9 and D10 consume these, so treat them as frozen once merged.
