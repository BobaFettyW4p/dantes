#include "dantes/coinbase_rest.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "cratchet/timestamp.hpp"
#include "dantes/fixed.hpp"

namespace {

using dantes::candle_window;
using dantes::ns_per_second;

std::string read_fixture(const std::string& name) {
  std::ifstream in(std::string(DANTES_TEST_DATA_DIR) + "/rest/" + name, std::ios::binary);
  EXPECT_TRUE(in.good()) << name;
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::int64_t ns_of(const char* rfc3339) {
  const auto ns = cratchet::parse_rfc3339_ns(rfc3339);
  EXPECT_TRUE(ns.has_value());
  return ns.value_or(0);
}

dantes::fixed fx(const char* text) { return dantes::parse_fixed(text).value(); }

std::vector<candle_window> all_windows(std::int64_t start_ns, std::int64_t end_ns) {
  auto it = dantes::candle_window_iterator::create(start_ns, end_ns);
  EXPECT_TRUE(it.has_value());
  if (!it.has_value()) {
    return {};
  }
  std::vector<candle_window> out;
  while (auto w = it.value().next()) {
    out.push_back(*w);
  }
  return out;
}

// No overlap, no holes, never more than 300 minutes, exact coverage of [start, end).
void expect_covers(const std::vector<candle_window>& windows, std::int64_t start_ns,
                   std::int64_t end_ns) {
  std::int64_t cursor = start_ns / ns_per_second;
  for (const auto& w : windows) {
    EXPECT_EQ(w.start_s, cursor);
    EXPECT_GT(w.end_s, w.start_s);
    EXPECT_LE(w.end_s - w.start_s, 300 * 60);
    cursor = w.end_s;
  }
  EXPECT_EQ(cursor, end_ns / ns_per_second);
}

}  // namespace

TEST(backfill_parse, reverses_to_oldest_first_and_keeps_gaps) {
  const auto bars = dantes::parse_candles(read_fixture("candles_gap.json"));
  ASSERT_TRUE(bars.has_value()) << (bars.has_value() ? "" : bars.error().message);
  const auto& b = bars.value();
  ASSERT_EQ(b.size(), 4U);  // 00:02 and 00:03 had no trades and stay absent
  const std::int64_t t0 = ns_of("2025-01-01T00:00:00Z");
  const std::int64_t minute = 60 * ns_per_second;
  EXPECT_EQ(b[0].ts_open_ns, t0);
  EXPECT_EQ(b[1].ts_open_ns, t0 + minute);
  EXPECT_EQ(b[2].ts_open_ns, t0 + (4 * minute));
  EXPECT_EQ(b[3].ts_open_ns, t0 + (5 * minute));
}

TEST(backfill_parse, maps_columns_and_converts_per_the_helper) {
  const auto bars = dantes::parse_candles(read_fixture("candles_gap.json"));
  ASSERT_TRUE(bars.has_value()) << (bars.has_value() ? "" : bars.error().message);
  // Row [time, low, high, open, close, volume] = [..660, 93450.12, 93499.99, 93455.5, 93480,
  // 12.34567891]
  const auto& bar = bars.value()[1];
  EXPECT_EQ(bar.low, fx("93450.12"));
  EXPECT_EQ(bar.high, fx("93499.99"));
  EXPECT_EQ(bar.open, fx("93455.5"));
  EXPECT_EQ(bar.close, fx("93480"));
  EXPECT_EQ(bar.volume, fx("12.34567891"));
  EXPECT_EQ(bar.volume, dantes::fixed_from_double(12.34567891).value());
  // Integer JSON numbers are accepted too.
  EXPECT_EQ(bars.value()[0].close, fx("93455.5"));
  EXPECT_EQ(bars.value()[0].volume, 3 * dantes::kFixedOne);
}

TEST(backfill_parse, empty_array_is_no_bars) {
  const auto bars = dantes::parse_candles(read_fixture("candles_empty.json"));
  ASSERT_TRUE(bars.has_value()) << (bars.has_value() ? "" : bars.error().message);
  EXPECT_TRUE(bars.value().empty());
}

TEST(backfill_parse, rejects_bad_bodies) {
  for (const char* name : {"error_not_found.json", "candles_short_row.json",
                           "candles_unaligned.json", "candles_oldest_first.json"}) {
    const auto bars = dantes::parse_candles(read_fixture(name));
    ASSERT_FALSE(bars.has_value()) << name;
    EXPECT_EQ(bars.error().code, dantes::ErrorCode::parse) << name;
  }
  EXPECT_FALSE(dantes::parse_candles("").has_value());
  EXPECT_FALSE(dantes::parse_candles("[[1735689600,1,2,3,4,\"5\"]]").has_value());
  EXPECT_FALSE(dantes::parse_candles("[[1735689600,1,2,3,4,5,6]]").has_value());
  EXPECT_FALSE(dantes::parse_candles("[1735689600]").has_value());
}

TEST(backfill_url, formats_rfc3339_utc) {
  EXPECT_EQ(dantes::format_rfc3339_utc(0), "1970-01-01T00:00:00Z");
  EXPECT_EQ(dantes::format_rfc3339_utc(1735689600), "2025-01-01T00:00:00Z");
  EXPECT_EQ(dantes::format_rfc3339_utc(1709164799), "2024-02-28T23:59:59Z");
  EXPECT_EQ(dantes::format_rfc3339_utc(1709251200), "2024-03-01T00:00:00Z");
  EXPECT_EQ(dantes::format_rfc3339_utc(-1), "1969-12-31T23:59:59Z");
}

TEST(backfill_url, end_is_the_last_minute_of_the_window) {
  const candle_window w{1735689600, 1735689600 + (300 * 60)};
  EXPECT_EQ(dantes::build_candles_url("https://api.exchange.coinbase.com", "BTC-USD", w),
            "https://api.exchange.coinbase.com/products/BTC-USD/candles?granularity=60"
            "&start=2025-01-01T00:00:00Z&end=2025-01-01T04:59:00Z");
}

TEST(backfill_windows, covers_a_day_in_300_minute_windows) {
  const auto start = ns_of("2025-01-01T00:00:00Z");
  const auto end = ns_of("2025-01-02T00:00:00Z");
  const auto windows = all_windows(start, end);
  expect_covers(windows, start, end);
  ASSERT_EQ(windows.size(), 5U);  // 1440 = 4 * 300 + 240
  EXPECT_EQ(windows[3].end_s - windows[3].start_s, 300 * 60);
  EXPECT_EQ(windows[4].end_s - windows[4].start_s, 240 * 60);
}

TEST(backfill_windows, exact_multiple_has_no_empty_tail) {
  const auto start = ns_of("2025-01-01T00:00:00Z");
  const auto end = ns_of("2025-01-01T10:00:00Z");  // 600 minutes
  const auto windows = all_windows(start, end);
  expect_covers(windows, start, end);
  EXPECT_EQ(windows.size(), 2U);
}

TEST(backfill_windows, end_not_a_multiple_of_300_minutes) {
  const auto start = ns_of("2024-12-31T23:59:00Z");
  const auto end = ns_of("2025-01-01T00:01:00Z");  // 2 minutes across a year boundary
  const auto windows = all_windows(start, end);
  expect_covers(windows, start, end);
  ASSERT_EQ(windows.size(), 1U);
  EXPECT_EQ(windows[0].end_s - windows[0].start_s, 120);
}

TEST(backfill_windows, two_years_cover_with_no_overlap_or_holes) {
  const auto start = ns_of("2023-01-01T00:00:00Z");
  const auto end = ns_of("2025-01-01T00:00:00Z");  // spans the 2024-02-29 leap day
  expect_covers(all_windows(start, end), start, end);
}

TEST(backfill_windows, empty_range_and_bad_input) {
  const auto t = ns_of("2025-01-01T00:00:00Z");
  EXPECT_TRUE(all_windows(t, t).empty());
  EXPECT_FALSE(dantes::candle_window_iterator::create(t, t - (60 * ns_per_second)).has_value());
  EXPECT_FALSE(dantes::candle_window_iterator::create(t + ns_per_second, t + (600 * ns_per_second))
                   .has_value());
  EXPECT_FALSE(dantes::candle_window_iterator::create(t, t + (90 * ns_per_second)).has_value());
}
