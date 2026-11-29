---
id: d10a
name: d10a-results-postgres
repo: dantes
deps: [d8]
kind: agent
parallel: "D9 (coordinate on tools/dantes)"
---
# D10a: Sweep results in Postgres, plus the Grafana dashboard JSON

## Goal
`dantes publish <sweep_id>` loads a finished sweep into Postgres, and the repo ships a Grafana dashboard for comparing sweeps and parameter sets. D10b wires that dashboard into LedgerFlux.

## Context
- Results go to LedgerFlux's Postgres, which runs on minikube. On the host, reach it with `kubectl port-forward svc/postgres 5432`. This task only needs a DSN.
- If L3 has merged, the password lives in the Secret key `PG_PASSWORD`. Take the DSN from `--dsn` or `DANTES_PG_DSN`, and never hardcode it.
- `summary.csv` columns are documented in `docs/result-schema.md` (D8).
- There's no Postgres in the sandbox. Tests that need one must skip cleanly when no DSN is set.

## Scope
- `tools/dantes`: a `publish SWEEP_ID [--dsn ...]` subcommand that uses psycopg to load `summary.csv` into the `dantes` schema. It upserts, so publishing twice is harmless.
- `deploy/sql/dantes.sql`, the DDL:
  - `dantes.sweeps(sweep_id PK, name, created_at, spec JSONB, n_tasks, status)`
  - `dantes.runs(sweep_id, idx, run_id, strategy, params JSONB, product, bar, start_ts, end_ts, status, metrics JSONB, PK(sweep_id, idx))`
- `deploy/grafana/dantes-sweeps.json`: a dashboard with a fixed UID `dantes-sweeps` and a Postgres datasource variable. Panels:
  - a list of sweeps
  - a sweep picker feeding a top-N runs table
  - sharpe vs. parameter (scatter, or a heatmap for 2-D grids)
  - the drawdown distribution
- Optional: `aggregate.sbatch` calls `dantes publish` when `DANTES_PG_DSN` is set.

## Out of scope
Any change to LedgerFlux (that's D10b).

## Acceptance criteria
- [ ] Publishing the same sweep twice leaves the row counts unchanged. This is checked by a test that runs against a real Postgres when `DANTES_PG_DSN` is set, and is skipped otherwise.
- [ ] Unit tests (no database) cover the CSV-to-rows mapping, including heterogeneous parameter keys.
- [ ] The dashboard JSON is valid and its SQL only references `dantes.*`.

## Verify
```sh
cd tools/dantes && uv run pytest -q && uv run ruff check .
python3 -m json.tool deploy/grafana/dantes-sweeps.json >/dev/null
```

## Hand-off
- The `dantes` Postgres schema in `deploy/sql/dantes.sql`.
- The dashboard at `deploy/grafana/dantes-sweeps.json`, UID `dantes-sweeps`. D10b consumes both.
