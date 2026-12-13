# dantes

A crypto backtester: bar data from Coinbase, a deterministic C++20 engine built on
[`cratchet::core`](https://github.com/BobaFettyW4p/cratchet), and batch sweeps on Slurm.
This repo is currently a scaffold (presets, CI, tooling); the engine arrives task by task.
See [PLAN.md](PLAN.md) for the architecture and roadmap, and [`tasks/`](tasks/) for the cards.

## Build

Needs Clang 18, CMake 3.25+, Ninja and [vcpkg](https://github.com/microsoft/vcpkg) with
`VCPKG_ROOT` set. `docker/dev.Dockerfile` provides all of it (`scripts/in_container.sh <cmd>`
runs a command in the `dantes-dev` image).

```bash
cmake --preset dev        # also: asan, tsan, release
cmake --build --preset dev
ctest --preset dev
```

Cratchet is built from the overlay port in `ports/cratchet/`. To bump it, edit `REF` in
`ports/cratchet/portfile.cmake`.

## Populating `/data/bars`

`dantes-backfill` fills the bar store with 1-minute bars from Coinbase's public REST candles
(no credentials; about 300 candles per request, paced at 3 requests/s by default, exponential
backoff on 429/5xx):

```bash
dantes-backfill --product BTC-USD --start 2023-01-01 --end 2025-01-01 --out /data/bars
dantes-backfill --products BTC-USD,ETH-USD --start 2023-01-01 --end 2025-01-01 --out /data/bars
```

- The range is `[start, end)` in UTC; times are `YYYY-MM-DD` or RFC 3339, minute aligned.
- It is resumable: it continues after the last stored bar in the range. Rerun the same command
  after an interruption. `--force` refetches everything (writes are idempotent upserts).
- `--rate N` (requests/s), `--retries N` (per window, default 6), `--dry-run` (print the request
  URLs only). Exit code 0 on success, 1 if a window keeps failing, 2 on bad arguments.
- Minutes without trades are absent from Coinbase's response and stay absent in the store.
  Prices are converted from JSON doubles; see the precision note in `docs/bar-format.md`.
- Two years of one product is about 2,400 requests, roughly 15 minutes at the default rate.

## Adding code

- App: create `apps/<name>/main.cpp` and add `dantes_add_app(<name>)` to `apps/CMakeLists.txt`.
  The binary is `dantes-<name>`.
- Test: create `tests/<name>_test.cpp` (GoogleTest) and list it in `tests/CMakeLists.txt`.

See `CLAUDE.md` for conventions and the checks to run before finishing.
