# Manifest and result schema, version 1

`dantes-bt` reads one line of a manifest and writes one result file. The formats below are
what `dantes-aggregate`, the sweep CLI and the Postgres loader consume. `tests/bt_test.cpp`
reads the tables in this file and checks real results against them, so keep them in sync with
the code.

## Command line

```
dantes-bt --manifest <file.jsonl> --index <n> --results <dir> [--equity-csv]
```

| Flag | Meaning |
|---|---|
| `--manifest <file>` | Manifest file (JSON lines). |
| `--index <n>` | Non-negative integer; the 0-based line to run. In Slurm: `$SLURM_ARRAY_TASK_ID`. |
| `--results <dir>` | Output directory, created if missing. Results are `<dir>/<n>.json`. |
| `--equity-csv` | Also write `<dir>/<n>.equity.csv`. |
| `--help` | Print usage and exit 0. |

Exit codes:

| Code | Meaning |
|---|---|
| 0 | Success. `<n>.json` has `"status":"ok"`. |
| 1 | The task failed. `<n>.json` has `"status":"error"` (if it could be written; the reason is also on stderr). Slurm's `afterok` therefore blocks the aggregate job. |
| 2 | Command-line error (unknown flag, missing flag, `--index` not a non-negative integer). Nothing is written. |

Failures that give exit code 1 with an error result: index past the end of the manifest, a
manifest that cannot be read, a line that is not valid (malformed JSON, missing or unknown
fields, bad values), an unknown strategy or invalid strategy parameters, a bar store that
fails to read (corrupt file, wrong product), no bars at all in `[start, end)`, and a failure
while running the engine or writing output.

## Manifest

One JSON object per line; line *i* (0-based) is task index *i*. A trailing newline does not
start another line, `\r\n` is accepted, blank lines are malformed lines. Unknown fields are
rejected, so a misspelled option fails instead of being ignored.

```json
{"run_id":"sweep42-0007","strategy":"sma_cross","params":{"fast":10,"slow":50},"product":"BTC-USD","bar":"1m","start":"2024-01-01T00:00:00Z","end":"2025-01-01T00:00:00Z","fees_bps":60,"slippage_bps":5,"initial_cash":"10000","allow_short":false,"data_root":"/data/bars"}
```

| Field | Type | Required | Meaning |
|---|---|---|---|
| `run_id` | string | yes | Caller's identifier for the run, non-empty. Echoed. |
| `strategy` | string | yes | Registered strategy name, e.g. `sma_cross`. |
| `params` | object | yes | Strategy parameters, name to finite number. May be empty. Checked by the strategy. |
| `product` | string | yes | Product, e.g. `BTC-USD`. |
| `bar` | string | yes | Bar size: a positive integer plus `s`, `m`, `h` or `d`, dividing one day (`1m`, `5m`, `1h`, `1d`). |
| `start` | string | yes | Inclusive start, `YYYY-MM-DDTHH:MM:SSZ` (UTC, whole seconds). |
| `end` | string | yes | Exclusive end, same format, after `start`. |
| `fees_bps` | number | no | Fee in basis points of notional, in [0, 10000). Default 0. |
| `slippage_bps` | number | no | Slippage against the trader in basis points, in [0, 10000). Default 0. |
| `initial_cash` | string | yes | Starting cash as an exact decimal string, positive (`"10000"`, `"2500.5"`). |
| `allow_short` | boolean | no | Allow negative positions. Default `false`. |
| `data_root` | string | yes | Root of the bar store (`<data_root>/<product>/<bar>/<yyyy-mm>.bin`). |

## Result

`<results>/<index>.json` is one line of compact JSON followed by a newline. Rules, so that the
same task gives byte-identical files:

- Object keys are sorted.
- Integers print exactly; floating-point values print with `%.10g` (`-0` as `0`; NaN and
  infinity as `null`).
- There are no timestamps or durations. Slurm's `sacct` holds the runtime.
- The file is written to `<index>.json.tmp` and renamed, so a requeued task never leaves a
  half-written file. If the task is rerun, the new file replaces the old one.

### Result: ok

| Key | Type | Meaning |
|---|---|---|
| `schema_version` | integer | `1`. Bumped on any incompatible change. |
| `run_id` | string | From the manifest. |
| `index` | integer | The task index. |
| `manifest` | object | The manifest line, parsed and re-serialized (sorted keys, numbers as above). |
| `dantes_version` | string | Git commit the binary was built from, or `unknown`. |
| `status` | string | `"ok"`. |
| `metrics` | object | See below. |
| `n_bars` | integer | Bars the engine processed (at least 1). |

### Metrics

Definitions are in `include/dantes/metrics.hpp`. 24/7 annualization: periods per year is
365 days divided by the bar size.

| Key | Type | Meaning |
|---|---|---|
| `total_return` | number | Final equity over initial equity, minus 1. |
| `cagr` | number | Compound annual growth rate. |
| `volatility` | number | Annualized standard deviation of per-bar returns. |
| `sharpe` | number | Annualized Sharpe ratio, risk-free rate 0. |
| `max_drawdown` | number | Largest peak-to-trough fall, as a positive fraction. |
| `max_drawdown_bars` | integer | Bars from that drawdown's peak to its recovery (or to the last bar). |
| `trades` | integer | Number of fills. |
| `win_rate` | number | Share of completed round trips with positive net P&L. |
| `exposure` | number | Share of bars that close with a non-zero position. |
| `turnover` | number | Filled notional over mean equity. |

### Result: error

Written together with a nonzero exit code. `run_id` and `manifest` are present only if the
manifest line could be parsed and validated; for a bad index or a bad line they are absent.

| Key | Type | Meaning |
|---|---|---|
| `schema_version` | integer | `1`. |
| `index` | integer | The task index. |
| `run_id` | string | From the manifest (only if the line was valid). |
| `manifest` | object | The manifest echo (only if the line was valid). |
| `dantes_version` | string | As above. |
| `status` | string | `"error"`. |
| `error` | string | Human-readable reason (the same text as on stderr). |

`<index>.equity.csv` (with `--equity-csv`) has the header `ts_open_ns,cash,position,equity` and one
row per bar: the bar's open time in nanoseconds since the Unix epoch, then cash, position
quantity and equity after the bar closes, as exact decimals. It is written before the result
file, and only for successful runs.

## Aggregate: `summary.csv`

```
dantes-aggregate --results <dir> --expect <N> [--out <summary.csv>]
```

Reads `<dir>/<n>.json` (only names that are a canonical non-negative integer plus `.json`;
`.equity.csv` and `.tmp` files are ignored) and writes one CSV. `--out` defaults to
`<dir>/summary.csv`. `missing.txt` is written next to the CSV, one index per line, and removed
when nothing is missing. Both files are written via `.tmp` and rename.

Columns, in order:

1. `index`, `run_id`, `strategy`
2. `params.<key>` for every key that appears in any result's manifest (union, sorted by key)
3. `product`, `bar`, `start`, `end`, `fees_bps`, `slippage_bps`
4. `status` (`ok` or `error`)
5. every metric name that appears in any ok result (union, sorted)

Rows are sorted by `index` (numerically). A cell is empty when the value does not apply: a
parameter the row's strategy does not have, the metrics of an error row, or the manifest fields
of an error result that has no manifest. Numbers use the result formatting (`%.10g`, integers
exact; a `null` metric is empty). Fields containing `,`, `"` or a newline are quoted per RFC 4180;
lines end in `\n`. The output depends only on the result files, so it is byte-identical across runs.

A result counts as an error if `status` is not `ok`, the file is not valid JSON, or its `index`
does not match its file name. Results with an index of `N` or more are still listed, and reported
as unexpected.

Exit codes (what the sweep uses to mark a sweep failed):

| Code | Meaning |
|---|---|
| 0 | Every index in `0..N-1` has an `ok` result and there are no unexpected results. |
| 1 | The CSV was written, but some index is missing, some result is an error, or an index `>= N` exists. Details are on stderr. |
| 2 | Command-line error, `--results` is not a directory, or the CSV could not be written. |
