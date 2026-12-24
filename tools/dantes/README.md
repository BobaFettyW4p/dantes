# dantes CLI

```
uv run dantes sweep sweep.yaml [--dry-run]
uv run dantes status SWEEP_ID
uv run dantes results SWEEP_ID [--top 10] [--by sharpe] [--asc]
uv run dantes publish SWEEP_ID            # see docs/result-schema.md and D10a
```

`sweep` validates the file, expands the grid, writes the sweep directory, submits the array job
and then an aggregate job with `--dependency=afterok:<array>`, and prints the sweep id and both
job ids. `--dry-run` expands and prints only. `status` prints per-state task counts from
`sacct` and the aggregate job's state. `results` ranks the `ok` rows of `summary.csv`
(descending; `--asc` for metrics where smaller is better, such as `max_drawdown`).

## Configuration (environment)

| Variable | Default | Meaning |
|---|---|---|
| `DANTES_SLURM_EXEC` | `docker compose -f docker-compose.slurm.yml exec -T slurmctld` | Prefix for every Slurm command. Set it to the empty string on a real cluster, or to e.g. `ssh head`. The default is relative to the repo root. |
| `DANTES_RESULTS_ROOT` | `/results` | Where the CLI (on the host) reads and writes sweep directories. With the compose stack, set `DANTES_RESULTS_DIR` to a host path and use the same path here. |
| `DANTES_CLUSTER_ROOT` | `/results` | The same directory as the nodes see it; used inside the sbatch scripts. |
| `DANTES_DATA_ROOT` | `/data/bars` | `data_root` written to every manifest line (as the nodes see it). |

## sweep.yaml

```yaml
name: sma-grid              # required; [A-Za-z0-9._-], becomes part of the sweep id
product: BTC-USD            # or a list; the products are part of the grid (outermost)
bar: 1m                     # an integer plus s/m/h/d that divides one day
start: 2023-01-01T00:00:00Z # inclusive, UTC; end is exclusive and must be after start
end: 2025-01-01T00:00:00Z
costs: {fees_bps: 60, slippage_bps: 5}   # optional, each in [0, 10000), default 0
initial_cash: "10000"       # positive decimal string
max_concurrent: 6           # optional; -> --array=0-N%6; 0 or absent = unlimited
strategy: sma_cross
allow_short: false          # optional
grid:                       # parameter name -> list of numbers or {range: [start, stop, step]}
  fast: [5, 10, 20]
  slow: {range: [30, 200, 10]}   # stop is inclusive
constraints: ["fast < slow"]     # optional; filter over the grid parameters
```

Unknown fields are errors. The grid is the cartesian product in file order (product first, the
last grid key varies fastest), filtered by `constraints`; run `i` is line `i` of the manifest.
A constraint is an expression over grid parameter names and numbers: comparisons (chained
too), `and`, `or`, `not`, and `+ - * / // % **`. Nothing else is evaluated.

The sweep id is `<name>-<UTC timestamp>` (`sma-grid-20260102T030405Z`); run ids are
`<sweep id>-<index, 4 digits>`.

## Sweep directory

`<results root>/<sweep_id>/`:

| File | Written by |
|---|---|
| `sweep.yaml` | `sweep`: a copy of the input |
| `manifest.jsonl` | `sweep`: schema in `docs/result-schema.md` |
| `run.sbatch`, `aggregate.sbatch` | `sweep` |
| `jobs.json` | `sweep`: `{"array": "<id>", "aggregate": "<id>"}`, read by `status` |
| `<i>.json`, `slurm-<A>_<a>.out` | the tasks |
| `summary.csv`, `missing.txt`, `aggregate-<id>.out` | the aggregate job |

If any task fails, `afterok` is not met and Slurm cancels the aggregate job
(`--kill-on-invalid-dep=yes`); `status` shows it as `CANCELLED`.

## Development

```
uv run pytest -q && uv run ruff check .
```

Slurm is mocked in the tests. `scripts/e2e-sweep.sh` is the end-to-end check on the D7 cluster.

## Monitoring captures

```
uv run dantes monitor capture --captures DIR [--max-age-s 300] [--require match,ticker,l2,heartbeat]
                              [--min-free-gb 50] [--tail-mb 4] [--json]
uv run dantes monitor retain  --captures DIR --keep-days N [--apply]
```

Both print nothing when all is well (cron mails any output). See `docs/ops.md` for crontab
lines, defaults, exit codes and messages.

## Daily cross-check

```
uv run dantes crosscheck --captures DIR --bars-capture ROOT --bars-rest ROOT --reports DIR \
                         --product BTC-USD[,ETH-USD] [--day YYYY-MM-DD] [--bin-dir DIR]
```

Exit 0 healthy, 1 the data disagrees, 3 the check could not run, 2 bad arguments. See
`docs/ops.md`.
