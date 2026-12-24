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

## Bars from captures

`dantes-bars build` makes 1-minute bars from the `match` frames in Cratchet's daily capture files
(`<dir>/<YYYY-MM-DD>.jsonl`), and `dantes-bars diff` compares two bar stores. Together they check
the capture pipeline against Coinbase's REST candles.

```bash
dantes-bars build --captures /data/capture --product BTC-USD --out /data/bars-capture > build.jsonl
# last line: {"type":"build",...,"complete_start":"2026-12-01T00:01:00Z","complete_end":"2026-12-01T23:58:00Z"}
dantes-backfill --product BTC-USD --start 2026-12-01T00:01:00Z --end 2026-12-01T23:58:00Z --out /data/bars
dantes-bars diff --a /data/bars-capture --b /data/bars --product BTC-USD \
  --start 2026-12-01T00:01:00Z --end 2026-12-01T23:58:00Z --gaps build.jsonl
```

- Trades are bucketed by trade time. Open and close are the first and last trade by `trade_id`
  (arrival order does not matter), and a repeated `trade_id` is dropped. `last_match` snapshots
  are skipped.
- Only minutes the capture saw completely are written: the minute the capture started in is
  partial, and so is any minute that ended less than 5 s before the last frame. `build` prints
  that range (`complete_start`, `complete_end`) in its JSON summary line, the last line it prints;
  use it as `--start` and `--end` for the diff. Write to a root separate from the REST bars
  (`/data/bars-capture`).
- Coinbase trade ids are consecutive, so a jump in the ids the capture saw means dropped frames
  (a reconnect, a restart). `build` prints one `gap` line per jump before the summary, with the
  missing ids and the minutes they could have changed (`affected_start`, `affected_end`), and
  counts them in the summary (`trade_gaps`, `trades_missing`). Trades lost before the first or
  after the last id seen cannot be detected.
- `diff` requires open, high, low and close to match exactly and volume within `--volume-tol-ppm`
  (default 1000 = 0.1%). It prints one JSON line per mismatching minute (`missing_a`,
  `missing_b` or `differs`, with the differing `fields`), then a `summary` line. Exit code 0 within
  tolerance, 1 over it, 2 on bad arguments (including a window that is not minute aligned or has
  start >= end), 3 if a store cannot be read or both stores are empty in the window (nothing was
  compared).
- `diff --gaps build.jsonl` (save `build`'s output to a file) marks each mismatch whose minute
  lies in a gap as `"explained":true`, and the summary counts `explained` and `unexplained`
  mismatches. The exit code is unchanged: an explained mismatch is still data the capture lost.
  **Unexplained** mismatches are the ones that point at a bar-builder or bucketing bug. Minutes with no trades are
  absent on both sides and are not reported.
- To cross-check a fresh day: let Cratchet capture for a day, wait for the REST candles of that
  day to be final, then run the three commands above. Any mismatch inside the complete range is a
  real discrepancy: a dropped frame or reconnect gap on the capture side, or a bar-builder bug.
- `tests/data/bars/` holds a small synthetic capture and REST pair used by the tests. It is not
  recorded from the live feed, so the real-data check above is still worth running once.

Before bars or ticks can be built, the capture has to record the right channels (`matches`, and
`level2_batch` for tick mode). `docs/capture.md` says what to record, and `dantes-bars inspect
--captures DIR [--require match,ticker,l2,heartbeat]` shows what a capture directory holds and
whether it is usable. `dantes-bars health` measures when the order book rebuilt from the L2 frames
can be trusted (`docs/book-health.md`).

`dantes crosscheck` runs the build, backfill and diff steps above for yesterday's capture every
day and speaks up only on a problem; see `docs/ops.md`.

## Adding code

- App: create `apps/<name>/main.cpp` and add `dantes_add_app(<name>)` to `apps/CMakeLists.txt`.
  The binary is `dantes-<name>`.
- Test: create `tests/<name>_test.cpp` (GoogleTest) and list it in `tests/CMakeLists.txt`.

See `CLAUDE.md` for conventions and the checks to run before finishing.

## Local Slurm cluster

`docker-compose.slurm.yml` runs a small Slurm cluster in containers: munge, MariaDB, `slurmdbd`,
`slurmctld` and three compute nodes `c1`-`c3` (partition `batch`, 2 cores each, accounting on,
`JobRequeue=1`). Images are built for the host architecture (arm64 on Apple Silicon, amd64 in CI);
the Docker VM needs at least 2 CPUs. Needs Docker Compose 2.17+.

```bash
docker compose -f docker-compose.slurm.yml up -d --build   # first build compiles dantes, a few minutes
docker compose -f docker-compose.slurm.yml exec slurmctld sinfo   # 3 idle nodes after ~60 s
scripts/slurm-smoke.sh            # 10-task array job, all COMPLETED in sacct, spread over nodes
scripts/slurm-requeue-test.sh     # stops c2 mid-job; its tasks requeue and finish elsewhere
docker compose -f docker-compose.slurm.yml down -v         # wipe everything (key, DB, results)
```

- **Run a command on the controller:** `docker compose -f docker-compose.slurm.yml exec -T slurmctld <cmd>`
  (the working directory there is `/results`).
- **Mounts:** `/data` read-only on `slurmctld` and `c1`-`c3` (bars); `/results` read-write and shared
  by the same containers; `/opt/dantes/bin` (read-only by convention, baked into the `slurmd` image)
  holds the `dantes-*` binaries built with the `release` preset. It is on `PATH` in a shell on the
  nodes (`docker compose exec c1 ...`), but jobs inherit the submitter's environment, so batch scripts
  must call `/opt/dantes/bin/dantes-*` by absolute path.
  Set `DANTES_DATA_DIR` / `DANTES_RESULTS_DIR` to a host path to bind-mount instead of using the
  named volumes `dantes-data` / `dantes-results`.
- **Secrets:** the munge key is generated into the `munge-key` volume on first start and is never
  committed. The MariaDB password defaults to `slurm` for local use only (the database is not
  published); override it with `SLURM_DB_PASSWORD`.
- **Privileged nodes:** `c1`-`c3` run `privileged: true`. slurmd 23.11 always sets up a cgroup v2
  scope for its step daemons and there is no systemd in the containers, so `cgroup.conf` sets
  `IgnoreSystemd=yes` and `entrypoint.sh` pre-creates the scope under a writable `/sys/fs/cgroup`.
  Local development only; do not reuse this on a shared host.
- **Failure detection:** `SlurmdTimeout=20`, so a stopped node goes DOWN after about 20 s and its
  `--requeue` jobs are requeued. Restart it with `docker compose -f docker-compose.slurm.yml start c2`
  (`ReturnToService=2` brings it back).
- Config lives in `docker/slurm/` (`slurm.conf`, `slurmdbd.conf`, one Dockerfile per role).
