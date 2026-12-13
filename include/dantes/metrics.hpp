#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "dantes/event.hpp"
#include "dantes/fixed.hpp"

namespace dantes {

// NOLINTBEGIN(readability-identifier-naming)  // contract names

// State after bar t closes (marked at that bar's close).
struct EquityPoint {
  std::int64_t ts_open_ns;
  fixed cash;
  fixed position;  // signed quantity
  fixed equity;
};

// Definitions (N = equity_curve.size() - 1 return periods, r_i = E_i / E_(i-1) - 1):
//  - periods_per_year = 365 * 86400 / bar_seconds (24/7 markets)
//  - total_return = E_last / E_first - 1
//  - cagr = (E_last / E_first)^(periods_per_year / N) - 1; -1 if E_last <= 0, 0 if N == 0
//  - volatility = sample stdev of r (n-1) * sqrt(periods_per_year)
//  - sharpe = mean(r) / stdev(r) * sqrt(periods_per_year), risk-free 0; 0 if stdev is 0
//  - max_drawdown = max over i of (running peak - E_i) / running peak, as a positive fraction
//  - max_drawdown_bars = bars from that drawdown's peak to its recovery (first bar back at the
//    peak), or to the last bar if it never recovers
//  - trades = number of fills
//  - win_rate = share of completed round trips with positive net P&L (0 if none)
//  - exposure = share of bars that close with a non-zero position
//  - turnover = total filled notional / mean equity
struct Metrics {
  double total_return = 0;
  double cagr = 0;
  double volatility = 0;
  double sharpe = 0;
  double max_drawdown = 0;
  std::size_t max_drawdown_bars = 0;
  std::size_t trades = 0;
  double win_rate = 0;
  double exposure = 0;
  double turnover = 0;
};

[[nodiscard]] double periods_per_year(std::int64_t bar_seconds) noexcept;

[[nodiscard]] Metrics compute_metrics(std::span<const EquityPoint> equity_curve,
                                      std::span<const FillEvent> fills,
                                      std::span<const fixed> round_trip_pnl,
                                      std::int64_t bar_seconds);

// NOLINTEND(readability-identifier-naming)

}  // namespace dantes
