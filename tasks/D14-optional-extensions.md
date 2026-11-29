---
id: d14
name: d14-optional-extensions
repo: dantes
deps: [d9]
kind: optional
---
# D14 (optional): Extensions

These are not ready to dispatch. Each bullet becomes its own card when it's picked up.

- **D14a REST front (2faas2furious style):** a small HTTP service (FastAPI) over `slurmrestd`. It provides submit-sweep, status and results endpoints, plus auth by token. Depends on D9.
- **D14b Slurm on minikube through Slinky:** run the cluster next to LedgerFlux in k8s, replacing docker compose for the shared environment. Depends on D7.
- **D14c Python strategies through pybind11:** a `PyStrategy` adapter implementing `Strategy`, and a `dantes` Python module exposing `Bar`, `StrategyContext` and the engine runner. The lookahead guard test must also apply to Python strategies. Depends on D5.
