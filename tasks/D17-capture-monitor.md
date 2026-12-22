---
id: d17
name: d17-capture-monitor
repo: dantes
deps: [d15]
kind: human-verify
parallel: ""
---
# D17: capture monitor and retention (`dantes monitor`)

> **Human-verify task.** An agent writes and tests the tools. A person installs the cron jobs on the capture host and checks that the email arrives (🧑 below).

## Goal
Notice within the hour when the capture has stopped or is incomplete, or when the disk is filling, and keep the raw captures from growing without bound. Captures cannot be rebuilt (L2 history cannot be backfilled), so a silent outage is data lost for good.

## Context
- Captures are daily files `<DIR>/<YYYY-MM-DD>.jsonl` of `{"recv_ns": <int>, "msg": "<raw frame>"}` lines (Cratchet C4). A day can be several GB, so a monitor that runs often must read **only the tail** of the newest file.
- Notification is **email through cron**: cron mails whatever a job prints, and `MAILTO` sets the recipient. So a tool prints **nothing** and exits 0 when everything is fine, and prints one short line per problem to stderr and exits 1 otherwise. No other notification channel is in scope.
- `dantes-bars inspect` (D15) reports what a capture contains by scanning whole files. It is the right tool for a one-off check, too heavy for every few minutes. Frame kinds and the `--require` vocabulary (`match`, `ticker`, `l2`, `heartbeat`) are defined there.
- Retention: files are named by UTC day, so age comes from the name, never from the modification time. Weeks of raw captures are enough (see PLAN.md); the bar stores and check reports are tiny and are never deleted by this tool.
- The Python CLI lives in `tools/dantes/` (stdlib only, `uv`, `ruff`, `pytest`). Do not add dependencies. Reading the wall clock is fine here (this is tooling, not the engine), but pass the clock into the functions so tests can fix it.

## Scope
- `dantes monitor capture --captures DIR [--max-age-s 300] [--require match,ticker,l2,heartbeat] [--min-free-gb 50] [--tail-mb 4] [--json]`:
  - The newest `<YYYY-MM-DD>.jsonl` exists and is not older than the current or previous UTC day.
  - Its last complete line is at most `--max-age-s` older than now (by the frame's `recv_ns`).
  - Within the last `--tail-mb` megabytes of that file, each required kind has appeared. Kind detection is by the frame's `"type"` field, not a full parse. `l2` means `snapshot` or `l2update`; `match` ignores `last_match`. A kind that is legitimately slow (a quiet product's `match`) gets a more lenient window: document the defaults.
  - Free space on the filesystem holding DIR is at least `--min-free-gb`.
  - A truncated last line (the writer is mid-write) is ignored, not an error.
  - On success: print nothing (or, with `--json`, the status object), exit 0. On problems: one line each on stderr, for example `capture: newest frame is 1420 s old (max 300 s)`, exit 1. Exit 2 on bad arguments, 3 if DIR does not exist.
- `dantes monitor retain --captures DIR --keep-days N [--apply]`:
  - Considers only files named `<YYYY-MM-DD>.jsonl`; anything else in DIR is never touched.
  - Dry run by default: prints the files it would delete. `--apply` deletes them and prints each deletion.
  - Refuses `--keep-days` below 3 (the daily cross-check, D18, needs yesterday and the day after), and never deletes a file whose date is within the last `N` days or in the future.
- `docs/ops.md`: example crontab lines for both tools (`MAILTO=...`, every 10 minutes for `capture`, daily for `retain`), the defaults and what each message means, and how to test that mail works from the host.
- Tests in `tools/dantes/tests/` with a fixed clock and temporary directories.
- A README pointer in `tools/dantes/README.md`.

## Out of scope
- Any channel other than email through cron, or the daily REST cross-check (D18).
- Full-file scans, trade-id gap detection (that is `dantes-bars build`).
- Compression, cloud copies, or deleting anything other than capture files.

## Acceptance criteria
- [ ] Tests: healthy capture prints nothing and exits 0; stale newest frame; missing today's file but yesterday's present within the allowed window; a required kind missing from the tail; low free space (inject the free-space function); a half-written last line; a file for a future date; an empty file; DIR missing.
- [ ] `retain` tests: files outside the window are listed in the dry run and untouched; `--apply` deletes exactly those; files with other names survive; `--keep-days 2` is refused; the date comes from the name even when mtimes are fresh.
- [ ] `ruff` is clean, and no network or real wall clock in tests.
- [ ] 🧑 On the capture host: `echo test | mail -s test <you>` arrives; the cron jobs from `docs/ops.md` are installed; stopping the capture produces an email at the next run; `retain` without `--apply` lists only old files, and with `--apply` removes them.

## Verify
```sh
cd tools/dantes && uv run pytest -q && uv run ruff check .
```

## Hand-off
`dantes monitor capture|retain`, their exit codes and message formats, and `docs/ops.md` (D18 adds its own crontab line to it).
