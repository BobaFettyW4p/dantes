#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "dantes/bar_builder.hpp"
#include "dantes/error.hpp"

namespace dantes {

struct capture_summary {
  std::size_t files = 0;
  std::size_t frames = 0;          // every frame read, whatever its type
  std::size_t matches = 0;         // `match` frames for the product (before de-duplication)
  std::size_t bad_frames = 0;      // frames the parser rejected, or with unusable numbers
  std::int64_t first_recv_ns = 0;  // receive time of the first and last frame (valid if frames > 0)
  std::int64_t last_recv_ns = 0;
};

// Reads the capture files `<dir>/<YYYY-MM-DD>.jsonl` (an empty day bound is open, see
// cratchet::capture_files_in_range) in date order and feeds every live `match` frame for
// `product` to `builder`. `last_match` frames (the snapshot Coinbase sends on subscribe) are
// skipped: they predate the capture. Other channels and products are ignored. Trades are placed
// by their trade time, not the receive time.
// Errors: io (no files, unreadable file, malformed capture line).
[[nodiscard]] Result<capture_summary> read_capture_trades(const std::string& dir,
                                                          std::string_view product,
                                                          std::string_view first_day,
                                                          std::string_view last_day,
                                                          bar_builder& builder);

}  // namespace dantes
