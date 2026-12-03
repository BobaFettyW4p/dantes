#include "dantes/metrics.hpp"

#include <cmath>
#include <vector>

#include "dantes/wide_math.hpp"

namespace dantes {

double periods_per_year(std::int64_t bar_seconds) noexcept {
  return 365.0 * 86400.0 / static_cast<double>(bar_seconds);
}

Metrics compute_metrics(std::span<const EquityPoint> curve, std::span<const FillEvent> fills,
                        std::span<const fixed> round_trip_pnl, std::int64_t bar_seconds) {
  Metrics m;
  m.trades = fills.size();
  if (!round_trip_pnl.empty()) {
    std::size_t wins = 0;
    for (const fixed p : round_trip_pnl) wins += p > 0 ? 1 : 0;
    m.win_rate = static_cast<double>(wins) / static_cast<double>(round_trip_pnl.size());
  }
  if (curve.empty()) return m;

  const auto eq = [&](std::size_t i) { return static_cast<long double>(curve[i].equity); };
  const std::size_t n = curve.size() - 1;  // return periods
  const long double ppy = periods_per_year(bar_seconds);

  std::size_t invested = 0;
  long double sum_eq = 0;
  for (std::size_t i = 0; i < curve.size(); ++i) {
    invested += curve[i].position != 0 ? 1 : 0;
    sum_eq += eq(i);
  }
  m.exposure = static_cast<double>(invested) / static_cast<double>(curve.size());

  long double notional = 0;
  for (const FillEvent& f : fills) notional += static_cast<long double>(mul_fixed(f.qty, f.price));
  const long double mean_eq = sum_eq / static_cast<long double>(curve.size());
  m.turnover = mean_eq > 0 ? static_cast<double>(notional / mean_eq) : 0.0;

  if (eq(0) <= 0) return m;
  const long double growth = eq(curve.size() - 1) / eq(0);
  m.total_return = static_cast<double>(growth - 1);
  if (n > 0) {
    m.cagr = growth <= 0
                 ? -1.0
                 : static_cast<double>(std::powl(growth, ppy / static_cast<long double>(n)) - 1);

    std::vector<long double> r;
    r.reserve(n);
    long double mean = 0;
    for (std::size_t i = 1; i < curve.size(); ++i) {
      r.push_back(eq(i - 1) > 0 ? eq(i) / eq(i - 1) - 1 : 0.0L);
      mean += r.back();
    }
    mean /= static_cast<long double>(n);
    if (n > 1) {
      long double ss = 0;
      for (const long double x : r) ss += (x - mean) * (x - mean);
      const long double sd = std::sqrtl(ss / static_cast<long double>(n - 1));
      m.volatility = static_cast<double>(sd * std::sqrtl(ppy));
      if (sd > 0) m.sharpe = static_cast<double>(mean / sd * std::sqrtl(ppy));
    }
  }

  // Max drawdown and the duration of that episode.
  std::size_t peak_idx = 0;
  std::size_t dd_peak_idx = 0;
  long double max_dd = 0;
  for (std::size_t i = 1; i < curve.size(); ++i) {
    if (eq(i) > eq(peak_idx)) {
      peak_idx = i;
    } else {
      const long double dd = (eq(peak_idx) - eq(i)) / eq(peak_idx);
      if (dd > max_dd) {
        max_dd = dd;
        dd_peak_idx = peak_idx;
      }
    }
  }
  m.max_drawdown = static_cast<double>(max_dd);
  if (max_dd > 0) {
    std::size_t end = curve.size() - 1;
    for (std::size_t j = dd_peak_idx + 1; j < curve.size(); ++j) {
      if (eq(j) >= eq(dd_peak_idx)) {
        end = j;
        break;
      }
    }
    m.max_drawdown_bars = end - dd_peak_idx;
  }
  return m;
}

}  // namespace dantes
