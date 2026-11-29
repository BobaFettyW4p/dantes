---
id: d5
name: d5-engine-core
repo: dantes
deps: [d2]
kind: agent
parallel: "D3, D13"
---
# D5: Bar engine core and the `sma_cross` strategy

## Goal
A deterministic, event-driven bar backtester. It turns a `BarStore` range, a strategy with parameters, and a cost model into trades, an equity curve and metrics.

## Context
- Consume `Bar`, `fixed` and `BarStore` from D2.
- Determinism is a hard requirement (PLAN.md → *Agent conventions*).
- The engine never sees the wall clock. `dantes-bt` (D6) wraps it.

## Design
- `data_source.hpp`: `BarSource` adapts a `BarReader` into a stream of single bars, and checks they're strictly increasing.
- `event.hpp`: `BarEvent` and `FillEvent`.
- `strategy.hpp`:
  ```cpp
  struct StrategyContext { std::span<const Bar> history; /* bars [0..t] inclusive, never beyond */ Position pos; };
  class Strategy { public: virtual ~Strategy() = default;
    virtual std::optional<TargetPosition> on_bar(const StrategyContext&) = 0; };
  std::unique_ptr<Strategy> make_strategy(std::string_view name, const Params&); // registry
  ```
  `Params` is a string-to-number map parsed from JSON. Strategies validate their own parameters.
  Strategies return a **target position**: a fraction of equity in [-1, 1], where 0 is flat. They don't return raw orders.
- `broker.hpp`, the fill model:
  - A target decided on bar *t* fills at bar *t+1* **open**.
  - The fill price is `open × (1 ± slippage_bps/1e4)`, against the trader.
  - The fee is `fees_bps/1e4 × notional`.
  - No partial fills, and no fill on the final bar.
- `portfolio.hpp`:
  - Tracks cash, position quantity and avg price, and marks equity at each bar's close.
  - Use `fixed` for cash and quantity. Use `long double`, or a documented rounding rule, for intermediate math.
  - Shorting is allowed only if `allow_short` is set (default false).
- `metrics.hpp`:
  - total return, CAGR, annualized volatility and Sharpe (rf = 0), max drawdown and its duration, number of trades, win rate, exposure, and turnover.
  - **Annualization uses 24/7:** `periods_per_year = 365 × 86400 / bar_seconds`.
- `engine.hpp`: `run(BarSource&, Strategy&, CostModel, initial_cash) -> RunResult`, with trades, the equity curve and metrics.
- `src/strategies/sma_cross.cpp`: parameters `fast` and `slow` (integers, fast < slow). The target is 1 when SMA(fast) > SMA(slow), and 0 otherwise. Bars before `slow` produce no signal.

## Scope
The headers above in `include/dantes/`, their sources in `src/`, and `src/strategies/sma_cross.cpp`, plus tests.

## Out of scope
CLI and I/O formats (D6), other strategies (D11), and tick mode (D12).

## Acceptance criteria
- [ ] **Hand-worked fixture:** a 10-bar series in `tests/data/fixture_10bar.md` with a spreadsheet-style table of the expected fills, fees, cash, position and equity per bar. The engine matches it exactly.
- [ ] **Lookahead guard:** run a strategy on N bars. Then change every bar after *t* (randomize them) and rerun. Decisions up to and including *t* must be identical. This runs as a property test over many values of *t*. There's also a test that `StrategyContext::history` never contains a bar with `ts > current`.
- [ ] **Determinism:** two runs give byte-identical serialized `RunResult` output. Use a simple stable text dump for this test. The real JSON writer is D6.
- [ ] Metrics are unit tested against hand calculations (a flat series, a monotone series, a known drawdown).
- [ ] ASan, UBSan and TSan are clean.

## Verify
```sh
ctest --preset dev -R 'engine|broker|portfolio|metrics|sma|lookahead' && ctest --preset asan && ctest --preset tsan
```

## Hand-off
`engine::run`, `RunResult`, `make_strategy` (the registry, so D11 adds strategies without touching the engine), and `CostModel`.
