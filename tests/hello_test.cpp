#include <gtest/gtest.h>

#include <cstdint>
#include <optional>

#include "cratchet/timestamp.hpp"

TEST(hello, cratchet_core_parses_rfc3339) {
  const auto ns = cratchet::parse_rfc3339_ns("2026-11-18T01:02:03.123456Z");
  // 2026-11-18T01:02:03Z = 1794963723 s
  constexpr std::int64_t expected = 1'794'963'723'123'456'000;
  EXPECT_EQ(ns, std::optional<std::int64_t>{expected});
}

TEST(hello, cratchet_core_rejects_garbage) {
  EXPECT_FALSE(cratchet::parse_rfc3339_ns("not a timestamp").has_value());
}
