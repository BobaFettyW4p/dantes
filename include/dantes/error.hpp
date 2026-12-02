#pragma once

#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>

#include "cratchet/result.hpp"

namespace dantes {

// The names below are the D2 hand-off contract (CamelCase, per the task card), so they are exempt
// from the snake_case rule in .clang-tidy.
// NOLINTBEGIN(readability-identifier-naming)

enum class ErrorCode : std::uint8_t {
  invalid_argument,  // caller passed something unusable (bad product, unaligned bar, ...)
  io,                // filesystem failure
  corrupt,           // file exists but is not a valid bar file (magic, CRC, truncation, order)
  mismatch,          // valid file, but for a different product or bar size
  parse,             // text could not be parsed as a number
  out_of_range,      // numeric value does not fit
};

struct Error {
  ErrorCode code;
  std::string message;
};

// Stand-in for `void` in Result, since cratchet::result is variant based.
struct Unit {};

// Result<void, E> is spelled Result<void>; build one with Result<void>::ok({}).
template <typename T, typename E = Error>
using Result = cratchet::result<std::conditional_t<std::is_void_v<T>, Unit, T>, E>;

// NOLINTEND(readability-identifier-naming)

}  // namespace dantes
