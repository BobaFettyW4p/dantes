---
id: d3
name: d3-backfill
repo: dantes
deps: [d2]
kind: agent
parallel: "D5, D13"
---
# D3: `dantes-backfill`, Coinbase REST candles to `BarStore`

## Goal
`dantes-backfill --product BTC-USD --start 2023-01-01 --end 2025-01-01 --out /data/bars` fills the store with 1-minute bars. It's resumable and polite about rate limits.

## Context
- The endpoint is public, with no auth: `GET https://api.exchange.coinbase.com/products/<product>/candles?granularity=60&start=<rfc3339>&end=<rfc3339>`.
- It returns at most **300** candles per request, as `[[time_s, low, high, open, close, volume], ...]`, **newest first**. Prices are JSON numbers. Convert them with D2's round-half-even `double`-to-`fixed` helper, and document the precision caveat in `docs/bar-format.md`.
- Public rate limit: about 10 req/s per IP. Target 3 req/s by default, with exponential backoff on 429 and 5xx responses. Reuse cratchet's backoff logic if it's in `cratchet::core`, and otherwise write a small local one.
- Minutes with no trades are **missing** from the response. Don't fill them in.
- HTTP client: add `curl` (libcurl) through vcpkg. Don't link `cratchet::net`.
- Parse the JSON with simdjson.

## Scope
`apps/dantes-backfill/`, a small `src/coinbase_rest.cpp` (URL building, response parsing and the request window iterator), and tests that use recorded JSON fixtures in `tests/data/rest/`. **No network access in unit tests.**

## Behavior
- Walks [start, end) in 300-minute windows, writing each window through `BarStore::write`, which is idempotent.
- Resumes: on startup, it finds the last stored `ts_open_ns` for the key and continues from there, unless `--force` is given.
- Supports `--products BTC-USD,ETH-USD`, `--rate`, `--dry-run`, and prints progress.
- Exit codes: 0 on success, nonzero if a window keeps failing after retries.

## Acceptance criteria
- [ ] Parser tests on the fixtures: correct order (reversed to oldest first), gaps preserved, prices converted exactly per the helper.
- [ ] The window iterator covers [start, end) with no overlap or holes, including at DST-irrelevant UTC boundaries and when `end` isn't a multiple of 300 minutes.
- [ ] A manual smoke test fetches one day of BTC-USD. It gives about 1440 bars (fewer if there were gaps) and matches spot checks against the Coinbase UI.

## Verify
```sh
ctest --preset dev -R backfill && ctest --preset asan -R backfill
./build/dev/apps/dantes-backfill/dantes-backfill --product BTC-USD --start 2025-01-01 --end 2025-01-02 --out /tmp/bars
```

## Hand-off
The `dantes-backfill` CLI and the `/data/bars` population procedure, documented in the README. D4 uses the REST bars as its reference.
