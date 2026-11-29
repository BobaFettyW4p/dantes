---
id: d4
name: d4-bars-from-captures
repo: dantes
deps: [d2, d3, c3, c4]
kind: agent
parallel: "D6, D11"
---
# D4: `dantes-bars`, building bars from Cratchet captures and checking them against REST

## Goal
Build 1m bars from captured `matches` frames, and diff them against the REST candles. This validates both the bar builder and the capture pipeline.

## Context
- Captures are daily `capture/<YYYY-MM-DD>.jsonl` files (C4). Read them with `cratchet::capture_reader`, parse them with `cratchet::coinbase::parser`, and keep `coinbase::match` frames (C3).
- Bucket on the **trade time** (`match.time`), not the receive time.
  - open is the first trade by `trade_id` in the bucket, close is the last, high and low are the max and min, and volume is the sum of sizes.
  - Deduplicate by `trade_id`, because reconnects can replay frames.
- Coinbase REST candles are computed the same way, so OHLC should match **exactly** and volume should match within 0.1%. Any minute that differs gets reported. Partial first and last minutes of a capture (where the capture started or stopped mid-minute) are expected to differ. Detect them and exclude them.

## Scope
- `apps/dantes-bars/` with two subcommands:
  - `build --captures <dir> --product P --out <bars-root>` writes through `BarStore`, under the bar key, as a separate source. Use the root `/data/bars-capture` so REST bars aren't overwritten.
  - `diff --a <root> --b <root> --product P --start --end` prints per-minute mismatches and a summary, and exits nonzero over tolerance.
- `src/bar_builder.cpp`: a pure function from a match stream to bars, testable on its own.

## Acceptance criteria
- [ ] Unit tests on a synthetic match stream: bucket edges, out-of-order frames, duplicate `trade_id`s, and empty minutes (no bar).
- [ ] A test using a real capture fixture together with a recorded REST fixture for the same window passes the diff, with partial minutes excluded.
- [ ] `diff` output is deterministic and machine-readable (JSONL per mismatch plus a summary line).

## Verify
```sh
ctest --preset dev -R 'bar_builder|bars' && ctest --preset asan -R 'bar_builder|bars'
```

## Hand-off
The `dantes-bars build|diff` CLI, and a README note on running the cross-check on a fresh day of captures.
