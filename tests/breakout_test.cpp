#include <gtest/gtest.h>

#include "dantes/strategy.hpp"
#include "test_support.hpp"

using namespace dantes;
using namespace dantes::testing;

namespace {
std::unique_ptr<Strategy> make(double lookback, double exit_lookback) {
  auto s =
      make_strategy("breakout", Params{{"lookback", lookback}, {"exit_lookback", exit_lookback}});
  EXPECT_TRUE(s.has_value());
  return s ? std::move(s.value()) : nullptr;
}

// One strategy instance sees every bar in order, as the engine drives it.
std::vector<std::optional<TargetPosition>> run(Strategy& s, const std::vector<Bar>& bars) {
  std::vector<std::optional<TargetPosition>> out;
  for (std::size_t t = 0; t < bars.size(); ++t) {
    out.push_back(s.on_bar(StrategyContext{std::span<const Bar>(bars.data(), t + 1), Position{}}));
  }
  return out;
}
}  // namespace

TEST(breakout, no_signal_before_warmup) {
  auto s = make(3, 2);
  const auto d = run(*s, bars_from_closes({10, 10, 10, 10, 11}));
  EXPECT_FALSE(d[0].has_value());
  EXPECT_FALSE(d[1].has_value());
  EXPECT_FALSE(d[2].has_value());
  EXPECT_TRUE(d[3].has_value());  // lookback + 1 = 4 bars
}

TEST(breakout, warmup_uses_the_longer_channel) {
  auto s = make(2, 4);
  const auto d = run(*s, bars_from_closes({10, 10, 10, 10, 10}));
  EXPECT_FALSE(d[3].has_value());
  EXPECT_TRUE(d[4].has_value());
}

TEST(breakout, enters_above_channel_high_and_exits_below_channel_low) {
  auto s = make(3, 2);
  // t=3 close 10 equals the channel high 10: not a breakout. t=4 close 11 > 10: long.
  // t=7 close 9 < min low of bars 5..6 (11): flat. t=9 close 13 > 12: long again.
  const auto d = run(*s, bars_from_closes({10, 10, 10, 10, 11, 12, 11, 9, 9, 13}));
  const std::vector<double> expected = {0, 0, 0, 0, 1, 1, 1, 0, 0, 1};
  for (std::size_t t = 3; t < expected.size(); ++t) {
    EXPECT_EQ(req(d[t]), expected[t]) << "t=" << t;
  }
}

TEST(breakout, close_equal_to_channel_low_does_not_exit) {
  auto s = make(2, 2);
  // t=2 close 11 > 10: long. t=3 close 10 equals the low (10) of bars 1..2: stay long.
  const auto d = run(*s, bars_from_closes({10, 10, 11, 10}));
  EXPECT_EQ(req(d[2]), 1.0);
  EXPECT_EQ(req(d[3]), 1.0);
}

TEST(breakout, rejects_bad_parameters) {
  auto code = [](const Params& p) { return make_strategy("breakout", p).error().code; };
  EXPECT_EQ(code({{"lookback", 0}, {"exit_lookback", 5}}), ErrorCode::invalid_argument);
  EXPECT_EQ(code({{"lookback", 5}, {"exit_lookback", 0}}), ErrorCode::invalid_argument);
  EXPECT_EQ(code({{"lookback", 2.5}, {"exit_lookback", 5}}), ErrorCode::invalid_argument);
  EXPECT_EQ(code({{"lookback", -3}, {"exit_lookback", 5}}), ErrorCode::invalid_argument);
  EXPECT_EQ(code({{"lookback", 5}}), ErrorCode::invalid_argument);
  EXPECT_EQ(code({{"exit_lookback", 5}}), ErrorCode::invalid_argument);
  EXPECT_EQ(code({{"lookback", 5}, {"exit_lookback", 5}, {"extra", 1}}),
            ErrorCode::invalid_argument);
}
