#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "dantes/error.hpp"

namespace dantes {

// NOLINTBEGIN(readability-identifier-naming)  // contract names, see error.hpp
// Fixed-point: value = raw * 10^-8 (1e-8 resolution; BTC at 1e6 USD still fits in int64).
using fixed = std::int64_t;
inline constexpr int kScaleExp = 8;
inline constexpr fixed kFixedOne = 100'000'000;  // 10^kScaleExp
// NOLINTEND(readability-identifier-naming)

// Exact decimal parse: [-+]digits[.digits] or [-+].digits. No exponent, no whitespace.
// Digits past the 8th fractional place are accepted only if they are all zero (no rounding).
// Rejects empty input, a bare '.', a trailing '.', and values that overflow int64.
[[nodiscard]] Result<fixed> parse_fixed(std::string_view text);

// Exact decimal rendering, trailing zeros trimmed: 0 -> "0", 2712345000000 -> "27123.45",
// -1 -> "-0.00000001". Always round-trips through parse_fixed.
[[nodiscard]] std::string format_fixed(fixed value);

// Converts a double to fixed with exact round-half-to-even on the true binary value of `value`
// (no intermediate floating-point multiply). Rejects NaN, infinities and out-of-range values.
[[nodiscard]] Result<fixed> fixed_from_double(double value);

}  // namespace dantes
