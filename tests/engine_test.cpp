#include "dantes/engine.hpp"

#include <gtest/gtest.h>

#include <fstream>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "test_support.hpp"

using namespace dantes;
using namespace dantes::testing;

namespace {

std::string trim(const std::string& s) {
  const auto a = s.find_first_not_of(" \t");
  if (a == std::string::npos) return "";
  return s.substr(a, s.find_last_not_of(" \t") - a + 1);
}

// Rows of every markdown table in `section` (cells trimmed); header and separator rows are
// dropped by requiring the first cell to be an integer.
std::vector<std::vector<std::string>> table_rows(const std::string& path,
                                                 const std::string& section) {
  std::ifstream in(path);
  EXPECT_TRUE(in.good()) << path;
  std::vector<std::vector<std::string>> rows;
  std::string line;
  bool inside = false;
  while (std::getline(in, line)) {
    if (line.starts_with("## ")) inside = line.starts_with(section);
    if (!inside || line.empty() || line[0] != '|') continue;
    std::vector<std::string> cells;
    std::stringstream ss(line.substr(1));
    std::string cell;
    while (std::getline(ss, cell, '|')) cells.push_back(trim(cell));
    if (cells.empty() || cells[0].empty() ||
        cells[0].find_first_not_of("0123456789") != std::string::npos) {
      continue;
    }
    rows.push_back(std::move(cells));
  }
  return rows;
}

fixed fx_text(const std::string& s) {
  auto v = parse_fixed(s);
  EXPECT_TRUE(v.has_value()) << s;
  return v ? v.value() : 0;
}

RunResult run_sma(std::vector<Bar> bars, const CostModel& costs, fixed cash, double fast = 2,
                  double slow = 3) {
  auto strat = make_strategy("sma_cross", Params{{"fast", fast}, {"slow", slow}});
  EXPECT_TRUE(strat.has_value());
  auto src = make_source(std::move(bars));
  auto r = engine::run(src, *strat.value(), costs, cash);
  EXPECT_TRUE(r.has_value());
  return r ? std::move(r.value()) : RunResult{};
}

}  // namespace

TEST(engine_fixture, matches_hand_worked_table) {
  const std::string path = std::string(DANTES_TEST_DATA_DIR) + "/fixture_10bar.md";
  const auto bar_rows = table_rows(path, "## Bars");
  const auto exp_rows = table_rows(path, "## Expected, per bar");
  ASSERT_EQ(bar_rows.size(), 10U);
  ASSERT_EQ(exp_rows.size(), 10U);

  std::vector<Bar> bars;
  for (const auto& r : bar_rows) {
    ASSERT_EQ(r.size(), 6U);
    bars.push_back(
        Bar{std::stoll(r[1]), fx_text(r[2]), fx_text(r[3]), fx_text(r[4]), fx_text(r[5]), fx(1)});
  }

  auto strat = make_strategy("sma_cross", Params{{"fast", 2}, {"slow", 3}});
  ASSERT_TRUE(strat.has_value());
  recording_strategy rec(*strat.value(), bars);
  auto src = make_source(bars);
  auto run = engine::run(src, rec, CostModel{100.0, 100.0, false}, fx_text("10201"));
  ASSERT_TRUE(run.has_value());
  const RunResult& res = run.value();
  EXPECT_TRUE(rec.history_ok);
  ASSERT_EQ(res.equity_curve.size(), 10U);

  std::size_t fills_seen = 0;
  for (std::size_t i = 0; i < 10; ++i) {
    const auto& e = exp_rows[i];
    ASSERT_EQ(e.size(), 10U);
    ASSERT_EQ(e[0], std::to_string(i));
    SCOPED_TRACE("bar " + e[0]);
    // target
    if (e[1].empty()) {
      EXPECT_FALSE(rec.decisions[i].has_value());
    } else {
      ASSERT_TRUE(rec.decisions[i].has_value());
      EXPECT_EQ(req(rec.decisions[i]), std::stod(e[1]));
    }
    // fill
    if (e[3].empty()) {
      for (const FillEvent& f : res.trades) EXPECT_NE(f.ts_ns, bars[i].ts_open_ns);
    } else {
      ASSERT_LT(fills_seen, res.trades.size());
      const FillEvent& f = res.trades[fills_seen++];
      EXPECT_EQ(f.ts_ns, bars[i].ts_open_ns);
      EXPECT_EQ(f.dir, e[3] == "buy" ? side::buy : side::sell);
      EXPECT_EQ(f.qty, fx_text(e[4]));
      EXPECT_EQ(f.price, fx_text(e[5]));
      EXPECT_EQ(f.fee, fx_text(e[6]));
    }
    const EquityPoint& p = res.equity_curve[i];
    EXPECT_EQ(p.ts_open_ns, bars[i].ts_open_ns);
    EXPECT_EQ(p.cash, fx_text(e[7]));
    EXPECT_EQ(p.position, fx_text(e[8]));
    EXPECT_EQ(p.equity, fx_text(e[9]));
  }
  EXPECT_EQ(fills_seen, res.trades.size());

  // Metrics, from the "Expected metrics" table in the same file.
  const Metrics& m = res.metrics;
  EXPECT_EQ(m.trades, 2U);
  EXPECT_EQ(m.win_rate, 0.0);
  EXPECT_NEAR(m.total_return, -0.05842760513675138, 1e-12);
  EXPECT_NEAR(m.max_drawdown, 0.0764442307692308, 1e-12);
  EXPECT_EQ(m.max_drawdown_bars, 5U);
  EXPECT_DOUBLE_EQ(m.exposure, 0.3);
  EXPECT_NEAR(m.turnover, 1.9758740214175086, 1e-12);
  EXPECT_NEAR(m.volatility, 12.779552706255746, 1e-9);
  EXPECT_NEAR(m.sharpe, -268.4412239349318, 1e-6);
  EXPECT_NEAR(m.cagr, -1.0, 1e-9);
}

TEST(engine_determinism, two_runs_are_byte_identical) {
  std::mt19937_64 rng(42);
  std::uniform_int_distribution<std::int64_t> px(80, 120);
  std::vector<std::int64_t> closes;
  closes.reserve(400);
  for (int i = 0; i < 400; ++i) closes.push_back(px(rng));
  const auto bars = bars_from_closes(closes);
  const CostModel costs{7.5, 3.0, true};
  const std::string a = dump_text(run_sma(bars, costs, fx(50'000), 3, 9));
  const std::string b = dump_text(run_sma(bars, costs, fx(50'000), 3, 9));
  EXPECT_EQ(a, b);
  EXPECT_GT(a.size(), 1000U);
  // Chunking of the reader must not matter either.
  auto strat = make_strategy("sma_cross", Params{{"fast", 3}, {"slow", 9}});
  auto src = make_source(bars, 1000);
  auto r = engine::run(src, *strat.value(), costs, fx(50'000));
  ASSERT_TRUE(r.has_value());
  EXPECT_EQ(dump_text(r.value()), a);
}

TEST(engine, no_fill_for_signal_on_final_bar) {
  // fast > slow only on the very last bar.
  const auto res = run_sma(bars_from_closes({10, 10, 10, 10, 10, 20}), CostModel{}, fx(1000));
  EXPECT_TRUE(res.trades.empty());
  EXPECT_EQ(res.equity_curve.back().equity, fx(1000));
}

TEST(engine, fill_uses_next_bar_open_not_signal_bar_close) {
  // Signal appears at bar 3 (close 12); bar 4 opens at 50.
  auto bars = bars_from_closes({10, 10, 10, 12, 12, 12});
  bars[4].open = fx(50);
  bars[4].high = fx(50);
  const auto res = run_sma(bars, CostModel{}, fx(1000));
  ASSERT_EQ(res.trades.size(), 1U);
  EXPECT_EQ(res.trades[0].ts_ns, bars[4].ts_open_ns);
  EXPECT_EQ(res.trades[0].price, fx(50));
  EXPECT_EQ(res.trades[0].qty, fx(20));
}

TEST(engine, repeated_target_does_not_rebalance_for_drift) {
  const auto res =
      run_sma(bars_from_closes({10, 10, 10, 12, 14, 16, 18, 20}), CostModel{}, fx(1000));
  EXPECT_EQ(res.trades.size(), 1U);
}

TEST(engine, short_signals_are_flat_when_shorting_disallowed) {
  class always_short final : public Strategy {
    std::optional<TargetPosition> on_bar(const StrategyContext&) override { return -1.0; }
  } strat;
  auto src = make_source(bars_from_closes({10, 10, 10, 10}));
  auto r = engine::run(src, strat, CostModel{}, fx(1000));
  ASSERT_TRUE(r.has_value());
  EXPECT_TRUE(r.value().trades.empty());

  auto src2 = make_source(bars_from_closes({10, 10, 10, 10}));
  r = engine::run(src2, strat, CostModel{0, 0, true}, fx(1000));
  ASSERT_TRUE(r.has_value());
  ASSERT_EQ(r.value().trades.size(), 1U);
  EXPECT_EQ(r.value().trades[0].dir, side::sell);
  EXPECT_EQ(r.value().equity_curve.back().position, -fx(100));
}

TEST(engine, rejects_out_of_range_target_and_bad_cash) {
  class too_big final : public Strategy {
    std::optional<TargetPosition> on_bar(const StrategyContext&) override { return 1.5; }
  } strat;
  auto src = make_source(bars_from_closes({10, 10, 10}));
  auto r = engine::run(src, strat, CostModel{}, fx(1000));
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ErrorCode::invalid_argument);

  auto src2 = make_source(bars_from_closes({10, 10, 10}));
  EXPECT_FALSE(engine::run(src2, strat, CostModel{}, 0).has_value());
}

TEST(engine, source_errors_pass_through) {
  auto bars = bars_from_closes({10, 10, 10, 10});
  bars[3].ts_open_ns = bars[2].ts_open_ns;
  auto strat = make_strategy("sma_cross", Params{{"fast", 1}, {"slow", 2}});
  auto src = make_source(bars);
  auto r = engine::run(src, *strat.value(), CostModel{}, fx(1000));
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ErrorCode::corrupt);
}

TEST(engine, empty_series_gives_empty_result) {
  const auto res = run_sma({}, CostModel{}, fx(1000));
  EXPECT_TRUE(res.equity_curve.empty());
  EXPECT_TRUE(res.trades.empty());
}
