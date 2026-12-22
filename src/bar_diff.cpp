#include "dantes/bar_diff.hpp"

#include <algorithm>
#include <limits>

namespace dantes {

bool volume_within(fixed a, fixed b, std::int64_t tol_ppm) noexcept {
  const fixed hi = std::max(a, b);
  const fixed lo = std::min(a, b);
  if (lo < 0 || tol_ppm < 0) {
    return false;
  }
  const fixed diff = hi - lo;  // no overflow: both non-negative
  // diff * 1e6 <= hi * tol_ppm, without overflowing int64.
  constexpr std::int64_t million = 1'000'000;
  const auto limit = std::numeric_limits<std::int64_t>::max();
  if (diff > limit / million) {
    return false;
  }
  if (tol_ppm != 0 && hi > limit / tol_ppm) {
    return true;  // hi * tol_ppm exceeds anything diff * 1e6 can reach here
  }
  return diff * million <= hi * tol_ppm;
}

diff_summary diff_bars(std::span<const Bar> a, std::span<const Bar> b, std::int64_t volume_tol_ppm,
                       std::vector<bar_mismatch>& out) {
  diff_summary s;
  s.bars_a = a.size();
  s.bars_b = b.size();
  std::size_t i = 0;
  std::size_t j = 0;
  while (i < a.size() || j < b.size()) {
    if (j == b.size() || (i < a.size() && a[i].ts_open_ns < b[j].ts_open_ns)) {
      out.push_back(bar_mismatch{a[i].ts_open_ns, diff_kind::missing_b, a[i], std::nullopt});
      ++s.missing_b;
      ++i;
    } else if (i == a.size() || b[j].ts_open_ns < a[i].ts_open_ns) {
      out.push_back(bar_mismatch{b[j].ts_open_ns, diff_kind::missing_a, std::nullopt, b[j]});
      ++s.missing_a;
      ++j;
    } else {
      const Bar& x = a[i];
      const Bar& y = b[j];
      bar_mismatch m{x.ts_open_ns, diff_kind::differs, x, y};
      m.open = x.open != y.open;
      m.high = x.high != y.high;
      m.low = x.low != y.low;
      m.close = x.close != y.close;
      m.volume = !volume_within(x.volume, y.volume, volume_tol_ppm);
      if (m.open || m.high || m.low || m.close || m.volume) {
        out.push_back(m);
        ++s.differs;
      } else {
        ++s.matched;
      }
      ++i;
      ++j;
    }
  }
  return s;
}

void mark_explained(std::vector<bar_mismatch>& mismatches, std::span<const time_span> spans,
                    diff_summary& summary) {
  summary.explained = 0;
  for (bar_mismatch& m : mismatches) {
    m.explained = std::any_of(spans.begin(), spans.end(), [&](const time_span& span) {
      return m.ts_open_ns >= span.start_ns && m.ts_open_ns < span.end_ns;
    });
    if (m.explained) {
      ++summary.explained;
    }
  }
}

}  // namespace dantes
