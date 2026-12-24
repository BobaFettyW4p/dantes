# Operating the capture host

Captures cannot be rebuilt (L2 history cannot be backfilled), so a silent outage is data lost for
good. Notification is **email through cron**: cron mails whatever a job prints to `MAILTO`. Every
tool here prints nothing and exits 0 when all is well.

## Check that mail works

```sh
echo test | mail -s test you@example.com
```

If it does not arrive, fix the host's mail setup (MTA, relay) before relying on the jobs below.

## Crontab

`crontab -e` as the user that can read the captures (paths are examples):

```crontab
MAILTO=you@example.com
# every 10 minutes: is the capture alive and complete, is the disk filling?
*/10 * * * * cd /opt/dantes/tools/dantes && uv run dantes monitor capture --captures /data/capture-ticks
# daily at 03:30 UTC (set CRON_TZ=UTC, or adjust): drop raw captures older than 21 days
30 3 * * * cd /opt/dantes/tools/dantes && uv run dantes monitor retain --captures /data/capture-ticks --keep-days 21 --apply
```

`retain --apply` prints one `deleted <path>` line per file, so cron mails a daily note only when
something was deleted. Run it without `--apply` first to see what it would remove.
(D18's cross-check adds its own line here.)

## `dantes monitor capture`

```
dantes monitor capture --captures DIR [--max-age-s 300] [--require match,ticker,l2,heartbeat]
                       [--min-free-gb 50] [--tail-mb 4] [--json]
```

It reads only the tail of the newest `<YYYY-MM-DD>.jsonl`. Defaults:

| Option | Default | Meaning |
|---|---|---|
| `--max-age-s` | 300 | the last complete frame (by `recv_ns`) may be at most this old |
| `--require` | `match,ticker,l2,heartbeat` | kinds that must appear in the tail. `l2` is `snapshot` or `l2update`; `match` ignores `last_match` |
| `--tail-mb` | 4 | tail window for every kind except `match` |
| (fixed) | 4 x `--tail-mb` | tail window for `match` (a quiet product trades rarely): 16 MB by default |
| `--min-free-gb` | 50 | free space on the filesystem holding DIR |

Drop kinds you do not capture from `--require` (for example `--require match,heartbeat`). A
truncated last line (the writer mid-write) is ignored. Exit codes: 0 healthy, 1 problems, 2 bad
arguments, 3 DIR missing. With `--json` the status object is printed to stdout as well.

| Message | Meaning |
|---|---|
| `capture: newest frame is 1420 s old (max 300 s)` | the capture stopped or the feed stalled |
| `capture: no <kind> frame in the last N MB of <file>` | that channel is not subscribed, or stopped; a very quiet product can trip `match`, so raise `--tail-mb` |
| `capture: newest file <file> is older than yesterday` | no file for today or yesterday: capture down for over a day |
| `capture: <file> is empty` | the newest file has no data |
| `capture: no complete frame in the tail of <file>` | the tail holds no parseable line |
| `capture: <file> is dated in the future` | a misnamed file, or the host clock is wrong |
| `capture: no <YYYY-MM-DD>.jsonl file in DIR` | wrong DIR, or nothing captured yet |
| `disk: 12.3 GB free (min 50 GB)` | the disk is filling; run `retain` or add space |

Around 00:00 UTC the capture rotates to a new file. Yesterday's file is accepted as the newest
until today's exists, and the frame-age check still applies, so rotation does not cause mail.

## `dantes monitor retain`

```
dantes monitor retain --captures DIR --keep-days N [--apply]
```

Only files named exactly `<YYYY-MM-DD>.jsonl` are considered; anything else in DIR is never
touched. Age comes from the UTC date in the name, not the modification time. Files dated within
the last N days (today counts as day 1) or in the future are kept, so `--keep-days 21` deletes
files dated 21 or more days ago. `--keep-days` below 3 is refused (exit 2), because the daily
cross-check (D18) needs yesterday and the day after. Dry run by default (`would delete <path>`);
`--apply` deletes and prints `deleted <path>`. Bar stores and check reports are never deleted.
Exit codes: 0, 1 a deletion failed, 2 bad arguments, 3 DIR missing.

## Checking the setup by hand

1. `mail` test above arrives.
2. Stop the capture; at the next 10-minute run an email arrives (`newest frame is ... s old`).
   Start it again and the emails stop.
3. `retain` without `--apply` lists only files older than the window; with `--apply` it removes them.
