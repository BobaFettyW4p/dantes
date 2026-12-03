#pragma once

#include <cmath>
#include <cstdint>

#include "dantes/fixed.hpp"

namespace dantes {

// 128-bit integer for exact intermediate products (fixed * fixed overflows int64).
// __extension__ keeps -Wpedantic quiet.
__extension__ using int128 = __int128;

// Rounding rule used everywhere the engine leaves fixed-point: round half away from zero.
// Divides num by den (den > 0).
[[nodiscard]] constexpr std::int64_t div_round(int128 num, int128 den) noexcept {
  const int128 half = den / 2;
  const int128 q = num >= 0 ? (num + half) / den : -((-num + half) / den);
  return static_cast<std::int64_t>(q);
}

// a * b, both fixed, result fixed, rounded half away from zero.
[[nodiscard]] constexpr fixed mul_fixed(fixed a, fixed b) noexcept {
  return div_round(static_cast<int128>(a) * static_cast<int128>(b), kFixedOne);
}

// Long-double raw value to fixed, rounded half away from zero.
[[nodiscard]] inline fixed round_to_fixed(long double raw) noexcept {
  return static_cast<fixed>(std::llroundl(raw));
}

}  // namespace dantes
