---
id: d16
name: d16-book-health
repo: dantes
deps: [d15]
kind: human-verify
parallel: ""
---
# D16: product tick sizes and the order-book health check

> **Human-verify task.** An agent writes the code and tests it on hand-written data. A person runs it on a real L2 capture (🧑 below) and decides whether the book is trustworthy enough for tick mode.

## Goal
Tell, for a captured L2 feed, **when** the reconstructed order book can be trusted. D12 needs this to say how far its fills can be believed. Also give D12 the tick size of each product.

## Context
- Coinbase `level2_batch` has no sequence numbers (Cratchet `docs/contract.md` §9): a dropped `l2update` cannot be detected from the depth channel. The usable check is the **ticker cross-check**: `ticker` carries a sequenced `best_bid` and `best_ask` (`coinbase::ticker`, both optional), and the book's top of book should match it at about the same time. A fresh `snapshot` (after a reconnect) resets the book.
- `cratchet::order_book` (`include/cratchet/order_book.hpp`) takes a `tick_size` at construction and works in integer ticks. It reports `rejected_changes()`, `absent_removals()` and `is_crossed()`. A crossed book is only observed, never prevented.
- The checks see **the top of book only**. A dropped update deeper in the book stays invisible while the top agrees. Say so in the docs.
- Captures do not contain tick sizes. They come from `GET https://api.exchange.coinbase.com/products` (`id`, `quote_increment`, `base_increment`). The agent has no network, so a person saves the raw response once as `data/products.json`.
- The ticker's time axis: use the capture's `recv_ns` for ordering and for windows, not the exchange time. Ticker and l2 frames reach the recorder with different delays, so a mismatch shorter than a small skew is normal and must not count.

## Scope
- `src/product_table.cpp` and header: `parse_products(text)` for the raw `/products` response (array of objects; reads `id`, `quote_increment`, `base_increment` as exact decimals through `parse_fixed`, ignores other fields), and `load_product_table(path)`. A lookup by product id, `tick_size(product)` as a `double` for `order_book`. Errors for a missing product or a malformed file. Tests use a recorded fixture in `tests/data/products/`. No network in tests.
- `src/book_health.cpp` and header: a pure class, no clock and no I/O. Fed the parsed messages of one product in `recv_ns` order (`snapshot`, `l2update`, `ticker`), it owns an `order_book` and tracks health:
  - Unhealthy before the first snapshot, while the book is crossed, and after a top-of-book disagreement with `ticker` that lasts longer than `skew` (default 250 ms; a parameter). A disagreement means the book's best bid or best ask in ticks differs from the ticker's, when both are present.
  - A window of unhealthiness ends at the next `snapshot`. (Agreement resuming does not end it: a missed update may still be wrong deeper in the book.) Say this in the docs, with the reasoning.
  - Output: the list of unhealthy windows `[start_ns, end_ns)` with a reason (`no_snapshot`, `crossed`, `top_of_book_mismatch`), and counters: tickers checked, tickers that disagreed (including those inside the skew), snapshots seen, `rejected_changes`, `absent_removals`, healthy fraction of the observed time.
- `dantes-bars health --captures DIR --product P --products FILE [--skew-ms N] [--first-day D] [--last-day D]` in `apps/bars/`: one pass over the captures, JSONL as in `diff`: one `unhealthy` line per window, then a `summary` line. Deterministic. Exit 0 always (it measures, it does not judge), 2 on bad arguments, 3 on a read error or an unknown product.
- `docs/book-health.md`: the rules, why top-of-book only, the skew, how to read the summary, and what it cannot detect.

## Out of scope
- Using health inside a backtest (that is D12).
- Fixing or repairing books, REST book snapshots, authenticated channels.
- Fetching `/products` from the network.

## Acceptance criteria
- [ ] Unit tests on hand-written message sequences (snapshot, updates, tickers) for each of: a consistent feed has zero unhealthy time; a dropped `l2update` that moves the top of book starts a window at the first persistent disagreement and the next snapshot ends it; a ticker that leads the book by less than the skew does not count; a crossed book is unhealthy; nothing is healthy before the first snapshot; a disagreement on a missing ticker field is ignored.
- [ ] Product table tests: valid response, extra fields, missing `quote_increment`, duplicate ids, a malformed document, unknown product.
- [ ] `dantes-bars health` CLI test on a small committed capture. Output is byte-identical across runs.
- [ ] 🧑 On a real L2 capture of at least one full UTC day, run `dantes-bars health`. Record `healthy_fraction`, tickers checked and disagreeing, snapshots and `rejected_changes` in the PLAN.md ledger. Decide a threshold for D12 (for example "unhealthy windows are excluded from fills").

## Verify
```sh
ctest --preset dev -R 'product_table|book_health' && ctest --preset asan -R 'product_table|book_health'
```

## Hand-off
`product_table.hpp` and `book_health.hpp` (D12 consumes both), the `dantes-bars health` JSON shape, `docs/book-health.md`, and the measured healthy fraction in the ledger.
