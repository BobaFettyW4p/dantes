#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "dantes/bar.hpp"
#include "dantes/error.hpp"

namespace dantes {

// Coinbase Exchange REST candles (1-minute granularity): URL building, response parsing and the
// request window iterator. No I/O happens here.

inline constexpr std::int64_t candle_seconds = 60;
inline constexpr std::int64_t max_candles_per_request = 300;
inline constexpr std::int64_t ns_per_second = 1'000'000'000;

// One request window, in whole seconds since the epoch: the bars with open times in
// [start_s, end_s). Never more than max_candles_per_request minutes long.
struct candle_window {
  std::int64_t start_s;
  std::int64_t end_s;
};

// Splits [start_ns, end_ns) into consecutive windows of up to 300 minutes, the first starting at
// start_ns. The windows are adjacent: no overlap, no holes. The last one is shorter when the span
// is not a multiple of 300 minutes. Both ends must be minute aligned with start <= end
// (invalid_argument otherwise); an empty range yields no windows.
class candle_window_iterator {
 public:
  [[nodiscard]] static Result<candle_window_iterator> create(std::int64_t start_ns,
                                                             std::int64_t end_ns);
  // The next window, or nullopt once [start, end) is covered.
  std::optional<candle_window> next() noexcept;

 private:
  candle_window_iterator(std::int64_t next_s, std::int64_t end_s)
      : next_s_(next_s), end_s_(end_s) {}
  std::int64_t next_s_;
  std::int64_t end_s_;
};

// "1970-01-01T00:00:00Z" style UTC timestamp for whole seconds since the epoch.
[[nodiscard]] std::string format_rfc3339_utc(std::int64_t seconds);

// `<base_url>/products/<product>/candles?granularity=60&start=<rfc3339>&end=<rfc3339>`.
// Coinbase treats `end` as inclusive, so it is the open time of the window's last minute
// (window.end_s - 60) and a full window returns exactly 300 candles.
[[nodiscard]] std::string build_candles_url(std::string_view base_url, std::string_view product,
                                            const candle_window& window);

// Parses a candles response body, `[[time_s, low, high, open, close, volume], ...]` newest first,
// into bars ordered oldest first. Gaps (minutes without trades) stay absent. Prices and volume
// go through fixed_from_double (round-half-even, see docs/bar-format.md). Rejects anything that
// is not an array of 6-number rows, times that are not minute aligned, and duplicate or
// non-descending times.
[[nodiscard]] Result<std::vector<Bar>> parse_candles(std::string_view body);

}  // namespace dantes
