#include <gtest/gtest.h>

#include "dantes/strategy.hpp"
#include "test_support.hpp"

using namespace dantes;
using namespace dantes::testing;

namespace {
std::unique_ptr<Strategy> make(double fast, double slow) {
  auto s = make_strategy("sma_cross", Params{{"fast", fast}, {"slow", slow}});
  EXPECT_TRUE(s.has_value());
  return s ? std::move(s.value()) : nullptr;
}

std::optional<TargetPosition> decide(Strategy& s, const std::vector<Bar>& bars, std::size_t t) {
  return s.on_bar(StrategyContext{std::span<const Bar>(bars.data(), t + 1), Position{}});
}
}  // namespace

TEST(sma_cross, no_signal_before_slow_bars_exist) {
  auto s = make(2, 4);
  const auto bars = bars_from_closes({1, 2, 3, 4, 5});
  EXPECT_FALSE(decide(*s, bars, 0).has_value());
  EXPECT_FALSE(decide(*s, bars, 2).has_value());
  EXPECT_TRUE(decide(*s, bars, 3).has_value());
}

TEST(sma_cross, long_when_fast_above_slow_else_flat) {
  auto s = make(2, 3);
  // closes: ... SMA2 vs SMA3
  const auto bars = bars_from_closes({10, 10, 10, 12, 8, 6, 7, 20});
  EXPECT_EQ(req(decide(*s, bars, 2)), 0.0);  // equal
  EXPECT_EQ(req(decide(*s, bars, 3)), 1.0);  // 11 > 10.67
  EXPECT_EQ(req(decide(*s, bars, 4)), 0.0);  // 10 < 10
  // SMA2 = 7, SMA3 = 10 at t=5: (8+6)/2=7 vs (12+8+6)/3=8.67
  EXPECT_EQ(req(decide(*s, bars, 5)), 0.0);
  EXPECT_EQ(req(decide(*s, bars, 7)), 1.0);  // 13.5 > 11
}

TEST(sma_cross, equal_averages_are_flat) {
  auto s = make(1, 2);
  const auto bars = bars_from_closes({5, 5, 5});
  EXPECT_EQ(req(decide(*s, bars, 2)), 0.0);
}

TEST(sma_cross, rejects_bad_parameters) {
  auto code = [](const Params& p) { return make_strategy("sma_cross", p).error().code; };
  EXPECT_EQ(code({{"fast", 5}, {"slow", 5}}), ErrorCode::invalid_argument);
  EXPECT_EQ(code({{"fast", 6}, {"slow", 5}}), ErrorCode::invalid_argument);
  EXPECT_EQ(code({{"fast", 2.5}, {"slow", 5}}), ErrorCode::invalid_argument);
  EXPECT_EQ(code({{"fast", 0}, {"slow", 5}}), ErrorCode::invalid_argument);
  EXPECT_EQ(code({{"fast", 2}}), ErrorCode::invalid_argument);
  EXPECT_EQ(code({{"slow", 5}}), ErrorCode::invalid_argument);
  EXPECT_EQ(code({{"fast", 2}, {"slow", 5}, {"extra", 1}}), ErrorCode::invalid_argument);
}

TEST(sma_cross, unknown_strategy_is_an_error) {
  auto r = make_strategy("nope", {});
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ErrorCode::invalid_argument);
}
