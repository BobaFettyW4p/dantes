# Strategies

Strategies are selected by the `strategy` field of a manifest line and configured by its `params`
object (name to finite number; see `result-schema.md`). Each strategy validates its parameters:
a missing or unknown name, or a bad value, is an `invalid_argument` error and the run is recorded
as an error result. Every strategy emits no signal until it has enough bars, and emits a target
position in [-1, 1] after bar *t* closes, executed at the open of bar *t+1*.

Not to be confused with the manifest's top-level `allow_short`, which tells the broker whether
negative targets may be filled at all.

## `sma_cross`

Long (1) when SMA(`fast`) of the closes is above SMA(`slow`), else flat (0).

| Param | Type | Rule |
|---|---|---|
| `fast` | integer | 1 to 1e6, less than `slow` |
| `slow` | integer | 1 to 1e6 |

Warmup: no signal until `slow` bars exist.

## `breakout`

Donchian breakout. Flat to long (1) when the close is greater than the highest high of the
previous `lookback` bars. Long to flat (0) when the close is less than the lowest low of the
previous `exit_lookback` bars. The current bar is not part of either channel, and equality does
neither.

| Param | Type | Rule |
|---|---|---|
| `lookback` | integer | 1 to 1e6 (N, entry channel) |
| `exit_lookback` | integer | 1 to 1e6 (M, exit channel) |

Warmup: no signal until `max(lookback, exit_lookback) + 1` bars exist.

## `mean_reversion`

z = (close − SMA(`window`)) / stdev(`window`), over the last `window` closes including the
current one, with the population standard deviation. Long (1) when z < −`entry_z`; flat (0) when
z > −`exit_z`. With `allow_short` set, short (−1) when z > `entry_z`, flat when z < `exit_z`.
A window with zero variance has no z-score, and the position is held.

| Param | Type | Rule |
|---|---|---|
| `window` | integer | 2 to 1e6 |
| `entry_z` | number | finite, > 0 |
| `exit_z` | number | finite, >= 0 and < `entry_z` |
| `allow_short` | 0 or 1 | optional, default 0 |

Warmup: no signal until `window` bars exist.
