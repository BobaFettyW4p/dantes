#include "dantes/broker.hpp"

#include <gtest/gtest.h>

#include "test_support.hpp"

using namespace dantes;
using namespace dantes::testing;

namespace {
Bar bar_open(fixed open) { return make_bar(0, open, open); }
}  // namespace

TEST(broker, no_costs_buys_target_fraction_at_open) {
  Broker b(CostModel{});
  Portfolio p(fx(1000), false);
  auto f = b.fill(bar_open(fx(100)), 0.5, p);
  ASSERT_TRUE(f.has_value());
  EXPECT_EQ(req(f).dir, side::buy);
  EXPECT_EQ(req(f).qty, fx(5));
  EXPECT_EQ(req(f).price, fx(100));
  EXPECT_EQ(req(f).fee, 0);
}

TEST(broker, slippage_goes_against_the_trader_and_fee_is_on_notional) {
  Broker b(CostModel{10.0, 20.0, false});  // 10 bps fee, 20 bps slippage
  Portfolio p(fx(1000), false);
  auto buy = b.fill(bar_open(fx(100)), 0.5, p);
  ASSERT_TRUE(buy.has_value());
  EXPECT_EQ(req(buy).price, 10020'000'000);  // 100.20
  EXPECT_EQ(req(buy).qty, fx(5));
  EXPECT_EQ(req(buy).fee, 50'100'000);  // 0.001 * 5 * 100.20 = 0.501
  ASSERT_TRUE(p.apply_fill(req(buy)).has_value());
  auto sell = b.fill(bar_open(fx(100)), 0.0, p);
  ASSERT_TRUE(sell.has_value());
  EXPECT_EQ(req(sell).dir, side::sell);
  EXPECT_EQ(req(sell).price, 9980'000'000);  // 99.80
  EXPECT_EQ(req(sell).qty, fx(5));
}

TEST(broker, full_long_is_capped_so_cash_stays_non_negative) {
  Broker b(CostModel{100.0, 100.0, false});
  Portfolio p(fx(10201), false);
  auto f = b.fill(bar_open(fx(100)), 1.0, p);
  ASSERT_TRUE(f.has_value());
  EXPECT_EQ(req(f).qty, fx(100));  // uncapped would be 102.01
  ASSERT_TRUE(p.apply_fill(req(f)).has_value());
  EXPECT_EQ(p.cash(), 0);
}

TEST(broker, quantity_truncates_toward_zero) {
  Broker b(CostModel{});
  Portfolio p(fx(100), false);
  auto f = b.fill(bar_open(fx(3)), 1.0, p);  // 33.333333333...
  ASSERT_TRUE(f.has_value());
  EXPECT_EQ(req(f).qty, 3'333'333'333);
}

TEST(broker, negative_target_clamped_to_flat_without_shorting) {
  Broker b(CostModel{});
  Portfolio p(fx(1000), false);
  EXPECT_FALSE(b.fill(bar_open(fx(100)), -1.0, p).has_value());
}

TEST(broker, shorts_when_allowed) {
  Broker b(CostModel{0, 0, true});
  Portfolio p(fx(1000), true);
  auto f = b.fill(bar_open(fx(100)), -0.5, p);
  ASSERT_TRUE(f.has_value());
  EXPECT_EQ(req(f).dir, side::sell);
  EXPECT_EQ(req(f).qty, fx(5));
  ASSERT_TRUE(p.apply_fill(req(f)).has_value());
  // Already at target: nothing to do.
  EXPECT_FALSE(b.fill(bar_open(fx(100)), -0.5, p).has_value());
}

TEST(broker, no_trade_when_already_at_target) {
  Broker b(CostModel{});
  Portfolio p(fx(1000), false);
  EXPECT_FALSE(b.fill(bar_open(fx(100)), 0.0, p).has_value());
}
