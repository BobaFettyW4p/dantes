# Order-book health

`dantes-bars health` tells, for one product of a captured L2 feed, **when the reconstructed
order book can be trusted**. Tick mode (D12) uses it to say how far its fills can be believed.

```sh
# once, by a person (the agent sandbox has no network):
curl -s https://api.exchange.coinbase.com/products > data/products.json

dantes-bars health --captures /data/capture --product BTC-USD --products data/products.json \
    [--skew-ms 250] [--first-day 2026-12-01] [--last-day 2026-12-01]
```

The library is `dantes::book_health` (`include/dantes/book_health.hpp`: pure, no clock, no I/O)
and `dantes::product_table` (`product_table.hpp`: tick sizes from the saved `/products`).
`tick_size(product)` is the `quote_increment` as a `double`, for `cratchet::order_book`.

## The problem

Coinbase `level2_batch` carries no sequence numbers (Cratchet `docs/contract.md` section 9). A
dropped `l2update` cannot be seen in the depth channel: the book silently goes wrong. The only
independent evidence is `ticker`, which carries a sequenced `best_bid` and `best_ask`. The book's
top of book should equal the ticker's at about the same time.

## The rules

All times are the capture's `recv_ns`, never the exchange time: ticker and L2 frames reach the
recorder with different delays, so `recv_ns` is the common axis. Messages are replayed in file
order; a `recv_ns` earlier than the previous one is treated as equal to it.

The book is **unhealthy**:

| reason | from | until |
|---|---|---|
| `no_snapshot` | the first frame of the product | the first `snapshot` |
| `crossed` | the book's best bid >= best ask after a message | the next `snapshot` |
| `top_of_book_mismatch` | the first `ticker` of a disagreement that lasts longer than `skew` | the next `snapshot` |

A **disagreement** is a ticker whose `best_bid` or `best_ask` (in ticks) differs from the book's
best bid or ask. A side is compared only if the ticker carries it and the book has that side;
a missing field is ignored, never a disagreement. A disagreement is **persistent** if the first
disagreeing ticker is more than `skew` (default 250 ms) older than a later ticker that still
disagrees. If the book catches up (an `l2update` makes it agree with the last ticker) or a ticker
agrees, the pending disagreement is dropped.

**A window ends only at the next `snapshot`.** Agreement resuming does not end it: the update
that was missed may have changed a level deeper in the book, where nothing checks it, and the top
agreeing again says nothing about that. A snapshot replaces the whole book, so it is the only
event that restores trust. The same goes for `crossed`: a book that crossed has applied a wrong
update, so uncrossing does not clear it. A snapshot arrives after every reconnect.

Frames before the first snapshot are not applied. A `snapshot` that is itself crossed starts a
`crossed` window at once.

## Why the top of book only

The ticker is the only cross-check the feed offers, and it speaks of the best bid and ask only.
A dropped update deeper in the book **stays invisible while the top agrees**. The healthy
fraction is therefore an upper bound on the time the whole book was right. Fills that walk
deep into the book, or large orders, are less trustworthy than the number suggests.

## The skew

A ticker that leads the book by a few milliseconds is normal (different delays to the recorder),
so a short mismatch must not count. `--skew-ms` is how long a disagreement may last before it
does. Too small and normal jitter opens windows; too large and a real drop is detected late
(the window still *starts* at the first disagreeing ticker). Tickers that disagreed inside the
skew are still counted in `tickers_disagreed`, so a high count with few windows shows jitter.

## Output

JSON lines, sorted keys, deterministic. Exit 0 always (it measures, it does not judge), 2 on bad
arguments, 3 on a read error or a product that is not in `--products`.

One line per window, then one summary:

```json
{"type":"unhealthy","product":"BTC-USD","start":"2026-12-01T00:00:05.000000000Z","end":"2026-12-01T00:00:08.000000000Z","duration_s":3,"reason":"top_of_book_mismatch"}
{"type":"summary","product":"BTC-USD","tick_size":"0.01","skew_ms":250,"files":1,"frames":10,"bad_frames":0,"observed_s":9,"unhealthy_s":3,"healthy_fraction":0.6666666667,"unhealthy_windows":1,"tickers_checked":7,"tickers_disagreed":3,"snapshots":2,"l2updates":1,"rejected_changes":0,"absent_removals":0}
```

- `observed_s`: first to last frame of the product (snapshot, l2update or ticker). A window still
  open at the end runs to the last frame. `healthy_fraction` is `1 - unhealthy_s / observed_s`
  (0 if nothing was observed).
- `tickers_checked`: tickers that could be compared. `tickers_disagreed`: those that differed,
  including inside the skew. Disagreeing tickers are normally a small share of those checked.
- `snapshots`: more than one per day means reconnects. Each starts a fresh book.
- `rejected_changes`: book updates dropped because the price is off the tick grid or invalid. Any
  non-zero value means the tick size is wrong for the capture, or the data is.
- `absent_removals`: removals of a level that was not there. A few can come from the feed; a
  steady stream points to missed updates (it does not open a window by itself).
- `bad_frames`: frames the parser rejected; skipped.

## What it cannot detect

- Dropped updates away from the top of book (see above).
- A dropped update whose effect on the top was undone before the next ticker.
- A ticker lagging so much that the books agree with an old ticker by chance.
- Anything while the product is not in the capture at all (no frames: `observed_s` is 0).

## Reading the result

There is no pass or fail. A real capture of a full UTC day should be run through it and the
`healthy_fraction`, tickers checked and disagreeing, snapshots and `rejected_changes` recorded in
the PLAN.md ledger; D12 then chooses a threshold (for example: fills inside unhealthy windows are
excluded).
