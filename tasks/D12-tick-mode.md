---
id: d12
name: d12-tick-mode
repo: dantes
deps: [d6, d15, d16]
kind: blocked
---
# D12 ⏸: Tick mode (blocked until D15 and D16 are merged and a real capture's book health is acceptable)

## Goal
Backtest on captured ticks and L2 data, with fills simulated against a reconstructed order book.

## Context
- Captures contain `matches`, `ticker` and `level2_batch` (C3, C4), recorded as described in `docs/capture.md` (D15).
- **Update 2026-12-22: no Cratchet replay tool is needed.** Cratchet's planned replay tool is paced playback for benchmarks. A backtest wants no pacing, only a deterministic event order, and everything for that exists: `capture_range_reader`, the parser and `cratchet::order_book` (PR #11). What was missing is now carded: tick sizes and the book-health check (D16), and checking that a capture holds what tick mode needs, including its `recv_ns` ordering (D15).
- **Coinbase L2 has no sequence numbers** (Cratchet `docs/contract.md` §9). Book reconstruction can't detect gaps, so fills are approximate. This must be documented in `docs/tick-mode.md`, and every tick-mode result must be flagged with `"fill_model":"book_approx"`.
- Open design points to settle when this card is refined, with D15 and D16 results on real data in hand:
  - The strategy's clock is the capture's receive time (what a live system would have seen), plus a configurable order latency. Exchange time would leak information.
  - Event order: by `recv_ns` with a stable tie-break, unless D15 shows the files are already ordered.
  - What to do with fills inside a D16 unhealthy window (exclude, flag, or report only), and the result fields that report the unhealthy fraction.
  - `match` frames give a sanity check: a simulated market fill should be plausible against the trades printed around it.

## Scope (to be refined when D15 and D16 have run on a real capture)
- `CaptureTickSource`: replays capture files in event order through cratchet's parser and book, using the D16 product table and health tracker.
- `OrderBookFill`: market orders walk the book, limit orders queue at their price level with a simple queue-position model, plus fees.
- An engine extension, or a parallel tick engine, sharing `Portfolio` and `metrics`.
- Manifest: `"mode":"tick"` plus `"captures"` instead of `bar` and `data_root`.

## Acceptance criteria (draft)
- [ ] A tick-mode run with a marketable order on a fixture capture matches hand-computed book-walk fills.
- [ ] A bar-mode vs. tick-mode sanity comparison on the same strategy and period is documented.
- [ ] Results report the share of the run spent in unhealthy-book windows.

## Verify
To be defined when the task is dispatched.

## Hand-off
To be defined when the task is dispatched.
