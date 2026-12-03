#include "dantes/portfolio.hpp"

#include <gtest/gtest.h>

#include "test_support.hpp"

using namespace dantes;
using namespace dantes::testing;

namespace {
FillEvent buy(fixed qty, fixed price, fixed fee = 0) { return {0, side::buy, qty, price, fee}; }
FillEvent sell(fixed qty, fixed price, fixed fee = 0) { return {0, side::sell, qty, price, fee}; }
}  // namespace

TEST(portfolio, buy_updates_cash_position_and_equity) {
  Portfolio p(fx(1000), false);
  ASSERT_TRUE(p.apply_fill(buy(fx(2), fx(100), fx(1))).has_value());
  EXPECT_EQ(p.cash(), fx(799));
  EXPECT_EQ(p.position().qty, fx(2));
  EXPECT_EQ(p.position().avg_price, fx(100));
  EXPECT_EQ(p.equity_at(fx(110)), fx(799) + fx(220));
}

TEST(portfolio, average_price_is_volume_weighted) {
  Portfolio p(fx(1000), false);
  ASSERT_TRUE(p.apply_fill(buy(fx(1), fx(100))).has_value());
  ASSERT_TRUE(p.apply_fill(buy(fx(3), fx(120))).has_value());
  EXPECT_EQ(p.position().avg_price, fx(115));
  ASSERT_TRUE(p.apply_fill(sell(fx(2), fx(130))).has_value());
  EXPECT_EQ(p.position().avg_price, fx(115));  // reducing keeps the average
  EXPECT_EQ(p.position().qty, fx(2));
}

TEST(portfolio, round_trip_pnl_includes_all_fees) {
  Portfolio p(fx(1000), false);
  ASSERT_TRUE(p.apply_fill(buy(fx(2), fx(100), fx(1))).has_value());
  ASSERT_TRUE(p.apply_fill(sell(fx(1), fx(110), fx(2))).has_value());
  EXPECT_TRUE(p.round_trip_pnl().empty());  // still open
  ASSERT_TRUE(p.apply_fill(sell(fx(1), fx(120), fx(3))).has_value());
  ASSERT_EQ(p.round_trip_pnl().size(), 1U);
  // (110-100)*1 + (120-100)*1 - (1+2+3)
  EXPECT_EQ(p.round_trip_pnl()[0], fx(24));
  EXPECT_EQ(p.position().qty, 0);
  EXPECT_EQ(p.position().avg_price, 0);
}

TEST(portfolio, short_rejected_unless_allowed) {
  Portfolio p(fx(1000), false);
  auto r = p.apply_fill(sell(fx(1), fx(100)));
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ErrorCode::invalid_argument);
  EXPECT_EQ(p.cash(), fx(1000));
  EXPECT_EQ(p.position().qty, 0);
}

TEST(portfolio, short_round_trip_and_flip) {
  Portfolio p(fx(1000), true);
  ASSERT_TRUE(p.apply_fill(sell(fx(2), fx(100))).has_value());
  EXPECT_EQ(p.cash(), fx(1200));
  EXPECT_EQ(p.position().qty, -fx(2));
  EXPECT_EQ(p.equity_at(fx(90)), fx(1200) - fx(180));
  // Buy 3 at 90: covers 2 (profit 20) and goes long 1 at 90.
  ASSERT_TRUE(p.apply_fill(buy(fx(3), fx(90))).has_value());
  ASSERT_EQ(p.round_trip_pnl().size(), 1U);
  EXPECT_EQ(p.round_trip_pnl()[0], fx(20));
  EXPECT_EQ(p.position().qty, fx(1));
  EXPECT_EQ(p.position().avg_price, fx(90));
}
