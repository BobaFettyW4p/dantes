# `dantes-bars` fixtures

Synthetic, not recorded from the live feed (no network in the sandbox that wrote them).
`gen_fixture.py` (run from the repo root) regenerates both files.

- `2026-12-01.jsonl`: a Cratchet capture of BTC-USD `match` frames (plus ETH-USD noise, a
  `last_match` snapshot, heartbeats). It starts at 00:00:30.5 and stops at 00:05:20 UTC, so
  minutes 00:00 and 00:05 are partial. It has an out-of-order pair (104/105), a late frame (106
  arrives after its minute ended), a replayed frame (109), a trade exactly on a minute edge (107),
  an empty minute (00:03) and a trade with microsecond precision (110).
- `rest_candles.json`: the REST candles of the same trades, computed independently by the
  generator, including the trades the capture missed (100 before it started, 115 after it ended).

Replace them with a real capture and `dantes-backfill` output of the same window to check the
pipeline end to end (see the README, "Cross-checking captures against REST").
