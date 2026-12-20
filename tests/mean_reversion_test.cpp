#include <gtest/gtest.h>

#include <limits>

#include "dantes/strategy.hpp"
#include "test_support.hpp"

using namespace dantes;
using namespace dantes::testing;

namespace {
std::unique_ptr<Strategy> make(double allow_short = 0) {
  // Window 3 and two equal closes plus one odd one give |z| = sqrt(2), so entry_z 1 is crossed.
  auto s = make_strategy(
      "mean_reversion",
      Params{{"window", 3}, {"entry_z", 1.0}, {"exit_z", 0.0}, {"allow_short", allow_short}});
  EXPECT_TRUE(s.has_value());
  return s ? std::move(s.value()) : nullptr;
}

std::vector<std::optional<TargetPosition>> run(Strategy& s, const std::vector<Bar>& bars) {
  std::vector<std::optional<TargetPosition>> out;
  for (std::size_t t = 0; t < bars.size(); ++t) {
    out.push_back(s.on_bar(StrategyContext{std::span<const Bar>(bars.data(), t + 1), Position{}}));
  }
  return out;
}
}  // namespace

TEST(mean_reversion, no_signal_before_window_is_full) {
  auto s = make();
  const auto d = run(*s, bars_from_closes({10, 10, 8}));
  EXPECT_FALSE(d[0].has_value());
  EXPECT_FALSE(d[1].has_value());
  EXPECT_TRUE(d[2].has_value());
}

TEST(mean_reversion, long_below_minus_entry_and_flat_above_minus_exit) {
  auto s = make();
  // t=2 window 10,10,8: z=-1.41 < -1, long. t=3 window 10,8,8 ... closes 10,10,8,8,10:
  // t=3 window 10,8,8: z=-0.71, not above 0, hold. t=4 window 8,8,10: z=+1.41 > 0, flat.
  const auto d = run(*s, bars_from_closes({10, 10, 8, 8, 10}));
  EXPECT_EQ(req(d[2]), 1.0);
  EXPECT_EQ(req(d[3]), 1.0);
  EXPECT_EQ(req(d[4]), 0.0);
}

TEST(mean_reversion, flat_window_has_no_z_score_and_holds) {
  auto s = make();
  const auto d = run(*s, bars_from_closes({10, 10, 10, 10, 8}));
  EXPECT_EQ(req(d[2]), 0.0);
  EXPECT_EQ(req(d[3]), 0.0);
  EXPECT_EQ(req(d[4]), 1.0);  // window 10,10,8
}

TEST(mean_reversion, never_short_by_default) {
  auto s = make();
  const auto d = run(*s, bars_from_closes({10, 10, 12, 10}));
  EXPECT_EQ(req(d[2]), 0.0);  // z=+1.41 would short
  EXPECT_EQ(req(d[3]), 0.0);
}

TEST(mean_reversion, shorts_above_entry_and_covers_below_exit_when_allowed) {
  auto s = make(1);
  // t=2 window 10,10,12: z=+1.41 > 1, short. t=3 window 10,12,12: z=+0.71, hold.
  // t=4 window 12,12,10: z=-1.41 < 0, cover; and < -1 so the long side enters on a later bar only
  // from flat: state goes short -> flat here.
  const auto d = run(*s, bars_from_closes({10, 10, 12, 12, 10}));
  EXPECT_EQ(req(d[2]), -1.0);
  EXPECT_EQ(req(d[3]), -1.0);
  EXPECT_EQ(req(d[4]), 0.0);
}

TEST(mean_reversion, rejects_bad_parameters) {
  auto code = [](const Params& p) { return make_strategy("mean_reversion", p).error().code; };
  const Params ok{{"window", 20}, {"entry_z", 2.0}, {"exit_z", 0.5}};
  EXPECT_TRUE(make_strategy("mean_reversion", ok).has_value());
  auto with = [&ok](const std::string& key, double v) {
    Params p = ok;
    p[key] = v;
    return p;
  };
  const double nan = std::numeric_limits<double>::quiet_NaN();
  EXPECT_EQ(code(with("window", 1)), ErrorCode::invalid_argument);
  EXPECT_EQ(code(with("window", 2.5)), ErrorCode::invalid_argument);
  EXPECT_EQ(code(with("entry_z", 0)), ErrorCode::invalid_argument);
  EXPECT_EQ(code(with("entry_z", nan)), ErrorCode::invalid_argument);
  EXPECT_EQ(code(with("exit_z", -0.1)), ErrorCode::invalid_argument);
  EXPECT_EQ(code(with("exit_z", 2.0)), ErrorCode::invalid_argument);  // must be < entry_z
  EXPECT_EQ(code(with("allow_short", 2)), ErrorCode::invalid_argument);
  EXPECT_EQ(code(with("extra", 1)), ErrorCode::invalid_argument);
  Params missing = ok;
  missing.erase("exit_z");
  EXPECT_EQ(code(missing), ErrorCode::invalid_argument);
}
