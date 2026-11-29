---
id: d13
name: d13-parquet-backend
repo: dantes
deps: [d2]
kind: optional
touches_ci: true
parallel: "D3, D5"
---
# D13 (optional): Parquet `BarStore` backend

## Goal
A second `BarStore` implementation backed by Parquet, so the bar data can be read by pandas, DuckDB and Polars. No callers change.

## Context
- The `BarStore`/`BarReader` interface and the binary format are in D2 (`docs/bar-format.md`). This task proves the interface is format-agnostic.
- Arrow/Parquet is a heavy vcpkg dependency. Put it behind a CMake option, `DANTES_WITH_PARQUET` (OFF by default), so the default build and CI stay fast. Add a separate CI job that turns it ON.

## Scope
- `src/parquet_bar_store.cpp`, using the same path scheme with a `.parquet` extension. Columns: `ts_open_ns int64`, OHLC and volume as int64 fixed-point, with the `scale_exp=8` stored in file metadata. Optionally add DECIMAL logical types.
- `make_bar_store(uri)`: a factory choosing the backend by scheme or extension, for example `binary:///data/bars` or `parquet:///data/bars-pq`.
- Add a `dantes-bars convert --from <uri> --to <uri>` subcommand, or a small `dantes-convert` app.
- Run the D2 test suite against both backends, using parameterized tests.

> This card adds a CI job, so `agent-inbox pr` will stop at `needs-manual-review`.

## Acceptance criteria
- [ ] The D2 store tests pass for both backends.
- [ ] Converting binary to Parquet and back is byte-identical in the records.
- [ ] `duckdb -c "select count(*), min(ts_open_ns) from '/data/bars-pq/BTC-USD/1m/*.parquet'"` works.
- [ ] Read throughput for both backends is in the PR description.

## Verify
```sh
cmake --preset dev -DDANTES_WITH_PARQUET=ON && cmake --build --preset dev && ctest --preset dev -R bar
```

## Hand-off
`make_bar_store(uri)`. Consider switching `dantes-bt`'s `data_root` to accept a URI, and list that as a follow-up.
