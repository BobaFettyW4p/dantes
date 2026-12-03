#include "dantes/fixed.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

using dantes::ErrorCode;
using dantes::fixed;
using dantes::fixed_from_double;
using dantes::format_fixed;
using dantes::parse_fixed;

namespace {
constexpr fixed max_raw = std::numeric_limits<fixed>::max();
constexpr fixed min_raw = std::numeric_limits<fixed>::min();
}  // namespace

TEST(fixed, parse_table) {
  struct table_case {
    const char* text;
    fixed raw;
  };
  const std::vector<table_case> cases = {
      {"0", 0},
      {"0.0", 0},
      {"-0", 0},
      {"27123.45", 2'712'345'000'000},
      {"1", 100'000'000},
      {"+1.5", 150'000'000},
      {"0.00000001", 1},
      {"-0.00000001", -1},
      {".5", 50'000'000},
      {"-.5", -50'000'000},
      {"00012.5", 1'250'000'000},
      {"1.500000000000", 150'000'000},  // extra zeros are exact
      {"92233720368.54775807", max_raw},
      {"-92233720368.54775808", min_raw},
  };
  for (const auto& c : cases) {
    auto r = parse_fixed(c.text);
    ASSERT_TRUE(r.has_value()) << c.text;
    EXPECT_EQ(r.value(), c.raw) << c.text;
  }
}

TEST(fixed, parse_rejects) {
  for (const char* t : {"", "-", "+", ".", "5.", "-.", "abc", "1e5", "1.2.3", " 1", "1 ", "--1",
                        "0x10", "1,5", "0.000000001" /* 9th digit nonzero */}) {
    auto r = parse_fixed(t);
    ASSERT_FALSE(r.has_value()) << t;
    EXPECT_EQ(r.error().code, ErrorCode::parse) << t;
  }
}

TEST(fixed, parse_rejects_overflow) {
  for (const char* t : {"92233720368.54775808", "-92233720368.54775809", "92233720369",
                        "999999999999999999999999", "-999999999999999999999999"}) {
    auto r = parse_fixed(t);
    ASSERT_FALSE(r.has_value()) << t;
    EXPECT_EQ(r.error().code, ErrorCode::out_of_range) << t;
  }
}

TEST(fixed, format_table) {
  EXPECT_EQ(format_fixed(0), "0");
  EXPECT_EQ(format_fixed(1), "0.00000001");
  EXPECT_EQ(format_fixed(-1), "-0.00000001");
  EXPECT_EQ(format_fixed(2'712'345'000'000), "27123.45");
  EXPECT_EQ(format_fixed(100'000'000), "1");
  EXPECT_EQ(format_fixed(-150'000'000), "-1.5");
  EXPECT_EQ(format_fixed(max_raw), "92233720368.54775807");
  EXPECT_EQ(format_fixed(min_raw), "-92233720368.54775808");
}

TEST(fixed, round_trip) {
  for (fixed v : {fixed{0}, fixed{1}, fixed{-1}, fixed{99'999'999}, fixed{100'000'001},
                  fixed{-123'456'789'012}, fixed{1'000'000} * 100'000'000, max_raw, min_raw}) {
    auto r = parse_fixed(format_fixed(v));
    ASSERT_TRUE(r.has_value()) << v;
    EXPECT_EQ(r.value(), v);
  }
}

TEST(fixed, from_double_basic) {
  EXPECT_EQ(fixed_from_double(0.0).value(), 0);
  EXPECT_EQ(fixed_from_double(-0.0).value(), 0);
  EXPECT_EQ(fixed_from_double(1.0).value(), 100'000'000);
  EXPECT_EQ(fixed_from_double(27123.45).value(), 2'712'345'000'000);
  EXPECT_EQ(fixed_from_double(-27123.45).value(), -2'712'345'000'000);
  EXPECT_EQ(fixed_from_double(0.1).value(), 10'000'000);
  EXPECT_EQ(fixed_from_double(1e6).value(), 100'000'000'000'000);
}

TEST(fixed, from_double_round_half_even) {
  // 2^-9 = 0.001953125 is exact in binary; times 1e8 is exactly 195312.5.
  constexpr double k = 1.0 / 512.0;
  EXPECT_EQ(fixed_from_double(k).value(), 195'312);      // tie -> even (down)
  EXPECT_EQ(fixed_from_double(3 * k).value(), 585'938);  // 585937.5 -> even (up)
  EXPECT_EQ(fixed_from_double(-k).value(), -195'312);
  EXPECT_EQ(fixed_from_double(-3 * k).value(), -585'938);
  EXPECT_EQ(fixed_from_double(0.4e-8).value(), 0);
  EXPECT_EQ(fixed_from_double(0.6e-8).value(), 1);
  // The double nearest 5e-9 lies just above the true tie, so exact rounding goes up.
  EXPECT_EQ(fixed_from_double(5e-9).value(), 1);
}

TEST(fixed, from_double_rejects) {
  for (double d :
       {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
        -std::numeric_limits<double>::infinity(), 1e11, -1e11, 1e300}) {
    auto r = fixed_from_double(d);
    ASSERT_FALSE(r.has_value()) << d;
    EXPECT_EQ(r.error().code, ErrorCode::out_of_range) << d;
  }
  EXPECT_EQ(fixed_from_double(5e-324).value(), 0);  // denormal rounds to zero
}
