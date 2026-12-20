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
