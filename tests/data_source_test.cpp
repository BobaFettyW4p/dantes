#include "dantes/data_source.hpp"

#include <gtest/gtest.h>

#include "test_support.hpp"

using namespace dantes;
using namespace dantes::testing;

TEST(bar_source, streams_all_bars_across_chunks) {
  auto bars = bars_from_closes({1, 2, 3, 4, 5, 6, 7});
  auto src = make_source(bars, 3);
  for (std::size_t i = 0; i < bars.size(); ++i) {
    auto n = src.next();
    ASSERT_TRUE(n.has_value());
    ASSERT_TRUE(n.value().has_value());
    EXPECT_EQ(req(n.value()).index, i);
    EXPECT_EQ(req(n.value()).bar, bars[i]);
  }
  auto end = src.next();
  ASSERT_TRUE(end.has_value());
  EXPECT_FALSE(end.value().has_value());
  EXPECT_FALSE(src.next().value().has_value());  // stays at the end
}

TEST(bar_source, empty_reader) {
  auto src = make_source({});
  auto n = src.next();
  ASSERT_TRUE(n.has_value());
  EXPECT_FALSE(n.value().has_value());
}

TEST(bar_source, rejects_duplicate_timestamp) {
  auto bars = bars_from_closes({1, 2, 3});
  bars[2].ts_open_ns = bars[1].ts_open_ns;
  auto src = make_source(bars);
  EXPECT_TRUE(src.next().has_value());
  EXPECT_TRUE(src.next().has_value());
  auto bad = src.next();
  ASSERT_FALSE(bad.has_value());
  EXPECT_EQ(bad.error().code, ErrorCode::corrupt);
}

TEST(bar_source, rejects_decreasing_timestamp_across_chunks) {
  auto bars = bars_from_closes({1, 2, 3, 4});
  std::swap(bars[1], bars[2]);
  auto src = make_source(bars, 1);
  EXPECT_TRUE(src.next().has_value());
  EXPECT_TRUE(src.next().has_value());
  EXPECT_FALSE(src.next().has_value());
}
