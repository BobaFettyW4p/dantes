---
id: l2
name: l2-tick-history-dedupe
repo: LedgerFlux
deps: []
kind: agent
parallel: "L1, and with L3 (both touch k8s manifests, so rebase carefully)"
---
# L2: Deduplicate `tick_history` and unify its schema

## Goal
A redelivered tick never produces a second `tick_history` row, `ts_event` is always present, and there's exactly one source of truth for the schema.

## Context
- There are **two diverging schemas**:
  - `k8s/infrastructure/postgres-init.sql`: `ts_event BIGINT NOT NULL`, with `UNIQUE(product, sequence, timestamp)`.
  - `services/common/schema_history.sql`: `ts_event BIGINT` (nullable), with a unique index on `(product, sequence, timestamp)`.
- `timestamp` defaults to the insert time, so including it in the unique key makes the dedupe useless.
- The insert is in `services/snapshotter/app.py`, `_write_tick_history` (about line 203), using `ON CONFLICT (product, sequence, timestamp) DO NOTHING`.
- `k8s/jobs/postgres-cleanup-cronjob.yaml` deletes by `timestamp`. That can stay, but should be switched to `ts_event`.
- Grafana queries in `grafana/dashboards/market-data.json` and `k8s/infrastructure/grafana-dashboards.yaml` may reference `timestamp`. Keep them working.

## Scope
- One canonical schema with `UNIQUE (product, sequence)` and `ts_event BIGINT NOT NULL`. Keep `timestamp` as an informational insert time. Make the other file load the canonical one, or delete it and update its references.
- An idempotent migration SQL for existing databases: delete duplicates keeping the lowest `id`, drop the old index, and add the new constraint.
- Change the snapshotter insert to `ON CONFLICT (product, sequence) DO NOTHING`, and skip or log ticks with a null `ts_event`.
- Change the cleanup cronjob to filter on `ts_event`.
- Update the tests in `tests/unit/snapshotter/test_app.py`.

## Out of scope
Changing what `volume` means (it stays last-trade size, and that's documented in the README), and adding products or channels.

## Acceptance criteria
- [ ] Inserting the same `(product, sequence)` twice results in one row.
- [ ] A fresh deploy and a migrated database end up with an identical schema.
- [ ] Grafana panels still render (check by hand on minikube, or check that the queries don't reference removed columns).

## Verify
```sh
uv run pytest tests/unit -q
grep -rn "sequence, timestamp" k8s services   # expect no matches
```

## Hand-off
The migration file path, recorded in the README.
