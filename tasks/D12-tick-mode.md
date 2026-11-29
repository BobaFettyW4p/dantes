---
id: d12
name: d12-tick-mode
repo: dantes
deps: [d6]
kind: blocked
---
# D12 ⏸: Tick mode (blocked on Cratchet Stage 2)

## Goal
Backtest on captured ticks and L2 data, with fills simulated against a reconstructed order book.

## Context
- Captures contain `matches`, `ticker` and `level2_batch` (C3 and C4).
- **Update 2026-11-29:** cratchet has an order book now (`include/cratchet/order_book.hpp`, PR #11: tick-grid integer prices, double sizes, built from `snapshot` and `l2update`, reference-checked). It's still missing the Stage 2 replay tool, which turns a capture into a book stream. When that lands, change this card's `kind` to `agent` and refine the scope.
- **Coinbase L2 has no sequence numbers** (Cratchet `docs/contract.md` §9). Book reconstruction can't detect gaps, so fills are approximate. This must be documented in `docs/tick-mode.md`, and every tick-mode result must be flagged with `"fill_model":"book_approx"`.

## Scope (to be refined when Stage 2 lands)
- `CaptureTickSource`: replays capture files in ts order through cratchet's parser and book.
- `OrderBookFill`: market orders walk the book, limit orders queue at their price level with a simple queue-position model, plus fees.
- An engine extension, or a parallel tick engine, sharing `Portfolio` and `metrics`.
- Manifest: `"mode":"tick"` plus `"captures"` instead of `bar` and `data_root`.

## Acceptance criteria (draft)
- [ ] A tick-mode run with a marketable order on a fixture capture matches hand-computed book-walk fills.
- [ ] A bar-mode vs. tick-mode sanity comparison on the same strategy and period is documented.

## Verify
To be defined when the task is dispatched.

## Hand-off
To be defined when the task is dispatched.
