#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include "dantes/broker.hpp"
#include "dantes/error.hpp"
#include "dantes/fixed.hpp"
#include "dantes/json.hpp"
#include "dantes/strategy.hpp"

namespace dantes {

// NOLINTBEGIN(readability-identifier-naming)  // contract names, see error.hpp

// One manifest line, validated. Format: docs/result-schema.md.
struct Manifest {
  std::string run_id;
  std::string strategy;
  Params params;
  std::string product;
  std::chrono::seconds bar{0};
  std::int64_t start_ns = 0;  // inclusive
  std::int64_t end_ns = 0;    // exclusive
  CostModel costs;
  fixed initial_cash = 0;
  std::filesystem::path data_root;
  json raw;  // the line as parsed, echoed into the result
};

// NOLINTEND(readability-identifier-naming)

// Parses and validates one manifest line. Errors are invalid_argument (bad content) or parse
// (not JSON). The strategy name and parameters are checked later, by make_strategy.
[[nodiscard]] Result<Manifest> parse_manifest_line(std::string_view line);

// Returns line `index` (0-based, without the line terminator) of the manifest file. A final
// newline does not start another line. Errors: io (cannot open), out_of_range (no such line).
[[nodiscard]] Result<std::string> read_manifest_line(const std::filesystem::path& path,
                                                     std::size_t index);

// "1m", "5m", "1h", "1d", "30s": a positive integer followed by s, m, h or d.
[[nodiscard]] Result<std::chrono::seconds> parse_bar_size(std::string_view text);

// "YYYY-MM-DDTHH:MM:SSZ" (UTC, whole seconds) to nanoseconds since the Unix epoch.
[[nodiscard]] Result<std::int64_t> parse_utc_timestamp(std::string_view text);

}  // namespace dantes
