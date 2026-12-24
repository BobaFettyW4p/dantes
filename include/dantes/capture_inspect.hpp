#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "dantes/error.hpp"
#include "dantes/json.hpp"

namespace dantes {

// Frame counts: kind -> product -> count. Kinds are `match`, `last_match`, `ticker`, `heartbeat`,
// `snapshot`, `l2update`, `subscriptions`, `error` and `unknown`. Frames that carry no product
// (`subscriptions`, `error`, `unknown`) are counted under the empty product "".
using kind_counts = std::map<std::string, std::map<std::string, std::size_t>, std::less<>>;

struct capture_file_report {
  std::string day;  // YYYY-MM-DD, from the file name
  std::uint64_t bytes = 0;
  std::size_t frames = 0;  // every line read
  std::size_t bad_frames =
      0;  // frames the parser rejected (also counted in `frames`, not in kinds)
  std::optional<std::int64_t> first_recv_ns;
  std::optional<std::int64_t> last_recv_ns;
  // Frames whose recv_ns is below the previous frame's (within the file).
  std::size_t recv_out_of_order = 0;
  // Longest recv_ns difference between consecutive frames in the file, in ns (0 if < 2 frames).
  std::int64_t longest_gap_ns = 0;
  kind_counts by_kind;
};

struct capture_inspection {
  std::vector<capture_file_report> files;  // in date order
  capture_file_report total;               // `day` is empty; first/last are over all files
};

// Reads the capture files `<dir>/<YYYY-MM-DD>.jsonl` within [first_day, last_day] (an empty bound
// is open) in one pass, parsing every frame. Errors (ErrorCode::io): no capture files, an
// unreadable directory or file, or a malformed line (the message names file and line).
[[nodiscard]] Result<capture_inspection> inspect_captures(const std::string& dir,
                                                          std::string_view first_day,
                                                          std::string_view last_day);

// Total number of frames of `kind` over all products.
[[nodiscard]] std::size_t count_kind(const kind_counts& counts, std::string_view kind);

// Sorted warning names for a set of counts: no_match_frames, no_l2_frames, no_ticker_frames,
// no_heartbeat_frames, recv_not_monotonic, gap_over_5s, bad_frames, error_frames.
[[nodiscard]] std::vector<std::string> capture_warnings(const capture_file_report& report);

// Nanosecond-precision RFC 3339 UTC, e.g. 2026-12-01T00:00:30.500000000Z.
[[nodiscard]] std::string format_recv_time(std::int64_t ns);

// The JSONL lines the CLI prints: type "file" (one per file) and type "summary".
[[nodiscard]] json file_report_json(const capture_file_report& report);
[[nodiscard]] json summary_json(const capture_inspection& inspection);

}  // namespace dantes
