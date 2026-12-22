#include "dantes/bar_builder.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include "dantes/fixed.hpp"
#include "test_support.hpp"

namespace {

using dantes::testing::fx;
using dantes::testing::min_ns;
using dantes::testing::req;

constexpr std::chrono::seconds minute{60};
constexpr std::int64_t t0 = 1'796'083'200LL * 1'000'000'000;  // a minute boundary

dantes::trade tr(std::int64_t id, std::int64_t offset_ns, std::int64_t price, std::int64_t size) {
  return dantes::trade{t0 + offset_ns, id, fx(price), fx(size)};
}

TEST(bar_builder, ohlcv_of_one_bucket) {
  const std::vector<dantes::trade> trades{tr(1, 1, 100, 1), tr(2, 2, 105, 2), tr(3, 3, 95, 3),
                                          tr(4, 4, 101, 4)};
  const auto bars = dantes::build_bars(trades, minute);
  ASSERT_EQ(bars.size(), 1U);
  EXPECT_EQ(bars[0], (dantes::Bar{t0, fx(100), fx(105), fx(95), fx(101), fx(10)}));
}

TEST(bar_builder, bucket_edges_belong_to_the_later_bar) {
  const std::vector<dantes::trade> trades{tr(1, 0, 10, 1), tr(2, min_ns - 1, 11, 1),
                                          tr(3, min_ns, 12, 1), tr(4, 2 * min_ns - 1, 13, 1)};
  const auto bars = dantes::build_bars(trades, minute);
  ASSERT_EQ(bars.size(), 2U);
  EXPECT_EQ(bars[0].ts_open_ns, t0);
  EXPECT_EQ(bars[0].open, fx(10));
  EXPECT_EQ(bars[0].close, fx(11));
  EXPECT_EQ(bars[1].ts_open_ns, t0 + min_ns);
  EXPECT_EQ(bars[1].open, fx(12));
  EXPECT_EQ(bars[1].close, fx(13));
}

TEST(bar_builder, open_and_close_follow_trade_id_not_arrival_order) {
  // Arrival order 3, 1, 4, 2; the trade times are in id order.
  const std::vector<dantes::trade> trades{tr(3, 30, 103, 1), tr(1, 10, 101, 1), tr(4, 40, 104, 1),
                                          tr(2, 20, 102, 1)};
  const auto bars = dantes::build_bars(trades, minute);
  ASSERT_EQ(bars.size(), 1U);
  EXPECT_EQ(bars[0].open, fx(101));
  EXPECT_EQ(bars[0].close, fx(104));
  EXPECT_EQ(bars[0].high, fx(104));
  EXPECT_EQ(bars[0].low, fx(101));
}

TEST(bar_builder, output_is_sorted_even_if_late_trades_open_earlier_buckets) {
  const std::vector<dantes::trade> trades{tr(5, 2 * min_ns, 1, 1), tr(1, 0, 1, 1),
                                          tr(3, min_ns, 1, 1)};
  const auto bars = dantes::build_bars(trades, minute);
  ASSERT_EQ(bars.size(), 3U);
  EXPECT_EQ(bars[0].ts_open_ns, t0);
  EXPECT_EQ(bars[1].ts_open_ns, t0 + min_ns);
  EXPECT_EQ(bars[2].ts_open_ns, t0 + 2 * min_ns);
}

TEST(bar_builder, duplicate_trade_ids_are_dropped_and_counted) {
  const std::vector<dantes::trade> trades{tr(1, 1, 100, 1), tr(2, 2, 101, 1), tr(2, 2, 101, 1),
                                          tr(1, 1, 100, 1)};
  dantes::build_stats stats;
  const auto bars = dantes::build_bars(trades, minute, &stats);
  ASSERT_EQ(bars.size(), 1U);
  EXPECT_EQ(bars[0].volume, fx(2));  // not 4
  EXPECT_EQ(stats.trades, 2U);
  EXPECT_EQ(stats.duplicates, 2U);
}

TEST(bar_builder, empty_minutes_produce_no_bar) {
  const std::vector<dantes::trade> trades{tr(1, 0, 10, 1), tr(2, 3 * min_ns + 5, 11, 1)};
  const auto bars = dantes::build_bars(trades, minute);
  ASSERT_EQ(bars.size(), 2U);
  EXPECT_EQ(bars[1].ts_open_ns, t0 + 3 * min_ns);
  EXPECT_TRUE(dantes::build_bars({}, minute).empty());
}

TEST(bar_builder, volume_sums_in_exact_fixed_point) {
  std::vector<dantes::trade> trades;
  for (std::int64_t i = 1; i <= 10; ++i) {
    trades.push_back(dantes::trade{t0, i, fx(1), 1});  // ten trades of 1e-8
  }
  const auto bars = dantes::build_bars(trades, minute);
  ASSERT_EQ(bars.size(), 1U);
  EXPECT_EQ(bars[0].volume, 10);
}

TEST(bar_builder, other_bar_sizes_and_bad_size) {
  const std::vector<dantes::trade> trades{tr(1, 0, 1, 1), tr(2, 4 * min_ns, 2, 1),
                                          tr(3, 5 * min_ns, 3, 1)};
  const auto bars = dantes::build_bars(trades, std::chrono::seconds(300));
  ASSERT_EQ(bars.size(), 2U);
  EXPECT_EQ(bars[0].close, fx(2));
  EXPECT_EQ(bars[1].open, fx(3));
  EXPECT_THROW(dantes::bar_builder{std::chrono::seconds(0)}, std::invalid_argument);
}

TEST(bar_builder, complete_range_excludes_the_first_and_last_partial_bars) {
  constexpr std::int64_t s = 1'000'000'000;
  // Started 30.5 s into a minute, stopped 5 min 20 s later.
  auto r = dantes::capture_complete_range(t0 + 30 * s + s / 2, t0 + 320 * s, minute);
  ASSERT_TRUE(r.has_value());
  EXPECT_EQ(req(r).start_ns, t0 + min_ns);
  EXPECT_EQ(req(r).end_ns, t0 + 5 * min_ns);
  // Stopping within the settle time of a minute boundary leaves that minute out.
  r = dantes::capture_complete_range(t0 + 30 * s, t0 + 300 * s + 2 * s, minute);
  ASSERT_TRUE(r.has_value());
  EXPECT_EQ(req(r).end_ns, t0 + 4 * min_ns);
  // Starting exactly on a boundary still drops that minute: the first trade may be missed.
  r = dantes::capture_complete_range(t0, t0 + 400 * s, minute);
  ASSERT_TRUE(r.has_value());
  EXPECT_EQ(req(r).start_ns, t0 + min_ns);
}

TEST(bar_builder, complete_range_is_empty_for_a_short_capture) {
  constexpr std::int64_t s = 1'000'000'000;
  EXPECT_FALSE(dantes::capture_complete_range(t0 + 10 * s, t0 + 100 * s, minute).has_value());
  EXPECT_FALSE(dantes::capture_complete_range(t0, t0, minute).has_value());
}

TEST(bar_builder, consecutive_ids_have_no_gaps_whatever_the_arrival_order) {
  dantes::bar_builder b{minute};
  for (const std::int64_t id : {3, 1, 5, 2, 4, 4, 1}) {
    b.add(tr(id, id * 10, 100, 1));
  }
  EXPECT_TRUE(b.gaps().empty());
}

TEST(bar_builder, a_jump_in_trade_ids_is_a_gap_with_the_surrounding_trade_times) {
  dantes::bar_builder b{minute};
  b.add(tr(10, 5, 100, 1));
  b.add(tr(11, min_ns + 7, 100, 1));
  b.add(tr(15, 3 * min_ns + 9, 100, 1));  // 12, 13, 14 missing
  b.add(tr(16, 3 * min_ns + 10, 100, 1));
  b.add(tr(20, 5 * min_ns, 100, 1));  // 17..19 missing
  const auto gaps = b.gaps();
  ASSERT_EQ(gaps.size(), 2U);
  EXPECT_EQ(gaps[0].first_missing_id, 12);
  EXPECT_EQ(gaps[0].last_missing_id, 14);
  EXPECT_EQ(gaps[0].missing(), 3);
  EXPECT_EQ(gaps[0].prev_time_ns, t0 + min_ns + 7);
  EXPECT_EQ(gaps[0].next_time_ns, t0 + 3 * min_ns + 9);
  EXPECT_EQ(gaps[1].first_missing_id, 17);
  EXPECT_EQ(gaps[1].missing(), 3);
}

TEST(bar_builder, id_tracking_merges_runs_whatever_the_arrival_order) {
  dantes::bar_builder b{minute};
  for (const std::int64_t id : {10, 14, 12, 11, 13}) {  // 12 joins left or right, 11 and 13 bridge
    b.add(tr(id, id, 100, 1));
  }
  EXPECT_EQ(b.tracked_id_runs(), 1U);
  EXPECT_TRUE(b.gaps().empty());
  EXPECT_EQ(b.stats().duplicates, 0U);
  b.add(tr(12, 12, 100, 1));  // inside the run
  b.add(tr(10, 10, 100, 1));  // first id of the run
  b.add(tr(14, 14, 100, 1));  // last id of the run
  EXPECT_EQ(b.stats().duplicates, 3U);
  EXPECT_EQ(b.stats().trades, 5U);
}

TEST(bar_builder, gap_times_come_from_the_trades_next_to_the_gap_after_merging) {
  dantes::bar_builder b{minute};
  b.add(tr(3, 300, 100, 1));
  b.add(tr(1, 100, 100, 1));
  b.add(tr(2, 200, 100, 1));  // run 1..3
  b.add(tr(7, 700, 100, 1));
  b.add(tr(6, 600, 100, 1));  // run 6..7
  b.add(tr(5, 500, 100, 1));  // run 5..7, a hole 4 remains
  const auto gaps = b.gaps();
  ASSERT_EQ(gaps.size(), 1U);
  EXPECT_EQ(gaps[0].first_missing_id, 4);
  EXPECT_EQ(gaps[0].last_missing_id, 4);
  EXPECT_EQ(gaps[0].prev_time_ns, t0 + 300);
  EXPECT_EQ(gaps[0].next_time_ns, t0 + 500);
  EXPECT_EQ(b.tracked_id_runs(), 2U);
}

TEST(bar_builder, a_million_consecutive_trades_are_one_id_run) {
  dantes::bar_builder b{minute};
  constexpr std::int64_t n = 1'000'000;
  for (std::int64_t id = 0; id < n; id += 2) {  // evens first, then odds: worst case for merging
    b.add(dantes::trade{t0 + id, id, fx(1), 1});
  }
  EXPECT_EQ(b.tracked_id_runs(), static_cast<std::size_t>(n / 2));
  for (std::int64_t id = 1; id < n; id += 2) {
    b.add(dantes::trade{t0 + id, id, fx(1), 1});
  }
  EXPECT_EQ(b.tracked_id_runs(), 1U);
  EXPECT_TRUE(b.gaps().empty());
  EXPECT_EQ(b.stats().trades, static_cast<std::size_t>(n));
}

}  // namespace
