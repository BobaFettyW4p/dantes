---
id: d18
name: d18-daily-crosscheck
repo: dantes
deps: [d4, d15, d17]
kind: human-verify
parallel: ""
---
# D18: the daily capture cross-check (`dantes crosscheck`)

> **Human-verify task.** An agent writes and tests the orchestration with stand-in binaries. A person runs it on the capture host for several days and sets the thresholds from real output (🧑 below).

## Goal
Every day, compare yesterday's capture against Coinbase's REST candles and tell you only when something is wrong, with a report you can read afterwards. This turns the one-off D4 check into continuous monitoring of the capture pipeline.

## Context
- The steps already exist as binaries: `dantes-bars build` (prints `gap` lines then a `build` summary with `complete_start` and `complete_end`), `dantes-backfill` (resumable, writes REST bars), `dantes-bars diff --gaps` (prints mismatches then a `summary` with `explained` and `unexplained`). See the README section "Bars from captures" for the exact flags and JSON.
- `build` needs the capture files of the day **and the next day** (a trade at 23:59:59.9 is received after midnight), so a check for day D runs `--first-day D --last-day D+1` and cannot run before D+1's file exists.
- Pass and fail: `unexplained == 0` is healthy. Explained mismatches are capture losses, reported as completeness (`trades_missing / (trades + trades_missing)`), not as failures, unless the loss exceeds a threshold.
- Failure kinds must stay apart: **the data disagrees** (unexplained mismatches, loss above threshold) versus **the check could not run** (missing files, build or REST failure, no complete range). Otherwise a Coinbase outage looks like a bug in the data.
- Notification is email through cron (see D17): print nothing and exit 0 on success; one short line per problem on stderr otherwise.
- The tool orchestrates existing binaries as subprocesses; it does not reimplement them. It lives in the Python CLI (`tools/dantes/`, stdlib only; no new dependencies). Reading the wall clock to pick "yesterday" is fine for tooling; accept `--day` so reruns and tests are explicit.

## Scope
- `dantes crosscheck --captures DIR --bars-capture ROOT --bars-rest ROOT --reports DIR --product P[,P2] [--day YYYY-MM-DD] [--bin-dir DIR] [--max-missing-fraction F] [--volume-tol-ppm N] [--verbose]`:
  1. `--day` defaults to yesterday (UTC). If the files for D or D+1 are missing, exit 3 with a message (not yet ready, or the capture is incomplete).
  2. For each product: run `dantes-bars build`, keep its stdout as `<reports>/<day>/<product>.build.jsonl`, and read the summary line. No complete range: exit 3.
  3. Run `dantes-backfill` for the complete range into `--bars-rest` (retries are its own; a failure is exit 3).
  4. Run `dantes-bars diff --gaps <build.jsonl>` over the complete range; keep its stdout as `<product>.diff.jsonl`.
  5. Write `<reports>/<day>/<product>.json`: day, product, the build summary, the diff summary, `completeness`, and `status` (`ok`, `capture_loss` for explained mismatches within the threshold, `mismatch`, `unchecked`). Append one line with the same fields to `<reports>/history.jsonl`.
  - Exit 0 if every product is `ok` or `capture_loss` within `--max-missing-fraction`; exit 1 if any product disagrees; exit 3 if any product could not be checked (when both happen, exit 3 and report both). Exit 2 on bad arguments.
  - Quiet on success. On problems, one line per problem on stderr, for example `BTC-USD 2026-12-21: 3 unexplained mismatches (first at 2026-12-21T04:17:00Z), see <path>`.
  - Idempotent: rerunning a day overwrites that day's report files and replaces its line in the history, and the stores take upserts.
- `docs/ops.md`: add the crontab line (about 01:30 UTC, after the day's file closes and REST candles are final), what the exit codes and messages mean, and how to read `history.jsonl`.
- Tests with stand-in `dantes-bars` and `dantes-backfill` scripts in a temporary `--bin-dir`, which emit canned JSONL. No network, no real binaries.
- README pointer.

## Out of scope
- Changing `dantes-bars` or `dantes-backfill`.
- Other notification channels, Postgres or Grafana (a later step could publish the history).
- Choosing final thresholds: `--max-missing-fraction` gets a placeholder default (0.001) that the 🧑 step revises from real output.

## Acceptance criteria
- [ ] Tests, with stand-ins: all-clear (silent, exit 0, report and history written); explained mismatches within and above the threshold; unexplained mismatches (exit 1); no complete range, missing D+1 file, a failing backfill and a failing build (exit 3, nothing misreported as a data problem); two products with one of each outcome; idempotent rerun; `--day` default picks yesterday from an injected clock.
- [ ] `ruff` is clean.
- [ ] 🧑 On the capture host: the crontab line installed and run unattended for three consecutive days; the reports and history look right and match a manual `build`, `backfill` and `diff` for one of the days. A forced failure (point `--captures` at an empty directory, or stop the capture for a day) produces an email. Record the observed `completeness` and any unexplained mismatches in the PLAN.md ledger, then set `--max-missing-fraction` from them.

## Verify
```sh
cd tools/dantes && uv run pytest -q && uv run ruff check .
```

## Hand-off
`dantes crosscheck`, the report and history JSON shapes, the exit codes, and the crontab line in `docs/ops.md`.
