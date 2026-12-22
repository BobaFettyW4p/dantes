# Bar file format, version 1

Implemented by `make_binary_bar_store` (`src/binary_bar_store.cpp`). Nothing else may depend on
this layout; use the `BarStore` interface (`include/dantes/bar_store.hpp`).

## Path

`<root>/<product>/<bar>/<yyyy-mm>.bin`, e.g. `/data/bars/BTC-USD/1m/2025-03.bin`.

- `<product>`: 1-16 bytes of `[A-Za-z0-9_-]`.
- `<bar>`: the bar size as `<n>d` if divisible by 86400 s, else `<n>h` if by 3600 s, else
  `<n>m` if by 60 s, else `<n>s`. Bar sizes must divide one day.
- `<yyyy-mm>`: the UTC month containing `ts_open_ns` of every record in the file.
  Supported timestamps: 1900-01-01 up to (excluding) 2200-01-01.

## Header (64 bytes, little-endian)

| Offset | Size | Field |
|---|---|---|
| 0 | 8 | magic `DNTSBAR\0` |
| 8 | 2 | `u16 version` = 1 |
| 10 | 2 | `u16 record_size` = 48 |
| 12 | 4 | `u32 bar_seconds` |
| 16 | 1 | `i8 scale_exp` = 8 |
| 17 | 16 | `char product[16]`, NUL padded (no terminator needed at 16 bytes) |
| 33 | 7 | zero padding |
| 40 | 8 | `u64 record_count` |
| 48 | 4 | `u32 crc32` of the record bytes (IEEE 802.3, as zlib) |
| 52 | 12 | reserved, zero |

## Records

`record_count` packed 48-byte records follow the header, so the file size is exactly
`64 + 48 * record_count`:

| Offset | Type | Field |
|---|---|---|
| 0 | i64 | `ts_open_ns` (UTC ns, aligned to the bar size) |
| 8 | i64 | `open` |
| 16 | i64 | `high` |
| 24 | i64 | `low` |
| 32 | i64 | `close` |
| 40 | i64 | `volume` (base currency) |

Prices and volume are fixed-point: `value = raw * 10^-8`.

Records are sorted by strictly increasing `ts_open_ns` (no duplicates). **Gaps are absent
records**; the store never synthesizes bars.

## Reading and writing

- Readers `mmap` each month file and validate it completely before returning (magic, version,
  record size, scale, bar size, product, size vs `record_count`, CRC, ordering, month bounds).
  Any failure is an `Error` from `read()` (`corrupt`, or `mismatch` for a wrong product or bar
  size). `BarReader::next_chunk()` returns one span per month, pointing into the mapping.
- Writes are an upsert by `ts_open_ns`: input is sorted, de-duplicated (last wins), merged with
  the existing month file (new bars replace old ones), written to `<file>.tmp.<pid>`,
  fsynced and renamed over the target. A corrupt existing file makes the write fail rather than
  being overwritten. A call spanning several months is atomic per file, not across files.
- Platform: little-endian only (enforced by `static_assert`).

## Precision of REST-backfilled bars

`dantes-backfill` reads Coinbase REST candles, where prices and volume are JSON *numbers*. They
are parsed as IEEE doubles and converted with `fixed_from_double` (exact round-half-to-even at
the 8th decimal on the double's true binary value). A double carries about 15-17 significant
digits, so a value that Coinbase printed with more digits than that (for example a volume with
8 decimals above roughly 10^7 units) can differ from the exchange's decimal by a few units of
1e-8. Typical prices (`93455.5`) and volumes (`12.34567891`) convert exactly to their decimal
text. Bars built from captures (`dantes-bars build`) go through the same conversion: Cratchet's
parser decodes `match` prices and sizes to doubles, and `fixed_from_double` turns them into fixed
point. That is exact for the usual magnitudes, and the 0.1% volume tolerance of `dantes-bars diff`
covers the rest.
