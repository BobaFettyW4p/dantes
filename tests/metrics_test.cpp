#include "dantes/metrics.hpp"

#include <gtest/gtest.h>

#include <vector>

#include "test_support.hpp"

using namespace dantes;
using namespace dantes::testing;

namespace {
std::vector<EquityPoint> curve(const std::vector<std::int64_t>& eq, bool invested = false) {
  std::vector<EquityPoint> out;
  out.reserve(eq.size());
  std::int64_t ts = 0;
  for (const auto e : eq) out.push_back({ts += min_ns, 0, invested ? fx(1) : 0, fx(e)});
  return out;
}
constexpr std::int64_t day_s = 86400;
}  // namespace

TEST(metrics, periods_per_year_is_24_7) {
  EXPECT_DOUBLE_EQ(periods_per_year(60), 525600.0);
  EXPECT_DOUBLE_EQ(periods_per_year(day_s), 365.0);
  EXPECT_DOUBLE_EQ(periods_per_year(3600), 8760.0);
}

TEST(metrics, flat_series_is_all_zero) {
  const auto m = compute_metrics(curve({100, 100, 100, 100, 100}), {}, {}, day_s);
  EXPECT_EQ(m.total_return, 0.0);
  EXPECT_EQ(m.cagr, 0.0);
  EXPECT_EQ(m.volatility, 0.0);
  EXPECT_EQ(m.sharpe, 0.0);
  EXPECT_EQ(m.max_drawdown, 0.0);
  EXPECT_EQ(m.max_drawdown_bars, 0U);
  EXPECT_EQ(m.trades, 0U);
  EXPECT_EQ(m.win_rate, 0.0);
  EXPECT_EQ(m.exposure, 0.0);
  EXPECT_EQ(m.turnover, 0.0);
}

TEST(metrics, monotone_series_hand_calculated) {
  // Returns 1/100, 2/101, 3/103; 365 periods per year. Values worked in a spreadsheet.
  const auto m = compute_metrics(curve({100, 101, 103, 106}, true), {}, {}, day_s);
  EXPECT_NEAR(m.total_return, 0.06, 1e-12);
  EXPECT_NEAR(m.cagr, 1198.1686712636697, 1e-6);
  EXPECT_NEAR(m.volatility, 0.18272189686208268, 1e-12);
  EXPECT_NEAR(m.sharpe, 39.23775439217879, 1e-9);
  EXPECT_EQ(m.max_drawdown, 0.0);
  EXPECT_EQ(m.max_drawdown_bars, 0U);
  EXPECT_EQ(m.exposure, 1.0);
}

TEST(metrics, known_drawdown_recovered) {
  // 100 120 90 110 130 100: the deepest drop is 120 -> 90 = 25%; back at >= 120 at index 4.
  const auto m = compute_metrics(curve({100, 120, 90, 110, 130, 100}), {}, {}, day_s);
  EXPECT_NEAR(m.max_drawdown, 0.25, 1e-15);
  EXPECT_EQ(m.max_drawdown_bars, 3U);  // peak at index 1, recovery at index 4
  EXPECT_NEAR(m.total_return, 0.0, 1e-15);
  EXPECT_NEAR(m.volatility, 4.6322749482660965, 1e-9);
  EXPECT_NEAR(m.sharpe, 1.9426298631440242, 1e-9);
}

TEST(metrics, drawdown_that_never_recovers_runs_to_the_end) {
  const auto m = compute_metrics(curve({100, 120, 90, 100}), {}, {}, day_s);
  EXPECT_NEAR(m.max_drawdown, 0.25, 1e-15);
  EXPECT_EQ(m.max_drawdown_bars, 2U);  // peak at index 1, last bar is index 3
}

TEST(metrics, trade_statistics) {
  const std::vector<FillEvent> fills{{0, side::buy, fx(1), fx(100), 0},
                                     {0, side::sell, fx(1), fx(110), 0}};
  const std::vector<fixed> pnl{fx(10), -fx(5), fx(1)};
  const auto m = compute_metrics(curve({100, 100, 110, 110}, false), fills, pnl, day_s);
  EXPECT_EQ(m.trades, 2U);
  EXPECT_NEAR(m.win_rate, 2.0 / 3.0, 1e-15);
  // notional 100 + 110 over mean equity (100+100+110+110)/4 = 105
  EXPECT_NEAR(m.turnover, 210.0 / 105.0, 1e-12);
}

TEST(metrics, exposure_counts_invested_bars) {
  std::vector<EquityPoint> c = curve({100, 100, 100, 100});
  c[1].position = fx(1);
  c[2].position = fx(1);
  EXPECT_DOUBLE_EQ(compute_metrics(c, {}, {}, day_s).exposure, 0.5);
}

TEST(metrics, degenerate_curves_do_not_crash) {
  EXPECT_EQ(compute_metrics({}, {}, {}, day_s).trades, 0U);
  const auto one = compute_metrics(curve({100}), {}, {}, day_s);
  EXPECT_EQ(one.total_return, 0.0);
  EXPECT_EQ(one.cagr, 0.0);
}
