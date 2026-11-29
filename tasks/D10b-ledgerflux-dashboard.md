---
id: d10b
name: d10b-ledgerflux-dashboard
repo: LedgerFlux
deps: [d10a]
kind: human-verify
parallel: "L*"
---
# D10b: Provision the dantes schema and dashboard in LedgerFlux

## Goal
A `make deploy` of LedgerFlux creates the `dantes` schema in Postgres and shows the "Dantes sweeps" dashboard in Grafana. The change is minimal and additive.

## Context
- The DDL is at `deploy/sql/dantes.sql` and the dashboard at `deploy/grafana/dantes-sweeps.json`, both in dantes (github.com/BobaFettyW4p/dantes, from D10a). Clone that repo read-only to copy them.
- LedgerFlux provisions dashboards from ConfigMaps (`k8s/infrastructure/grafana-dashboards.yaml`, `grafana/dashboards/*.json`). Postgres init is in `k8s/infrastructure/postgres-init.sql`.
- There's no minikube in the sandbox, so the live check is done by a person. That's why this card's kind is `human-verify`.

## Scope
- Copy the dashboard JSON into `grafana/dashboards/dantes-sweeps.json` and add it to the provisioning ConfigMap the same way the existing dashboards are added.
- Make the `dantes` DDL run, either appended to `postgres-init.sql` (for fresh deploys) or as an idempotent k8s Job (for existing databases). Prefer the Job if init only runs on a fresh PVC.
- Add a README note on where the files come from, and how to refresh them from dantes.

## Out of scope
Changing existing dashboards or tables.

## Acceptance criteria
- [ ] `kubectl kustomize k8s/infrastructure` renders the new ConfigMap entry and Job.
- [ ] Existing unit tests pass.
- [ ] Human check: on minikube, the dashboard loads and shows a sweep published with `dantes publish`.

## Verify
```sh
uv run pytest tests/unit -q
kubectl kustomize k8s/infrastructure >/dev/null   # if kubectl is available
```

## Hand-off
None.
