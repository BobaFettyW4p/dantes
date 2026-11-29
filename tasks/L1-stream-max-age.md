---
id: l1
name: l1-stream-max-age
repo: LedgerFlux
deps: []
kind: agent
parallel: "L2, L3, all C and D tasks"
---
# L1: Honor `max_age_seconds` when creating the JetStream stream

## Goal
The `market_ticks` stream is created with the configured `max_age`, so it's bounded by time, as `k8s/services/configs/nats.json` (`max_age_seconds: 1800`) intends, rather than only by its 15 Gi PVC.

## Context
- `services/common/stream.py:97` builds `jsapi.StreamConfig(name, subjects)`, with the comment "skip max_age for now to avoid serialization issues".
- The config is already parsed: `services/common/config.py` exposes `max_age_seconds` and `max_age_timedelta()`.
- In nats-py, `StreamConfig.max_age` is in **seconds as a float**. The client converts to nanoseconds itself. Passing a `timedelta` or raw nanoseconds is the likely cause of the old serialization error.
- An existing stream doesn't pick up a new config on create. Use `update_stream` when the stream already exists and its config differs.

## Scope
`services/common/stream.py`, and tests under `tests/unit/` (mock the JetStream client, following the existing test patterns).

## Out of scope
Changing retention values, and the Postgres cleanup cronjob.

## Acceptance criteria
- [ ] A new stream is created with `max_age == max_age_seconds`, and `max_age` is left unset when `max_age_seconds <= 0`.
- [ ] An existing stream with a different `max_age` is updated, not deleted.
- [ ] Unit tests cover create, update and no-op.

## Verify
```sh
uv run pytest tests/unit -q
# optional live check: make deploy && nats stream info market_ticks | grep -i 'max age'
```

## Hand-off
None.
