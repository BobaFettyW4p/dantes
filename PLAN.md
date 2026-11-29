# Dantes: crypto backtester plan

This plan is built to be handed to agents. Each task is one card in [`tasks/`](tasks/). The isengard dispatcher (`agent next`, see *Dispatch*) sends an agent its card plus this file, and that should be everything it needs.

## Context

The goal is a crypto backtesting system that takes batch job submissions, as 2faas2furious did. These decisions are settled:
- **Data:** crypto only, from Coinbase.
- **Resolution:** bars first. Tick and order-book level come later, through Cratchet.
- **Engine:** C++20, in this repo, built on `cratchet::core`.
- **Batch layer:** real Slurm in containers (`sbatch --array`).
- **Bar storage:** a fixed-width binary format behind a `BarStore` interface. A Parquet backend is a later goal (D13), so nothing outside the `BarStore` implementation may depend on the on-disk layout.
- **Names:** the namespace is `dantes::`. The binaries are `dantes-bt`, `dantes-backfill`, `dantes-bars` and `dantes-aggregate`, and the Python CLI is `dantes`.

Related repos (siblings of this one):
- `cratchet` (github.com/BobaFettyW4p/cratchet): the C++ Coinbase feed handler. It now also has an order book (PR #11).
- `LedgerFlux` (github.com/BobaFettyW4p/LedgerFlux): the Python and k8s pipeline (NATS, Postgres, Grafana).

## Readiness review (2026-11-28, condensed)

**Cratchet** is a good base, but needs packaging work first.
- **Reusable as is:**
  - `cratchet::tick`
  - `coinbase::parser` (ticker, heartbeat, l2 `snapshot` and `l2update`)
  - RFC 3339 to nanosecond timestamps
  - `Result<T,E>` and the simdjson helpers
  - `capture_reader` and `capture_writer`, and the deterministic replay in `tests/replay_test.cpp`
  - Its tooling bar (presets, ASan/UBSan, clang-tidy, contract CI), which dantes copies
- **Gaps:**
  - It can't be consumed as a dependency: there's no `install()`/`export()`, and includes are `BUILD_INTERFACE` only.
  - `cratchet_core` is monolithic, and its PRIVATE Boost.Beast, OpenSSL and nats.c dependencies leak into static consumers.
  - The `ticker` channel is conflated, so bars built from it are wrong. `matches` is the correct trade source, and the parser doesn't handle `match` yet.
  - Captures are raw JSONL (about 850 B per frame). They're fine as an archive, but too slow for bar sweeps.
  - Tick mode needs Cratchet's Stage 2. The order book landed in PR #11, but the replay tool is still to come. Coinbase L2 has no sequence numbers (contract §9), so book fills will be approximate.

**LedgerFlux** is useful infrastructure (minikube/skaffold, NATS JetStream, Postgres, Prometheus/Grafana), but not a history source:
- A cronjob deletes `tick_history` rows older than 1 hour.
- `max_age` is ignored when the stream is created.
- `tick_history.timestamp` is the insert time, and it's part of the unique key, so redeliveries are inserted again.
- `volume` is the size of the last trade only.
- It covers only 3 products and only `ticker`.

**Consequences:**
- Historical bars come from Coinbase REST candles (`dantes-backfill`).
- Forward recording uses Cratchet captures (`matches`, `ticker` and `level2_batch` in daily JSONL files).
- `dantes-bars` builds bars from captures and checks them against REST.
- LedgerFlux hosts Cratchet and provides Postgres and Grafana for sweep results. LedgerFlux's own correctness bugs get fixed anyway (L1–L4), but dantes doesn't depend on those fixes.

## Architecture

```
Coinbase REST candles ──► dantes-backfill ─────────────┐
Cratchet (live, in LedgerFlux k8s) ─► capture/<date>.jsonl ─► dantes-bars ─┤ (cross-check vs REST)
                                                                           ▼
                                             /data/bars/<product>/<bar>/<yyyy-mm>.bin   (shared volume)
dantes sweep sweep.yaml ─► manifest.jsonl + run.sbatch (#SBATCH --array=0-N%K) ─► sbatch
   slurmctld ─► slurmd × N (containers; /data ro, /results rw)
      task i: dantes-bt --manifest m.jsonl --index $SLURM_ARRAY_TASK_ID → /results/<job>/<i>.json
   sbatch --dependency=afterok:<job> dantes-aggregate ─► summary.csv + Postgres ─► Grafana
```

## Repo layout (copies Cratchet's tooling)

```
dantes/
  CMakeLists.txt, CMakePresets.json (dev/asan/tsan/release), vcpkg.json (+ overlay port for cratchet)
  .clang-tidy, .clang-format, .github/workflows/ci.yml
  docker/dev.Dockerfile, docker/slurm/{ctld,slurmd,dbd}.Dockerfile, slurm.conf, docker-compose.slurm.yml
  include/dantes/  event.hpp  bar.hpp  bar_store.hpp  data_source.hpp  strategy.hpp  broker.hpp
                   portfolio.hpp  metrics.hpp  engine.hpp
  src/  strategies/ (sma_cross, breakout, mean_reversion)
  apps/ dantes-bt  dantes-backfill  dantes-bars  dantes-aggregate
  tools/dantes/ (python, uv): `dantes sweep|status|results` wrapping sbatch/squeue/sacct
  docs/ bar-format.md  result-schema.md
  tests/ bench/
```

## Task index

Each card begins with a block of fields (`id`, `name`, `repo`, `deps`, `kind`) that the dispatcher reads (see *Dispatch*). Kinds:
- `agent`: dispatched automatically.
- `human`: a gate only you can do. `status: done` in the card marks it finished.
- `human-verify`: an agent does the work, and you run the checks marked 🧑 before merging.
- `blocked` and `optional`: never dispatched until you change the kind.

| ID | Repo | Kind | Task | Depends on | Card |
|---|---|---|---|---|---|
| C0 ✅ | cratchet | human (done) | Merge `stage-1-feed-handler` (PR #5) | none | [C0](tasks/C0-merge-stage-1.md) |
| C1 | cratchet | agent | Split `core` and `net` libraries | C0 | [C1](tasks/C1-split-core-net.md) |
| C2 | cratchet | agent, touches CI | install/export and `cratchetConfig.cmake` | C1 | [C2](tasks/C2-install-export.md) |
| C3 | cratchet | agent | `match` parsing and the `matches` channel | C1 | [C3](tasks/C3-matches-channel.md) |
| C4 | cratchet | agent | Daily capture rotation | C1 | [C4](tasks/C4-capture-rotation.md) |
| L1 | LedgerFlux | agent | Honor stream `max_age` | none | [L1](tasks/L1-stream-max-age.md) |
| L2 | LedgerFlux | agent | `tick_history` dedupe and schema unification | none | [L2](tasks/L2-tick-history-dedupe.md) |
| L3 | LedgerFlux | agent | Postgres credentials out of the repo | none | [L3](tasks/L3-postgres-secret.md) |
| L4 | LedgerFlux | optional | Snapshotter write debounce | L2 | [L4](tasks/L4-snapshotter-debounce.md) |
| D1 | dantes | agent, touches CI | Repo scaffold, presets, CI, agent image, `CLAUDE.md` | C2 | [D1](tasks/D1-scaffold.md) |
| D2 | dantes | agent | Bar type, `BarStore`, fixed-width binary format | D1 | [D2](tasks/D2-bar-store.md) |
| D3 | dantes | agent | `dantes-backfill` (REST candles) | D2 | [D3](tasks/D3-backfill.md) |
| D4 | dantes | agent | `dantes-bars` (captures to bars, plus a REST diff) | D2, D3, C3, C4 | [D4](tasks/D4-bars-from-captures.md) |
| D5 | dantes | agent | Bar engine core and `sma_cross` | D2 | [D5](tasks/D5-engine-core.md) |
| D6 | dantes | agent | `dantes-bt` CLI, manifest and result schema | D5 | [D6](tasks/D6-bt-cli.md) |
| D7 | dantes | human-verify | Slurm cluster in containers | D1 | [D7](tasks/D7-slurm-cluster.md) |
| D8 | dantes | agent | `dantes-aggregate` | D6 | [D8](tasks/D8-aggregate.md) |
| D9 | dantes | human-verify | `dantes` sweep CLI and an end-to-end sweep | D6, D7, D8 | [D9](tasks/D9-sweep-cli.md) |
| D10a | dantes | agent | `dantes publish` to Postgres, plus the dashboard JSON | D8 | [D10a](tasks/D10a-results-postgres.md) |
| D10b | LedgerFlux | human-verify | Provision the dantes schema and dashboard | D10a | [D10b](tasks/D10b-ledgerflux-dashboard.md) |
| D11 | dantes | agent | `breakout` and `mean_reversion` strategies | D5 | [D11](tasks/D11-more-strategies.md) |
| D12 | dantes | blocked | Tick mode (waits on Cratchet's replay tool; the book has landed) | D6 | [D12](tasks/D12-tick-mode.md) |
| D13 | dantes | optional, touches CI | Parquet `BarStore` backend | D2 | [D13](tasks/D13-parquet-backend.md) |
| D14 | dantes | optional | slurmrestd front, Slinky, pybind11 | D9 | [D14](tasks/D14-optional-extensions.md) |

## Dependency graph

```mermaid
graph LR
  C0 --> C1 --> C2 & C3 & C4
  C2 --> D1 --> D2 & D7
  D2 --> D3 & D5 & D13
  D3 & C3 & C4 --> D4
  D5 --> D6 & D11
  D6 --> D8
  D6 & D7 & D8 --> D9
  D8 --> D10a --> D10b
  D9 --> D14
  D6 --> D12
  L2 --> L4
  L1
  L3
```

## Dispatch

Tasks are dispatched by the dispatcher in isengard, `agent next`, which submits each one to `agent-inbox` (see isengard's `docs/agent-harness.md`). It reads the fields at the top of each card.
- A task is **merged** once any `agent/<id>-*` branch has a merged PR in the task's repo. Matching on the ID prefix covers retries such as `c1-split-core-net-2`.
- A task is **ready** when its kind is `agent` or `human-verify`, it isn't merged or in flight, and all its dependencies are merged.

The waves below fall out of the dependency graph on their own. They're listed only to show the expected parallelism.

| Wave | Tasks | Notes |
|---|---|---|
| 1 | L1, L2, L3, C1 | C0 is done. L2 and L3 both edit k8s manifests, so watch for conflicts. |
| 2 | C2, C3, C4 | All three are in cratchet, and each gets its own clone. Rebase on merge. |
| 3 | D1 | |
| 4 | D2, D7 | |
| 5 | D3, D5 | |
| 6 | D4, D6, D11 | |
| 7 | D8 | |
| 8 | D9, D10a | |
| 9 | D10b | |
| later | L4, D12, D13, D14 | optional or blocked |

One-time setup on the server:
- Base clones of `dantes`, `cratchet` and `LedgerFlux` under `~/agents/repos/`, each with a `<repo>.md` host note and a `<repo>.conf`.
- The images: `cratchet.conf` and `dantes.conf` use `IMAGE=cratchet-agent`, and `dantes.conf` switches to `dantes-agent` after D1. `LedgerFlux.conf` uses the default image.

## Agent conventions

These are repeated in the prompt preamble that `agent next` sends.

- **One task = one agent = one branch = one PR.** The branch is `agent/<name>`, using the card's `name`, and isengard enforces it. Agents commit and stop. They have no git credentials, never push, and never merge. Merging is always a person.
- **The sandbox.** Your repo is at `/work`. Other repos aren't mounted. If a card says to look at one, clone `https://github.com/BobaFettyW4p/<repo>` read-only into `/tmp`. Follow the repo's own `CLAUDE.md`. The repo's `CLAUDE.md` wins over this file for build commands, and the card wins for scope.
- **Stay in scope.** Do only what the card's Scope says. Put anything else under "Follow-ups" in your final message.
- **Engineering bar (C++):** C++20, the `dev` and `asan` presets with warnings as errors, clang-format and clang-tidy clean, tests for all new behavior. Match the style of the surrounding code.
- **Engineering bar (Python):** `uv`, `ruff`, `pytest`. In LedgerFlux, follow `tests/unit/...`.
- **Done means** every Verify command you can run passes, the final message checks off every Acceptance criterion (marking any 🧑 ones as left for a person), and the Hand-off items exist.
- **Interfaces are contracts.** If you have to change an earlier task's Hand-off, say so prominently in the final message.
- **Determinism:** engine output must be byte-identical across runs. That means no wall-clock reads, no unordered iteration in output, and fixed float formatting.
- **CI files:** a diff touching `.github/` stops `agent-inbox pr` at `needs-manual-review` (cards marked `touches_ci`). That's expected. A person opens that PR.
- **Secrets:** never commit credentials. The Coinbase endpoints used here are public.

## Verification (whole project)

- `ctest --preset dev` and `ctest --preset asan` pass in cratchet and dantes. Cratchet's contract CI job still passes after C1 and C2.
- Engine PnL matches the hand-worked 10-bar fixture, and two runs give byte-identical output (D5).
- `dantes-bars` built from a capture matches the REST candles: open, high, low and close exact, volume within 0.1% (D4).
- With `docker compose -f docker-compose.slurm.yml up`, `sinfo` shows 3 idle nodes. A 50-task sweep finishes with every task COMPLETED in `sacct`. Killing one slurmd mid-run causes a requeue, and the sweep still completes (D9).
