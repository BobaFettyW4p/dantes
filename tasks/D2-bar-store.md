---
id: d2
name: d2-bar-store
repo: dantes
deps: [d1]
kind: agent
parallel: "D7"
---
# D2: `Bar` type, `BarStore` interface and fixed-width binary format

## Goal
One canonical in-memory `Bar` type and a storage interface, with a fast, mmap-friendly binary backend. Nothing outside the backend knows the on-disk layout, so a Parquet backend (D13) can be added later without touching callers.

## Context
Decision: fixed-width binary now, with Parquet as a later goal (PLAN.md → *Context*). Prices must be exact, because the D4 cross-check requires OHLC to match exactly. That rules out `double` storage, so use fixed-point.

## Design (the contract later tasks rely on; change it only with a PR note)
```cpp
namespace dantes {
// Fixed-point: value = raw * 10^-8 (1e-8 resolution; BTC at 1e6 USD still fits in int64).
using fixed = std::int64_t;
inline constexpr int kScaleExp = 8;

struct Bar {                     // 48 bytes, trivially copyable
  std::int64_t ts_open_ns;       // UTC, bar open time, aligned to the bar size
  fixed open, high, low, close;
  fixed volume;                  // base-currency volume
};

struct BarKey { std::string product; std::chrono::seconds bar; }; // e.g. {"BTC-USD", 60s}

class BarReader {   // forward iteration over [start, end), ordered by ts_open_ns
 public: virtual ~BarReader() = default;
  virtual std::span<const Bar> next_chunk() = 0;  // returns an empty span at end
};
class BarStore {
 public: virtual ~BarStore() = default;
  virtual Result<std::unique_ptr<BarReader>, Error> read(const BarKey&, std::int64_t start_ns, std::int64_t end_ns) = 0;
  virtual Result<void, Error> write(const BarKey&, std::span<const Bar>) = 0; // idempotent upsert by ts_open_ns
};
std::unique_ptr<BarStore> make_binary_bar_store(std::filesystem::path root);
}
```
- Reuse `cratchet::Result` (or a dantes alias for it).
- Add decimal-string ↔ `fixed` conversion helpers (`parse_fixed("27123.45")`, `format_fixed`). They must be exact, with no round trip through `double`. Also add a `double`-to-`fixed` converter with explicit round-half-even, for the REST JSON numbers that D3 needs.

## On-disk format (`docs/bar-format.md`)
- Path: `<root>/<product>/<bar>/<yyyy-mm>.bin`, for example `/data/bars/BTC-USD/1m/2025-03.bin`. Months are UTC.
- A 64-byte header, little-endian:
  - magic `DNTSBAR\0`
  - `u16 version=1`
  - `u16 record_size=48`
  - `u32 bar_seconds`
  - `i8 scale_exp=8`
  - `char[16] product`
  - `u64 record_count`
  - `u32 crc32` of the records
  - reserved bytes up to 64
- After the header, packed `Bar` records sorted by `ts_open_ns`, with no duplicates. **Gaps are absent records.** The store never synthesizes bars.
- Writes go to a temp file followed by an atomic rename. A write merges with the existing month file.

## Scope
`include/dantes/bar.hpp`, `include/dantes/fixed.hpp`, `include/dantes/bar_store.hpp`, `src/binary_bar_store.cpp`, `docs/bar-format.md`, and tests.

## Out of scope
Fetching data, and resampling (1m to 5m and so on). List resampling as a follow-up.

## Acceptance criteria
- [ ] A write/read round trip is exact, across a month boundary, and when the requested range starts and ends mid-month.
- [ ] Rewriting overlapping bars upserts them, with no duplicates.
- [ ] A corrupt magic, a bad CRC, a truncated file or a wrong product or bar size each gives a clean `Error`, with no UB under ASan or UBSan.
- [ ] `parse_fixed`/`format_fixed` round-trip a table of edge cases (0, max precision, negative, missing leading zero, overflow is rejected).
- [ ] A microbenchmark in `bench/` reads 1 year of 1m bars (about 525k records) in under 50 ms on the dev machine. Report the number.

## Verify
```sh
ctest --preset dev -R 'bar|fixed' && ctest --preset asan -R 'bar|fixed'
```

## Hand-off
`Bar`, `fixed`, `BarStore`, `make_binary_bar_store` and `docs/bar-format.md`. D3, D4, D5 and D13 consume them.
