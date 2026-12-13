#include <gtest/gtest.h>

#include <cstdint>
#include <random>

#include "dantes/engine.hpp"
#include "test_support.hpp"

using namespace dantes;
using namespace dantes::testing;

namespace {

// A target that depends on every field of every bar it is shown, so any peek at future data (or
// any change to past data) changes its output.
class hash_strategy final : public Strategy {
 public:
  std::optional<TargetPosition> on_bar(const StrategyContext& ctx) override {
    std::uint64_t h = 1469598103934665603ULL;
    for (const Bar& b : ctx.history) {
      for (const std::int64_t v : {b.ts_open_ns, b.open, b.high, b.low, b.close, b.volume}) {
        h = (h ^ static_cast<std::uint64_t>(v)) * 1099511628211ULL;
      }
    }
    const std::uint64_t pick = (h >> 17) % 7;
    if (pick == 6) return std::nullopt;
    return static_cast<double>(pick) / 2.5 - 1.0;  // -1, -0.6, -0.2, 0.2, 0.6, 1
  }
};

std::vector<Bar> random_bars(std::mt19937_64& rng, std::size_t n, std::int64_t first_ts) {
  std::uniform_int_distribution<fixed> price(fx(50), fx(150));
  std::vector<Bar> out;
  for (std::size_t i = 0; i < n; ++i) {
    const fixed o = price(rng);
    const fixed c = price(rng);
    out.push_back(Bar{first_ts + static_cast<std::int64_t>(i) * min_ns, o, std::max(o, c) + fx(1),
                      std::min(o, c) - fx(1), c, price(rng)});
  }
  return out;
}

struct outcome {
  std::vector<std::optional<TargetPosition>> decisions;
  RunResult result;
  bool history_ok;
};

outcome run_with(Strategy& inner, const std::vector<Bar>& bars) {
  recording_strategy rec(inner, bars);
  auto src = make_source(bars, 7);
  auto r = engine::run(src, rec, CostModel{5.0, 5.0, true}, fx(10'000));
  EXPECT_TRUE(r.has_value());
  return {rec.decisions, r ? std::move(r.value()) : RunResult{}, rec.history_ok};
}

}  // namespace

TEST(lookahead, history_never_contains_future_bars) {
  std::mt19937_64 rng(1);
  const auto bars = random_bars(rng, 40, 1'700'000'000LL * 1'000'000'000);
  auto s = make_strategy("sma_cross", Params{{"fast", 3}, {"slow", 8}});
  ASSERT_TRUE(s.has_value());
  const auto o = run_with(*s.value(), bars);
  EXPECT_TRUE(o.history_ok);
  EXPECT_EQ(o.decisions.size(), bars.size());
}

TEST(lookahead, decisions_up_to_t_ignore_every_later_bar) {
  constexpr std::size_t n = 50;
  constexpr std::int64_t t0 = 1'700'000'000LL * 1'000'000'000;
  for (std::uint64_t seed = 1; seed <= 4; ++seed) {
    std::mt19937_64 rng(seed);
    const auto original = random_bars(rng, n, t0);
    for (const bool use_sma : {false, true}) {
      auto make_one = [&]() -> std::unique_ptr<Strategy> {
        if (!use_sma) return std::make_unique<hash_strategy>();
        auto s = make_strategy("sma_cross", Params{{"fast", 2}, {"slow", 5}});
        return std::move(s.value());
      };
      auto base_strategy = make_one();
      const auto base = run_with(*base_strategy, original);
      ASSERT_TRUE(base.history_ok);

      for (std::size_t t = 0; t < n; ++t) {
        auto changed = original;
        const auto tail =
            random_bars(rng, n - t - 1, t0 + static_cast<std::int64_t>(t + 1) * min_ns);
        std::copy(tail.begin(), tail.end(), changed.begin() + static_cast<std::ptrdiff_t>(t) + 1);
        auto other_strategy = make_one();
        const auto other = run_with(*other_strategy, changed);
        ASSERT_TRUE(other.history_ok);
        for (std::size_t i = 0; i <= t; ++i) {
          ASSERT_EQ(base.decisions[i], other.decisions[i])
              << "seed " << seed << " sma " << use_sma << " t " << t << " decision " << i;
          // Equity at the close of bar i depends only on bars <= i, so it must match as well.
          ASSERT_EQ(base.result.equity_curve[i].equity, other.result.equity_curve[i].equity);
          ASSERT_EQ(base.result.equity_curve[i].position, other.result.equity_curve[i].position);
        }
      }
    }
  }
}
