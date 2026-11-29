---
id: d9
name: d9-sweep-cli
repo: dantes
deps: [d6, d7, d8]
kind: human-verify
parallel: "D10 (coordinate on `tools/dantes`)"
---
# D9: `dantes` sweep CLI (Python) and an end-to-end sweep

> **Human-verify task.** The sandbox has no Docker or Podman, so an agent can't run the end-to-end sweep. The agent writes everything and runs every check that doesn't need containers. A person runs the cluster checks marked 🧑 below on the server before merging.

## Goal
`dantes sweep sweep.yaml` expands a parameter grid into a manifest, submits a Slurm array job plus a dependent aggregate job, and prints the job IDs. `dantes status` and `dantes results` make the workflow usable without typing raw Slurm commands.

## Context
- The manifest and result schemas are in `docs/result-schema.md` (D6). The aggregate CLI and its exit codes come from D8.
- The CLI runs on the **host**. Slurm commands run on the controller through `docker compose -f docker-compose.slurm.yml exec -T slurmctld ...` (D7 hand-off). Make that prefix configurable with `DANTES_SLURM_EXEC`, so it works unchanged on a real cluster where the prefix is empty.
- Sweep directories live on the shared `/results` volume: `/results/<sweep_id>/{sweep.yaml,manifest.jsonl,run.sbatch,aggregate.sbatch,<i>.json,summary.csv}`.

## sweep.yaml
```yaml
name: sma-grid
product: BTC-USD           # or a list, which becomes part of the grid
bar: 1m
start: 2023-01-01T00:00:00Z
end: 2025-01-01T00:00:00Z
costs: {fees_bps: 60, slippage_bps: 5}
initial_cash: "10000"
max_concurrent: 6          # -> --array=0-N%K
strategy: sma_cross
grid:
  fast: [5, 10, 20]
  slow: {range: [30, 200, 10]}   # start, stop (inclusive), step
constraints: ["fast < slow"]      # simple expressions over the params; filters the grid
```

## Scope
`tools/dantes/` (a uv project; `pyproject.toml` with a `dantes` console script; Typer or argparse; `pyyaml`). The subcommands:
- `sweep FILE [--dry-run]`:
  - Validates the file, expands the grid as a cartesian product filtered by `constraints`, in a stable order.
  - Writes the manifest and both sbatch scripts. The array script uses `#SBATCH --array=0-{N-1}%{K}`, `--requeue` and `--output`, and calls `/opt/dantes/bin/dantes-bt --manifest ... --index $SLURM_ARRAY_TASK_ID --results ...`.
  - Submits the array job, then submits the aggregate job with `--dependency=afterok:<id>`.
  - Prints the sweep id and both job ids.
- `status SWEEP_ID`: per-state counts from `sacct -j <id> --format=JobID,State -P`, and the aggregate job's state.
- `results SWEEP_ID [--top 10 --by sharpe]`: reads `summary.csv` and prints a table.
- `pytest` tests for grid expansion, constraints, manifest output (which must validate against the D6 schema), and sbatch rendering (golden files). Mock all Slurm calls.

## Acceptance criteria
- [ ] Unit tests pass, and `ruff` is clean.
- [ ] 🧑 **End-to-end (manual or scripted in `scripts/e2e-sweep.sh`):**
  - With the D7 cluster up and a month of BTC-USD bars in `/data`, a 50-combination sweep ends with every task COMPLETED in `sacct`.
  - The aggregate job runs and `summary.csv` has 50 rows.
- [ ] 🧑 **Requeue end-to-end:** stopping one slurmd mid-sweep still ends with all 50 COMPLETED and a valid summary.

## Verify
```sh
cd tools/dantes && uv run pytest -q && uv run ruff check .
./scripts/e2e-sweep.sh   # requires the D7 cluster and bars on /data
```

## Hand-off
The `dantes` CLI, the `sweep.yaml` schema (documented in `tools/dantes/README.md`), and the sweep directory layout.
