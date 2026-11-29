---
id: d11
name: d11-more-strategies
repo: dantes
deps: [d5]
kind: agent
parallel: "D4, D6, D8"
---
# D11: `breakout` and `mean_reversion` strategies

## Goal
Two more strategies, registered through `make_strategy`, so sweeps can compare them.

## Context
- Strategy interface and registry: D5 (`include/dantes/strategy.hpp`). Use `src/strategies/sma_cross.cpp` as the template.
- Strategies emit a target position in [-1, 1].

## Scope
- `breakout`: parameters `lookback` (N) and `exit_lookback` (M). Go long (target 1) when close > the max high of the previous N bars. Go flat when close < the min low of the previous M bars. This is a Donchian breakout.
- `mean_reversion`: parameters `window`, `entry_z` and `exit_z`. The z-score is (close − SMA(window)) / stdev(window). Go long when z < −entry_z, and flat when z > −exit_z. Shorting is optional, behind the `allow_short` parameter.
- Both: validate their parameters, and emit no signal before warmup.
- Tests for each: a hand-built series that triggers entry and exit at known bars, plus a pass through the D5 lookahead guard property test.

## Acceptance criteria
- [ ] Both are registered, and `dantes-bt` runs them from a manifest line.
- [ ] Their tests pass under dev and asan, including the lookahead guard.

## Verify
```sh
ctest --preset dev -R 'breakout|mean_reversion|lookahead' && ctest --preset asan -R 'breakout|mean_reversion'
```

## Hand-off
The parameter names, documented in `docs/strategies.md`, which also covers `sma_cross`.
