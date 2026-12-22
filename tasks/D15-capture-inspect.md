---
id: d15
name: d15-capture-inspect
repo: dantes
deps: [d4]
kind: human-verify
parallel: ""
---
# D15: `dantes-bars inspect` and the capture setup guide

> **Human-verify task.** An agent writes the tool and the guide. A person sets up the capture and runs the 🧑 checks below against a real one.

## Goal
Let a person see in a few minutes what a capture directory contains and whether it is usable for bars (D4) and tick mode (D12), instead of finding out a day later. Document how to configure Cratchet to record what dantes needs.

## Context
- Cratchet's `ingestor_config` defaults to `channels: ["ticker", "heartbeat"]`, with **no `matches`**, so a default capture yields no bars. `channels` and `products` are global to one ingestor instance: recording `level2_batch` for one product and `matches` for others takes two instances with separate `capture_dir`s.
- The recorder writes every raw frame before parsing, so any channel mix lands in the daily files `<capture_dir>/<YYYY-MM-DD>.jsonl`.
- Volume (Cratchet `docs/contract.md` §9, three products): about 36 `ticker`/s, 41 `l2update`/s, 1 `heartbeat`/s per product. Every (re)subscribe writes a `snapshot` of about 1 MB per product. Expect on the order of 1 to 3 GB a day with L2 on; measure it, do not trust this number.
- With several shards writing, `recv_ns` may not be strictly increasing within a file. D12 needs a deterministic order, so this task measures how often that happens.
- Reading and parsing: `cratchet::capture_range_reader` and `coinbase::parser`, as in `src/capture_trades.cpp`.

## Scope
- `dantes-bars inspect --captures DIR [--first-day D] [--last-day D] [--require KINDS]` in `apps/bars/`, with the logic in `src/` (testable on its own). One pass, no bar store involved. Prints JSONL:
  - one `file` line per capture file: `day`, `bytes`, `frames`, `bad_frames`, `first_recv` and `last_recv` (RFC 3339), `recv_out_of_order` (frames whose `recv_ns` is below the previous frame's), `longest_gap_s` between consecutive frames, and `frames_by_kind`, a map from kind (`match`, `last_match`, `ticker`, `heartbeat`, `snapshot`, `l2update`, `subscriptions`, `error`, `unknown`) to a map from product to count;
  - one `summary` line: the same counts over all files, the products seen, and `warnings`, a sorted list of strings from: `no_match_frames`, `no_l2_frames`, `no_ticker_frames`, `no_heartbeat_frames`, `recv_not_monotonic`, `gap_over_5s`, `bad_frames`, `error_frames`.
- `--require KINDS` (comma list of `match`, `ticker`, `l2`, `heartbeat`): exit 1 if any is absent from the files read. Otherwise exit 0. Exit 2 on bad arguments, 3 on an unreadable directory.
- `docs/capture.md`: what to record for bars only (`matches`, `heartbeat`, one instance, all products) and for tick mode (`matches`, `ticker`, `level2_batch`, `heartbeat`, a separate instance for one product, its own `capture_dir`); how to run `inspect`; what each warning means; a storage budget section that says to measure `bytes` per day from `inspect` after an hour and extrapolate; a retention suggestion.
- A README pointer to `docs/capture.md`.

## Out of scope
- Changing Cratchet or LedgerFlux deployments, or starting captures.
- Compression, rotation policy or retention automation.
- Reordering or repairing captures.

## Acceptance criteria
- [ ] Unit tests on hand-written captures (small, committed under `tests/data/capture_inspect/`): kind counting per product, the out-of-order count, `longest_gap_s`, each warning, `--require` exit codes, a malformed line (exit 3 with a clear message).
- [ ] Output is deterministic (sorted keys, no wall clock): two runs are byte-identical.
- [ ] `docs/capture.md` exists and its example commands match the CLI.
- [ ] 🧑 With a real capture of the recommended tick-mode config running for at least 30 minutes, `inspect --require match,ticker,l2,heartbeat` exits 0. Record `bytes` per hour, `recv_out_of_order` and `longest_gap_s` in the PLAN.md ledger.

## Verify
```sh
ctest --preset dev -R 'capture_inspect|inspect' && ctest --preset asan -R 'capture_inspect|inspect'
```

## Hand-off
The `dantes-bars inspect` CLI and its JSON shape (D12 and D16 rely on the warnings and the recv ordering result), and `docs/capture.md`.
