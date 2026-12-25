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

## Readiness review (2026-11-28; Cratchet status updated 2026-12-22)

**Cratchet** was a good base but needed packaging work first. Status of each gap:
- Consumable as a dependency (no `install()`/`export()`, monolithic `cratchet_core` leaking Boost.Beast, OpenSSL and nats.c): **fixed**, split into `cratchet::core` and `cratchet::net` (C1, PR #13) and made installable (C2, PR #14).
- `ticker` is conflated, so bars built from it are wrong; `matches` is the correct trade source: **fixed**, the parser handles `match` and `last_match` (C3, PR #15).
- Captures are raw JSONL (about 850 B per frame): **unchanged by design**. They stay the archive, and `dantes-bars` (D4) turns them into bars. Daily rotation landed with C4 (PR #16).
- Tick mode needs Cratchet's Stage 2: the order book landed (PR #11), but Cratchet's own **paced replay tool** (benchmarks, fault injection) is not built, and dantes does not need it: tick mode reads captures directly (D12, with D15 and D16 as prerequisites).
- Coinbase L2 has no sequence numbers (contract §9), so book fills will be approximate. Unchanged.
- Also landed in Cratchet, not planned here: parser fuzzing (PR #12) and an SPSC ring buffer (PR #17).

**LedgerFlux** is useful infrastructure (minikube/skaffold, NATS JetStream, Postgres, Prometheus/Grafana), but not a history source:
- A cronjob deletes `tick_history` rows older than 1 hour.
- `max_age` is ignored when the stream is created.
- `tick_history.timestamp` is the insert time, and it's part of the unique key, so redeliveries are inserted again.
- `volume` is the size of the last trade only.
- It covers only 3 products and only `ticker`.
- As of 2026-12-22 no PR for L1 to L3 has merged, so all of this still holds.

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
  CMakeLists.txt, CMakePresets.json (dev/asan/tsan/release), vcpkg.json, ports/cratchet/ (overlay port)
  .clang-tidy, .clang-format, .github/workflows/ci.yml
  include/dantes/   one header per component: bars and storage (bar, bar_store, fixed), bar
                    building (bar_builder, bar_diff, capture_trades, coinbase_rest), the engine
                    (engine, data_source, strategy, broker, portfolio, metrics) and job I/O
                    (manifest, result_writer, json, error). `ls include/dantes` is the source
                    of truth.
  src/              implementations; src/strategies/ has sma_cross, breakout, mean_reversion
  apps/             backfill  bars  bt  aggregate  (binaries are dantes-<name>)
  tools/dantes/     python (uv): `dantes sweep|status|results|publish` wrapping sbatch/squeue/sacct/Postgres
  docker/, docker-compose.slurm.yml    dev and agent images, the local Slurm cluster
  deploy/           sql/ (Postgres DDL) and grafana/ (dashboard JSON), copied into LedgerFlux by D10b
  scripts/          in_container.sh, slurm-smoke.sh, slurm-requeue-test.sh, e2e-sweep.sh
  docs/             bar-format.md  result-schema.md  strategies.md
  tests/ bench/     tests/data/ holds the fixtures (tests/data/bars/ is synthetic, see its README)
  tasks/            the task cards
```

## Task index

Each card begins with a block of fields (`id`, `name`, `repo`, `deps`, `kind`) that the dispatcher reads (see *Dispatch*). Kinds:
- `agent`: dispatched automatically.
- `human`: a gate only you can do. `status: done` in the card marks it finished.
- `human-verify`: an agent does the work, and you run the checks marked 🧑 before merging.
- `blocked` and `optional`: never dispatched until you change the kind.

**Merged is not verified.** The dispatcher treats a task as merged once its PR merges, whether or not its 🧑 checks have been run, so dependants never wait for verification. The Status column therefore says two things: whether the code is merged (with the PR number), and whether any 🧑 check is still open (`🧑 pending`). The open checks are listed in the *Human verification ledger* below. The dispatcher doesn't read this column or the ledger: update both by hand when a PR merges or a check is done (last updated 2026-12-22).

| ID | Repo | Kind | Task | Depends on | Card | Status |
|---|---|---|---|---|---|---|
| C0 ✅ | cratchet | human (done) | Merge `stage-1-feed-handler` (PR #5) | none | [C0](tasks/C0-merge-stage-1.md) | done |
| C1 | cratchet | agent | Split `core` and `net` libraries | C0 | [C1](tasks/C1-split-core-net.md) | merged (cratchet #13) |
| C2 | cratchet | agent, touches CI | install/export and `cratchetConfig.cmake` | C1 | [C2](tasks/C2-install-export.md) | merged (cratchet #14) |
| C3 | cratchet | agent | `match` parsing and the `matches` channel | C1 | [C3](tasks/C3-matches-channel.md) | merged (cratchet #15) |
| C4 | cratchet | agent | Daily capture rotation | C1 | [C4](tasks/C4-capture-rotation.md) | merged (cratchet #16) |
| L1 | LedgerFlux | agent | Honor stream `max_age` | none | [L1](tasks/L1-stream-max-age.md) | open |
| L2 | LedgerFlux | agent | `tick_history` dedupe and schema unification | none | [L2](tasks/L2-tick-history-dedupe.md) | open |
| L3 | LedgerFlux | agent | Postgres credentials out of the repo | none | [L3](tasks/L3-postgres-secret.md) | open |
| L4 | LedgerFlux | optional | Snapshotter write debounce | L2 | [L4](tasks/L4-snapshotter-debounce.md) | optional |
| D1 | dantes | agent, touches CI | Repo scaffold, presets, CI, agent image, `CLAUDE.md` | C2 | [D1](tasks/D1-scaffold.md) | merged (#2) |
| D2 | dantes | agent | Bar type, `BarStore`, fixed-width binary format | D1 | [D2](tasks/D2-bar-store.md) | merged (#4) |
| D3 | dantes | agent | `dantes-backfill` (REST candles) | D2 | [D3](tasks/D3-backfill.md) | merged (#8), 🧑 pending |
| D4 | dantes | agent | `dantes-bars` (captures to bars, plus a REST diff) | D2, D3, C3, C4 | [D4](tasks/D4-bars-from-captures.md) | merged (#13), 🧑 pending |
| D5 | dantes | agent | Bar engine core and `sma_cross` | D2 | [D5](tasks/D5-engine-core.md) | merged (#5) |
| D6 | dantes | agent | `dantes-bt` CLI, manifest and result schema | D5 | [D6](tasks/D6-bt-cli.md) | merged (#6) |
| D7 | dantes | human-verify | Slurm cluster in containers | D1 | [D7](tasks/D7-slurm-cluster.md) | merged (#10), 🧑 pending |
| D8 | dantes | agent | `dantes-aggregate` | D6 | [D8](tasks/D8-aggregate.md) | merged (#9) |
| D9 | dantes | human-verify | `dantes` sweep CLI and an end-to-end sweep | D6, D7, D8 | [D9](tasks/D9-sweep-cli.md) | merged (#12), 🧑 pending |
| D10a | dantes | agent | `dantes publish` to Postgres, plus the dashboard JSON | D8 | [D10a](tasks/D10a-results-postgres.md) | merged (#11) |
| D10b | LedgerFlux | human-verify | Provision the dantes schema and dashboard | D10a | [D10b](tasks/D10b-ledgerflux-dashboard.md) | open, 🧑 pending |
| D11 | dantes | agent | `breakout` and `mean_reversion` strategies | D5 | [D11](tasks/D11-more-strategies.md) | merged (#7) |
| D12 | dantes | blocked | Tick mode (waits on D15 and D16, and on book health looking acceptable on a real capture) | D6, D15, D16 | [D12](tasks/D12-tick-mode.md) | blocked |
| D15 | dantes | human-verify | `dantes-bars inspect` and the capture setup guide | D4 | [D15](tasks/D15-capture-inspect.md) | open, 🧑 pending |
| D16 | dantes | human-verify | Product tick sizes and the order-book health check | D15 | [D16](tasks/D16-book-health.md) | open, 🧑 pending |
| D17 | dantes | human-verify | `dantes monitor`: capture liveness checks and raw-capture retention, by email through cron | D15 | [D17](tasks/D17-capture-monitor.md) | open, 🧑 pending |
| D18 | dantes | human-verify | `dantes crosscheck`: the daily capture-vs-REST check | D4, D15, D17 | [D18](tasks/D18-daily-crosscheck.md) | open, 🧑 pending |
| D13 | dantes | optional, touches CI | Parquet `BarStore` backend | D2 | [D13](tasks/D13-parquet-backend.md) | optional |
| D14 | dantes | optional | slurmrestd front, Slinky, pybind11 | D9 | [D14](tasks/D14-optional-extensions.md) | optional |
| V1 | dantes | agent | `scripts/verify.sh` and the `.claude/skills/verify` skill | none | [V1](tasks/V1-verify-skill.md) | open |
| V2 | dantes | agent | Project `.claude/settings.json` permissions and `docs/SECURITY.md` | V1 | [V2](tasks/V2-permissions-security.md) | open |

## Human verification ledger

Checks that an agent could not run (no Docker, Slurm, Postgres, network or Kubernetes in its sandbox) and that nothing records as done yet. Tick a box and add the date and who ran it. A task's `🧑 pending` in the table clears when its boxes are all ticked.

- D3, `dantes-backfill`
  - [ ] Fetch one day of BTC-USD from the live API: about 1440 bars (fewer if there were gaps), spot-checked against the Coinbase UI.
- D4, `dantes-bars`
  - [ ] Cross-check one full day of a real Cratchet capture against REST (README, "Bars from captures"): `diff --gaps` reports `unexplained: 0`, and the `gap` lines match what Cratchet's logs show.
- D15, capture inspection
  - [ ] A real capture of the tick-mode config (matches, ticker, level2_batch, heartbeat; see `docs/capture.md`) after at least 30 minutes: `dantes-bars inspect --require match,ticker,l2,heartbeat` exits 0. Note `bytes` per hour, `recv_out_of_order` and `longest_gap_s`.
- D16, book health
  - [ ] `dantes-bars health` on at least one full UTC day of that capture. Note `healthy_fraction`, tickers checked and disagreeing, snapshots and `rejected_changes`, and decide the threshold D12 will use.
- D17, capture monitor (on the capture host)
  - [ ] `echo test | mail -s test <you>` arrives. The crontab lines from `docs/ops.md` are installed.
  - [ ] Stopping the capture produces an email at the next monitor run. Starting it again silences it.
  - [ ] `retain` without `--apply` lists only files older than the retention window; with `--apply` it deletes them.
- D18, daily cross-check
  - [ ] Three consecutive unattended days of reports that match a manual `build`, `backfill` and `diff` for one day. Record the observed `completeness` and unexplained mismatches here, and set `--max-missing-fraction` from them.
  - [ ] A forced failure (empty `--captures`, or a stopped capture) produces an email.
- D7, Slurm cluster (`docker compose -f docker-compose.slurm.yml up`)
  - [ ] `sinfo` shows 3 idle nodes about 60 s after `up`.
  - [ ] `scripts/slurm-smoke.sh` passes, with array tasks spread across more than one node.
  - [ ] `scripts/slurm-requeue-test.sh`: stopping `c2` mid-job requeues its task, which completes elsewhere.
  - [ ] `down -v` followed by `up` works from scratch.
- D9, sweep CLI (`scripts/e2e-sweep.sh`)
  - [ ] A 50-combination sweep on a month of BTC-USD bars ends with every task COMPLETED in `sacct`, and `summary.csv` has 50 rows.
  - [ ] The same sweep with one slurmd stopped mid-run still ends with all 50 COMPLETED and a valid summary.
- D10b, LedgerFlux dashboard (the card is not started)
  - [ ] On minikube, the "Dantes sweeps" dashboard loads and shows a sweep published with `dantes publish`. This is also the first run of `dantes publish` against a real Postgres.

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
  D4 --> D15 --> D16
  D15 --> D17 --> D18
  D4 --> D18
  D6 & D15 & D16 --> D12
  L2 --> L4
  L1
  L3
```

## Dispatch

Tasks are dispatched by the dispatcher in isengard, `agent next`, which submits each one to `agent-inbox` (see isengard's `docs/agent-harness.md`). It reads the fields at the top of each card.
- A task is **merged** once any `agent/<id>-*` branch has a merged PR in the task's repo. Matching on the ID prefix covers retries such as `c1-split-core-net-2`.
- A task is **ready** when its kind is `agent` or `human-verify`, it isn't merged or in flight, and all its dependencies are merged.

The waves below fall out of the dependency graph on their own. They're listed only to show the expected parallelism. Waves 1 to 8 are merged except L1 to L3 (wave 1) and D10b, which is wave 9.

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
| 10 | D15, then D16; D17 beside D16 | D16 waits for D15 because both add a subcommand to `dantes-bars` (`apps/bars/main.cpp`). D17 is Python (`tools/dantes/`) and only needs D15's `--require` vocabulary. |
| 11 | D18 | Adds a subcommand to the same Python CLI as D17, so it waits for it. |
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
- **Branch cleanup.** After a PR merges, delete its `agent/<name>` branch, locally and on the origin. Retry branches (`-2`) and stale probes (`d7-check`, `dev-image-trixie`) pile up otherwise. The dispatcher only needs the merged PR, not the branch.
- **Developer machines.** In the agent sandbox the toolchain is on the PATH and `scripts/in_container.sh` must not be used. On a laptop without the toolchain, run the same commands through `scripts/in_container.sh` (it uses the `dantes-dev` image). `CLAUDE.md` says both.
- **CI files:** a diff touching `.github/` stops `agent-inbox pr` at `needs-manual-review` (cards marked `touches_ci`). That's expected. A person opens that PR.
- **Secrets:** never commit credentials. The Coinbase endpoints used here are public.

## Verification (whole project)

Two levels. **Merged and tested** means CI-level checks an agent can run; **verified** means the human checks in the ledger above.

Merged and tested (every PR):
- `ctest --preset dev`, `asan` and `tsan` pass in dantes, and `ctest --preset dev` and `asan` in cratchet. Cratchet's contract CI job still passes.
- Engine PnL matches the hand-worked 10-bar fixture, and two runs give byte-identical output (D5).
- `dantes-bars` built from the synthetic capture fixture matches the REST fixture over the complete range: open, high, low and close exact, volume within 0.1% (D4). Gaps in the trade ids are reported, and `diff --gaps` explains the minutes they touch.

Verified by a person (see the ledger; none are recorded as done yet):
- `dantes-bars` built from a real capture day matches the real REST candles, with `unexplained: 0` (D4).
- With `docker compose -f docker-compose.slurm.yml up`, `sinfo` shows 3 idle nodes. A 50-task sweep finishes with every task COMPLETED in `sacct`. Killing one slurmd mid-run causes a requeue, and the sweep still completes (D7, D9).
- The dashboard shows a published sweep in LedgerFlux (D10b).
