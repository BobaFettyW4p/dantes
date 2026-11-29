---
id: c0
name: c0-merge-stage-1
repo: cratchet
deps: []
kind: human
status: done
parallel: "L1–L4"
---
# C0 🧑: Merge cratchet `stage-1-feed-handler`

> **Done.** Merged as cratchet PR #5 on 2026-11-20. Kept so the dependency graph stays complete.

## Goal
Land the in-flight Stage 1 work (the Coinbase feed client, `cratchet run`, and NATS JetStream publishing) on `main`, so the C tasks branch from a stable base.

## Context
The branch is ahead of `main` by the feed client, the config loader and NATS publishing (commit `6d8f820`). Stage 1 Prometheus metrics are still open. They are **not** required for this gate and stay on Cratchet's own roadmap.

## Scope
This is a human gate. The user reviews, merges, and confirms that CI is green on `main`. An agent may help get CI green on the branch if asked.

## Acceptance criteria
- [ ] `stage-1-feed-handler` is merged into `main`, and CI is green on `main`.

## Verify
```sh
git checkout main && git pull
cmake --preset dev && cmake --build --preset dev && ctest --preset dev
```

## Hand-off
A clean `main` for C1 to branch from.
