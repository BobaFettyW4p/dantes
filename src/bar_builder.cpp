#include "dantes/bar_builder.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace dantes {

namespace {
constexpr std::int64_t ns_per_s = 1'000'000'000;

// Floor division for the (unexpected) case of negative times.
std::int64_t floor_to(std::int64_t value, std::int64_t unit) {
  std::int64_t q = value / unit;
  if (value % unit != 0 && value < 0) {
    --q;
  }
  return q * unit;
}
}  // namespace

bar_builder::bar_builder(std::chrono::seconds bar) : bar_ns_(bar.count() * ns_per_s) {
  if (bar.count() <= 0) {
    throw std::invalid_argument("bar_builder: bar size must be positive");
  }
}

void bar_builder::add(const trade& t) {
  if (!seen_.emplace(t.trade_id, t.time_ns).second) {
    ++stats_.duplicates;
    return;
  }
  ++stats_.trades;
  const std::int64_t ts = floor_to(t.time_ns, bar_ns_);
  const auto [it, inserted] = buckets_.try_emplace(
      ts, bucket{t.trade_id, t.trade_id, t.price, t.price, t.price, t.price, t.size});
  if (inserted) {
    return;
  }
  bucket& b = it->second;
  if (t.trade_id < b.first_id) {
    b.first_id = t.trade_id;
    b.open = t.price;
  }
  if (t.trade_id > b.last_id) {
    b.last_id = t.trade_id;
    b.close = t.price;
  }
  b.high = std::max(b.high, t.price);
  b.low = std::min(b.low, t.price);
  b.volume += t.size;
}

std::vector<Bar> bar_builder::bars() const {
  std::vector<Bar> out;
  out.reserve(buckets_.size());
  for (const auto& [ts, b] : buckets_) {
    out.push_back(Bar{ts, b.open, b.high, b.low, b.close, b.volume});
  }
  return out;
}

std::vector<trade_gap> bar_builder::gaps() const {
  std::vector<std::pair<std::int64_t, std::int64_t>> ids(seen_.begin(), seen_.end());
  std::sort(ids.begin(), ids.end());
  std::vector<trade_gap> out;
  for (std::size_t i = 1; i < ids.size(); ++i) {
    if (ids[i].first > ids[i - 1].first + 1) {
      out.push_back(
          trade_gap{ids[i - 1].first + 1, ids[i].first - 1, ids[i - 1].second, ids[i].second});
    }
  }
  return out;
}

std::vector<Bar> build_bars(std::span<const trade> trades, std::chrono::seconds bar,
                            build_stats* stats) {
  bar_builder builder(bar);
  for (const trade& t : trades) {
    builder.add(t);
  }
  if (stats != nullptr) {
    *stats = builder.stats();
  }
  return builder.bars();
}

std::optional<complete_range> capture_complete_range(std::int64_t first_recv_ns,
                                                     std::int64_t last_recv_ns,
                                                     std::chrono::seconds bar,
                                                     std::chrono::seconds settle) {
  const std::int64_t bar_ns = bar.count() * ns_per_s;
  if (bar_ns <= 0) {
    return std::nullopt;
  }
  const std::int64_t start = floor_to(first_recv_ns, bar_ns) + bar_ns;
  const std::int64_t end = floor_to(last_recv_ns - settle.count() * ns_per_s, bar_ns);
  if (end <= start) {
    return std::nullopt;
  }
  return complete_range{start, end};
}

}  // namespace dantes
