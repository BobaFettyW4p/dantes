#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "dantes/bar.hpp"

namespace dantes {

enum class diff_kind : std::uint8_t {
  missing_a,  // a bar only in B
  missing_b,  // a bar only in A
  differs,    // in both, with different values
};

struct bar_mismatch {
  std::int64_t ts_open_ns = 0;
  diff_kind kind = diff_kind::differs;
  std::optional<Bar> a;
  std::optional<Bar> b;
  // Fields that differ (kind == differs). Volume only counts when it is outside the tolerance.
  bool open = false, high = false, low = false, close = false, volume = false;
  // Set by mark_explained: the minute lies inside a known capture gap.
  bool explained = false;
};

// A half-open time span [start_ns, end_ns).
struct time_span {
  std::int64_t start_ns;
  std::int64_t end_ns;
};

struct diff_summary {
  std::size_t bars_a = 0;
  std::size_t bars_b = 0;
  std::size_t matched = 0;  // in both and equal (volume within tolerance)
  std::size_t missing_a = 0;
  std::size_t missing_b = 0;
  std::size_t differs = 0;
  std::size_t explained = 0;  // mismatches inside a known gap (set by mark_explained)
  [[nodiscard]] bool ok() const noexcept {
    return missing_a == 0 && missing_b == 0 && differs == 0;
  }
};

// True if |a - b| <= max(|a|, |b|) * tol_ppm / 1e6, in exact integer arithmetic.
[[nodiscard]] bool volume_within(fixed a, fixed b, std::int64_t tol_ppm) noexcept;

// Compares two bar series, each sorted by ts_open_ns. Open, high, low and close must match
// exactly; volume within `volume_tol_ppm` (1000 = 0.1%). Mismatches are appended to `out` in
// timestamp order.
diff_summary diff_bars(std::span<const Bar> a, std::span<const Bar> b, std::int64_t volume_tol_ppm,
                       std::vector<bar_mismatch>& out);

// Marks every mismatch whose minute lies in one of `spans` as explained and counts them in
// `summary.explained`. Does not change ok(): an explained mismatch is still a mismatch.
void mark_explained(std::vector<bar_mismatch>& mismatches, std::span<const time_span> spans,
                    diff_summary& summary);

}  // namespace dantes
