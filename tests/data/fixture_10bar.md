# Fixture: 10 bars, `sma_cross`, hand-worked

Used by `tests/engine_test.cpp` (`engine_fixture.matches_hand_worked_table`), which parses the two
tables below, so edit them and the test together. Every number can be checked with a calculator.

## Setup

| key | value |
|---|---|
| strategy | `sma_cross`, fast = 2, slow = 3 |
| bar size | 60 s |
| initial cash | 10201 |
| fees_bps | 100 (1%) |
| slippage_bps | 100 (1%) |
| allow_short | false |

## Rules applied

- A target decided on bar *t* fills at the open of bar *t+1*; a target decided on the last bar never fills.
- A target equal to the one already acted on is a no-op (no drift rebalancing).
- Buy price = open × 1.01, sell price = open × 0.99. Fee = 1% × qty × price.
- Quantity = target × equity / open, truncated to 1e-8, but a buy that would leave cash negative is cut down to what cash covers (price × 1.01 per unit).
- Equity is marked at each bar's close: cash + position × close.

## Bars

| bar | ts_open_ns | open | high | low | close |
|---|---|---|---|---|---|
| 0 | 1699999980000000000 | 100 | 101 | 99 | 100 |
| 1 | 1700000040000000000 | 100 | 101 | 99 | 100 |
| 2 | 1700000100000000000 | 100 | 101 | 99 | 100 |
| 3 | 1700000160000000000 | 100 | 103 | 99 | 102 |
| 4 | 1700000220000000000 | 100 | 105 | 99 | 104 |
| 5 | 1700000280000000000 | 104 | 105 | 102 | 103 |
| 6 | 1700000340000000000 | 103 | 104 | 98 | 99 |
| 7 | 1700000400000000000 | 98 | 99 | 96 | 97 |
| 8 | 1700000460000000000 | 97 | 102 | 96 | 101 |
| 9 | 1700000520000000000 | 101 | 106 | 100 | 105 |

## Expected, per bar

`target` is what the strategy returns after bar *t* closes (blank: no signal). `fill_*` is the fill at that bar's open. `cash`, `position` and `equity` are after the fill and at that bar's close. A blank fill means no fill.

| bar | target | signal (SMA2 vs SMA3 of closes) | fill_side | fill_qty | fill_price | fee | cash | position | equity |
|---|---|---|---|---|---|---|---|---|---|
| 0 |  | none |  |  |  |  | 10201 | 0 | 10201 |
| 1 |  | none |  |  |  |  | 10201 | 0 | 10201 |
| 2 | 0 | 0 (SMA2=SMA3=100) |  |  |  |  | 10201 | 0 | 10201 |
| 3 | 1 | 1 (101 > 100.67) |  |  |  |  | 10201 | 0 | 10201 |
| 4 | 1 | 1 (103 > 102) | buy | 100 | 101 | 101 | 0 | 100 | 10400 |
| 5 | 1 | 1 (103.5 > 103) |  |  |  |  | 0 | 100 | 10300 |
| 6 | 0 | 0 (101 < 102) |  |  |  |  | 0 | 100 | 9900 |
| 7 | 0 | 0 (98 < 99.67) | sell | 100 | 97.02 | 97.02 | 9604.98 | 0 | 9604.98 |
| 8 | 0 | 0 (99 = 99) |  |  |  |  | 9604.98 | 0 | 9604.98 |
| 9 | 1 | 1 (103 > 101), never filled |  |  |  |  | 9604.98 | 0 | 9604.98 |

### Working for the two fills

- **Bar 3 decides 1, bar 4 fills.** Equity at open = 10201, so the uncapped target is 10201 / 100 = 102.01. Cash only buys 10201 / (101 × 1.01) = 10201 / 102.01 = 100. Buy 100 at 100 × 1.01 = 101: notional 10100, fee 101, cash = 10201 − 10100 − 101 = 0. Close 104 gives equity 100 × 104 = 10400.
- **Bar 6 decides 0, bar 7 fills.** Target quantity 0, so sell 100 at 98 × 0.99 = 97.02: notional 9702, fee 97.02, cash = 9702 − 97.02 = 9604.98.
- **Bar 9 decides 1** (SMA2 = 103 > SMA3 = 101) but it is the last bar, so there is no fill.

## Expected metrics

N = 9 return periods; periods_per_year = 365 × 86400 / 60 = 525600.

| metric | value | working |
|---|---|---|
| trades | 2 | two fills |
| win_rate | 0 | one round trip, P&L = 9604.98 − 10201 = −596.02 |
| total_return | -0.05842760513675138 | 9604.98 / 10201 − 1 |
| max_drawdown | 0.0764442307692308 | (10400 − 9604.98) / 10400, peak at bar 4 |
| max_drawdown_bars | 5 | peak at bar 4, never recovers, last bar is 9 |
| exposure | 0.3 | position open at the close of bars 4, 5, 6: 3 / 10 |
| turnover | 1.9758740214175086 | (10100 + 9702) / mean equity 10021.894 |
| volatility | 12.779552706255746 | sample stdev of the 9 returns × sqrt(525600) |
| sharpe | -268.4412239349318 | mean / stdev × sqrt(525600) |
| cagr | -1 | (9604.98 / 10201)^(525600 / 9) − 1; 0.94^58400 is below 1e-300, so −1 to within 1e-9 |
