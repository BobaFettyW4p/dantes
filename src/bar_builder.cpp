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
  if (!note_id(t.trade_id, t.time_ns)) {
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

bool bar_builder::note_id(std::int64_t id, std::int64_t time_ns) {
  auto right = id_runs_.upper_bound(id);  // first run starting after id
  auto left = right == id_runs_.begin() ? id_runs_.end() : std::prev(right);
  if (left != id_runs_.end() && id <= left->second.last_id) {
    return false;  // already inside a run
  }
  const bool joins_left = left != id_runs_.end() && left->second.last_id + 1 == id;
  const bool joins_right = right != id_runs_.end() && right->first == id + 1;
  if (joins_left && joins_right) {
    left->second.last_id = right->second.last_id;
    left->second.last_time_ns = right->second.last_time_ns;
    id_runs_.erase(right);
  } else if (joins_left) {
    left->second.last_id = id;
    left->second.last_time_ns = time_ns;
  } else if (joins_right) {
    const id_run merged{right->second.last_id, time_ns, right->second.last_time_ns};
    id_runs_.erase(right);
    id_runs_.emplace(id, merged);
  } else {
    id_runs_.emplace(id, id_run{id, time_ns, time_ns});
  }
  return true;
}

std::vector<trade_gap> bar_builder::gaps() const {
  std::vector<trade_gap> out;
  for (auto it = id_runs_.begin(); it != id_runs_.end() && std::next(it) != id_runs_.end(); ++it) {
    const auto next = std::next(it);
    out.push_back(trade_gap{it->second.last_id + 1, next->first - 1, it->second.last_time_ns,
                            next->second.first_time_ns});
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
