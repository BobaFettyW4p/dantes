---
id: l4
name: l4-snapshotter-debounce
repo: LedgerFlux
deps: [l2]
kind: optional
parallel: "L1, L3"
---
# L4 (optional): Stop upserting `snapshots` on every tick

## Goal
The snapshotter writes each product's `snapshots` row at most once per interval (configurable, default 1 s), cutting write load without losing the latest state.

## Context
`services/common/pg_store.py:101` runs `INSERT INTO snapshots ... ON CONFLICT (product)` for every tick, called from `services/snapshotter/app.py`.

## Scope
- Keep the latest state per product in memory, and flush dirty products on a timer and on shutdown. Make the interval configurable through the existing config mechanism.
- Tick history writes stay per tick. Batch them only if it's trivial.

## Acceptance criteria
- [ ] With 100 ticks for one product inside one interval, there's exactly one upsert containing the last tick's state.
- [ ] Graceful shutdown flushes pending state.

## Verify
```sh
uv run pytest tests/unit -q
```

## Hand-off
None.
