---
id: l3
name: l3-postgres-secret
repo: LedgerFlux
deps: []
kind: agent
parallel: "L1, and with L2 (both touch k8s manifests)"
---
# L3: Take Postgres credentials out of the repo

## Goal
No real credential is committed. Every consumer (Postgres, the snapshotter, the cleanup cronjob and Grafana) reads the password from one Secret, which is generated at deploy time.

## Context
- `k8s/infrastructure/postgres.yaml:8` commits a Secret with `PG_PASSWORD: cG9zdGdyZXM=` ("postgres").
- `k8s/infrastructure/grafana.yaml:29` hardcodes `password: postgres` in the datasource. Its `GF_SECURITY_ADMIN_PASSWORD` is at line 90.
- The snapshotter and the cleanup cronjob already read `PG_PASSWORD` through `secretKeyRef`.
- Deploys go through `make deploy`, skaffold and kustomize (`k8s/*/kustomization.yaml`). There's an uncommitted `Makefile` change in the working tree. **Read it first, and don't discard it.** Ask the user if it conflicts.

## Scope
- Remove the committed Secret value. Generate it at deploy time, for example with a kustomize `secretGenerator` reading a gitignored `.env.postgres`, or a `make secrets` target that runs `kubectl create secret ... --dry-run=client | kubectl apply`, with a random default.
- Grafana datasource: use `$__env{PG_PASSWORD}` or `secureJsonData` fed from an env var through `secretKeyRef`. Do the same for the Grafana admin password.
- Update the README deploy steps, and add a `.env.postgres.example`.

## Out of scope
External secret managers and TLS.

## Acceptance criteria
- [ ] `grep -rn "cG9zdGdyZXM=\|password: postgres" k8s` returns nothing.
- [ ] `make deploy` on a fresh minikube brings everything up, with Grafana connected to Postgres.

## Verify
```sh
grep -rn "cG9zdGdyZXM=\|password: postgres" k8s ; test $? -eq 1
uv run pytest tests/unit -q
# manual: make deploy && kubectl get pods  (all Running) && Grafana datasource "Save & test" OK
```

## Hand-off
The Secret name and key (`PG_PASSWORD`). D10 reuses them to write sweep results.
