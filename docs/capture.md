# Recording captures for dantes

Cratchet's ingestor writes every raw feed frame to `<capture_dir>/<YYYY-MM-DD>.jsonl` (UTC days),
before it parses anything. `dantes-bars build` (bars) and tick mode (D12) read those files. What a
capture can be used for depends on which channels were subscribed, so set them before you start and
check with `dantes-bars inspect` after a few minutes, not after a day.

Cratchet's default is `"channels": ["ticker", "heartbeat"]`, which has **no `matches`**: a default
capture yields no bars. `channels` and `products` apply to the whole ingestor instance.

## What to record

### Bars only

One instance, all the products you want bars for. `ingestor.json`:

```json
{
  "products": ["BTC-USD", "ETH-USD"],
  "channels": ["matches", "heartbeat"],
  "capture_dir": "/data/capture"
}
```

`matches` is the trade source for bars (`ticker` is conflated and gives wrong bars). `heartbeat`
lets you tell a quiet market from a dead feed.

### Tick mode

Tick mode needs trades, the top of book, and the L2 book for one product. `level2_batch` is large,
so run it for **one** product, as a **second instance with its own `capture_dir`**. Do not point two
instances at the same directory.

```json
{
  "products": ["BTC-USD"],
  "channels": ["matches", "ticker", "level2_batch", "heartbeat"],
  "capture_dir": "/data/capture-ticks"
}
```

Keep the bars-only instance for the other products. Cratchet's `--capture-dir DIR` overrides
`capture_dir` (`cratchet run --config ingestor.json --capture-dir DIR`). How the instances are
deployed (LedgerFlux k8s, a plain host) is outside this guide.

Every (re)subscribe writes a `snapshot` of the book (about 1 MB per product), so a flapping
connection costs space.

## Inspecting a capture

```bash
dantes-bars inspect --captures /data/capture-ticks
dantes-bars inspect --captures /data/capture-ticks --first-day 2026-12-01 --last-day 2026-12-07
dantes-bars inspect --captures /data/capture-ticks --require match,ticker,l2,heartbeat
```

It reads the files in one pass and prints JSON lines with sorted keys (two runs on the same files
give identical output): one `file` line per day, then one `summary` line.

| Field | Meaning |
|---|---|
| `day` | `file` lines only: the file's date |
| `bytes` | file size (summary: total) |
| `frames`, `bad_frames` | lines read, and frames the parser rejected (bad frames are not in `frames_by_kind`) |
| `first_recv`, `last_recv` | receive time of the first and last frame (RFC 3339, nanoseconds) |
| `recv_out_of_order` | frames whose `recv_ns` is below the previous frame's in the same file |
| `longest_gap_s` | longest time between two consecutive frames in a file, seconds |
| `frames_by_kind` | kind to product to count; kinds are `match`, `last_match`, `ticker`, `heartbeat`, `snapshot`, `l2update`, `subscriptions`, `error`, `unknown`. Frames without a product (`subscriptions`, `error`, `unknown`) are under the product `""` |
| `files`, `products`, `warnings` | `summary` line only: number of files, products seen, sorted warnings |

`--require KINDS` takes a comma list of `match`, `ticker`, `l2`, `heartbeat`. Exit codes: 0 all
present (or no `--require`), 1 a required kind is absent from the files read (the output is still
printed), 2 bad arguments, 3 an unreadable directory, no capture files, or a malformed line (the
message names the file and line). Warnings never change the exit code.

### Warnings

| Warning | Meaning |
|---|---|
| `no_match_frames` | no live `match` frames: no bars can be built. `matches` is not in `channels`, or nothing traded. `last_match` (the snapshot sent on subscribe) does not count |
| `no_l2_frames` | no `l2update` frames. Expected for a bars-only capture; fatal for tick mode |
| `no_ticker_frames` | no `ticker` frames. Expected for a bars-only capture |
| `no_heartbeat_frames` | no `heartbeat` frames, so a silent feed cannot be told from a quiet market |
| `recv_not_monotonic` | some frame's `recv_ns` is below its predecessor's. With several shards writing, frames can land slightly out of order. Tick mode must not assume file order is time order, so it needs a deterministic tie-break; look at `recv_out_of_order` to see how often |
| `gap_over_5s` | two consecutive frames more than 5 s apart: a disconnect, a restart, or a stalled feed (heartbeats arrive every second per product). Bars and books spanning that gap are suspect |
| `bad_frames` | frames the parser rejected, such as truncated or unexpected shapes |
| `error_frames` | the feed sent an `error` message, for example a rejected subscription. Check `frames_by_kind.error` and the Cratchet log |

## Storage budget

Do not trust a number from a document: measure. Once the capture has run for an hour:

```bash
dantes-bars inspect --captures /data/capture-ticks | tail -n 1   # the summary line: "bytes", "first_recv", "last_recv"
```

Take `bytes` and the span between `first_recv` and `last_recv`, and extrapolate:
`bytes_per_day = bytes * 86400 / span_seconds`. (The hour includes the start-up snapshots, about
1 MB per product, so this slightly overestimates.) Repeat after a busy period, since volume follows
the market. Multiply by the days you keep, and add the bars-only instance. For orientation only,
Cratchet's contract (§9) gives about 36 `ticker`/s, 41 `l2update`/s and 1 `heartbeat`/s per product,
and about 850 bytes per frame, which puts an L2 capture on the order of 1 to 3 GB a day.

## Retention

The captures are the archive that bars and ticks are rebuilt from, but the derived bars
(`dantes-bars build`) are small. A reasonable start: keep raw captures for 30 days, and keep the
bar store for good. Once a day has been cross-checked against REST (README, "Bars from captures"),
older raw days can be compressed or deleted. Dantes does not rotate or delete anything for you.
