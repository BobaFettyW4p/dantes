#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include "dantes/bar.hpp"
#include "dantes/fixed.hpp"

namespace dantes {

// One executed trade from the Coinbase `matches` channel.
struct trade {
  std::int64_t time_ns;   // trade time (match.time), not the receive time
  std::int64_t trade_id;  // strictly increasing per product
  fixed price;
  fixed size;  // base currency
};

struct build_stats {
  std::size_t trades = 0;      // distinct trades added
  std::size_t duplicates = 0;  // trades dropped because their trade_id was already seen
};

// Trades missing from a stream: Coinbase trade ids are consecutive per product, so a jump from
// one seen id to the next means frames were dropped (a disconnect, a restart, a slow consumer).
struct trade_gap {
  std::int64_t first_missing_id;
  std::int64_t last_missing_id;
  std::int64_t prev_time_ns;  // trade time of the last trade seen before the gap
  std::int64_t next_time_ns;  // trade time of the first trade seen after it
  // The missing trades happened between those two times, so they can change any bar from
  // the one containing prev_time_ns to the one containing next_time_ns.
  [[nodiscard]] std::int64_t missing() const noexcept {
    return last_missing_id - first_missing_id + 1;
  }
};

// Builds fixed-size bars from a stream of trades, the way Coinbase builds its REST candles:
//   - a trade belongs to the bar whose [open, open + bar) interval contains its trade time;
//   - open is the first trade of the bar by trade_id and close is the last (arrival order does
//     not matter, so out-of-order frames are fine);
//   - high and low are the extreme prices, volume is the sum of sizes;
//   - a trade_id seen before is dropped (reconnects replay frames);
//   - intervals without trades produce no bar.
// Pure: no clock, no I/O. Use one builder per product.
class bar_builder {
 public:
  // `bar` must be positive (std::invalid_argument otherwise).
  explicit bar_builder(std::chrono::seconds bar);

  void add(const trade& t);

  // All bars so far, ordered by ts_open_ns.
  [[nodiscard]] std::vector<Bar> bars() const;
  [[nodiscard]] const build_stats& stats() const noexcept { return stats_; }

  // Gaps between the trade ids seen so far, ordered by id. Trades missing before the first or
  // after the last id seen cannot be detected.
  [[nodiscard]] std::vector<trade_gap> gaps() const;

  // Number of runs of consecutive trade ids held (1 + the number of gaps); what dedup and gap
  // detection cost in memory.
  [[nodiscard]] std::size_t tracked_id_runs() const noexcept { return id_runs_.size(); }

 private:
  // Records a trade id; false if it was already seen.
  bool note_id(std::int64_t id, std::int64_t time_ns);

  struct bucket {
    std::int64_t first_id;
    std::int64_t last_id;
    fixed open, high, low, close, volume;
  };
  std::int64_t bar_ns_;
  std::map<std::int64_t, bucket> buckets_;  // by ts_open_ns
  // The trade ids seen so far as runs of consecutive ids, keyed by the first id of the run. Ids
  // are consecutive on a healthy feed, so this stays tiny: one run per gap, not one entry per
  // trade. Each run keeps the trade times of its first and last id, for gap reporting.
  struct id_run {
    std::int64_t last_id;
    std::int64_t first_time_ns;
    std::int64_t last_time_ns;
  };
  std::map<std::int64_t, id_run> id_runs_;
  build_stats stats_;
};

// Convenience wrapper: all of `trades` through a fresh builder.
[[nodiscard]] std::vector<Bar> build_bars(std::span<const trade> trades, std::chrono::seconds bar,
                                          build_stats* stats = nullptr);

// Bars of [start_ns, end_ns) that are safe to compare against an independent source.
struct complete_range {
  std::int64_t start_ns;
  std::int64_t end_ns;
};

// A capture that started at `first_recv_ns` and stopped at `last_recv_ns` (receive times) saw
// every trade only for bars strictly after the one it started in, and only for bars that ended
// at least `settle` before it stopped (trades arrive a little after their trade time). Bars
// outside this range are partial. nullopt if no bar is complete.
[[nodiscard]] std::optional<complete_range> capture_complete_range(
    std::int64_t first_recv_ns, std::int64_t last_recv_ns, std::chrono::seconds bar,
    std::chrono::seconds settle = std::chrono::seconds(5));

}  // namespace dantes
