---
id: c3
name: c3-matches-channel
repo: cratchet
deps: [c1]
kind: agent
parallel: "C2, C4 (use a separate worktree)"
---
# C3: Parse Coinbase `match` messages and add the `matches` channel

## Goal
Cratchet subscribes to `matches` and parses every trade into a typed message, so captures contain the full trade stream needed for correct bars.

## Context
- `ticker` is conflated and skips trades, so bars built from it get the wrong high, low and volume. `matches` delivers every trade and needs no auth.
- Coinbase `match` and `last_match` messages carry `trade_id`, `sequence`, `maker_order_id`, `taker_order_id`, `time` (RFC 3339), `product_id`, `size`, `price` and `side`.
- Existing patterns to copy: the ticker and l2 types in `include/cratchet/coinbase/messages.hpp`, the dispatch in `src/coinbase/parser.cpp` (which returns `unknown` for `match` today), the subscribe channel list in `src/coinbase/subscribe.cpp`, the config in `config.cpp`, and the fixtures in `tests/data/`.
- Timestamps use the existing exact RFC 3339 to nanoseconds code in `timestamp.hpp`. Prices and sizes follow the same decimal handling as ticker.

## Scope
- Add a `coinbase::match` struct, treating `last_match` as the same type with a flag. Add parser dispatch and validation that matches the style of the ticker validation.
- Make `matches` a valid entry in the configured channels list, and include it in the subscribe message when configured.
- Tests: valid match, last_match, missing fields, a bad timestamp, and a replay of a small capture fixture containing matches.

## Out of scope
Converting matches into `cratchet::tick` or NATS output. The LedgerFlux contract is unchanged.

## Acceptance criteria
- [ ] `parse()` of a match frame returns `coinbase::match` with every field exact (prices and sizes are lossless).
- [ ] The subscribe JSON includes `"matches"` when it's configured.
- [ ] A fixture `tests/data/matches_sample.jsonl` exists and is used by the tests.
- [ ] Core tests still link only `cratchet::core`.

## Verify
Also run the "Before you finish" checks in the repo's `CLAUDE.md` (WERROR, clang-format-18, clang-tidy-18).
```sh
cmake --preset dev && cmake --build --preset dev && ctest --preset dev -R 'parser|replay|config'
ctest --preset asan
```

## Hand-off
The `coinbase::match` type and its header path. D4 consumes it to build bars.
