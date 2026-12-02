#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <type_traits>

#include "dantes/fixed.hpp"

namespace dantes {

// The names below are the D2 hand-off contract (CamelCase, per the task card), so they are exempt
// from the snake_case rule in .clang-tidy.
// NOLINTBEGIN(readability-identifier-naming)

struct Bar {
  std::int64_t ts_open_ns;  // UTC, bar open time, aligned to the bar size
  fixed open, high, low, close;
  fixed volume;  // base-currency volume
};

static_assert(sizeof(Bar) == 48, "Bar is a 48-byte record");
static_assert(alignof(Bar) == 8);
static_assert(std::is_trivially_copyable_v<Bar>);
static_assert(std::is_standard_layout_v<Bar>);

inline bool operator==(const Bar& a, const Bar& b) noexcept {
  return a.ts_open_ns == b.ts_open_ns && a.open == b.open && a.high == b.high && a.low == b.low &&
         a.close == b.close && a.volume == b.volume;
}

struct BarKey {
  std::string product;       // e.g. "BTC-USD"
  std::chrono::seconds bar;  // e.g. 60s
};

// NOLINTEND(readability-identifier-naming)

}  // namespace dantes
