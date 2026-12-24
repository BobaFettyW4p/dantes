#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "cratchet/coinbase/messages.hpp"
#include "cratchet/order_book.hpp"

namespace dantes {

// When can the reconstructed order book of one product be trusted? See docs/book-health.md.
enum class unhealthy_reason : std::uint8_t { no_snapshot, crossed, top_of_book_mismatch };

[[nodiscard]] std::string_view to_string(unhealthy_reason reason) noexcept;

// A stretch of capture time [start_ns, end_ns) (recv_ns) in which the book is not trusted.
struct unhealthy_window {
  std::int64_t start_ns = 0;
  std::int64_t end_ns = 0;
  unhealthy_reason reason = unhealthy_reason::no_snapshot;  // what opened the window
};

struct book_health_counters {
  std::uint64_t tickers_checked = 0;    // tickers compared with the book (a side present in both)
  std::uint64_t tickers_disagreed = 0;  // of those, the top of book differed (even within skew)
  std::uint64_t snapshots = 0;
  std::uint64_t l2updates = 0;
  std::uint64_t rejected_changes = 0;  // the order book's counters
  std::uint64_t absent_removals = 0;
};

inline constexpr std::int64_t default_book_skew_ns = 250'000'000;

// Tracks the health of one product's book. Pure: no clock, no I/O. Feed it the messages of that
// product in recv_ns order (an earlier recv_ns than the previous one is treated as equal to it).
//
// Unhealthy from the first message until the first snapshot; from the moment the book is crossed
// or its top of book has disagreed with `ticker` for longer than `skew`. A window ends only at
// the next snapshot: the book then agrees with the exchange by construction, whereas agreement
// resuming proves nothing about levels deeper in the book.
class book_health {
 public:
  // tick_size: the product's price tick (throws std::invalid_argument unless finite and > 0).
  explicit book_health(double tick_size, std::int64_t skew_ns = default_book_skew_ns);

  void on_snapshot(std::int64_t recv_ns, const cratchet::coinbase::snapshot& snap);
  void on_l2update(std::int64_t recv_ns, const cratchet::coinbase::l2update& update);
  void on_ticker(std::int64_t recv_ns, const cratchet::coinbase::ticker& tick);
  // Dispatches snapshot, l2update and ticker; any other message only advances the clock.
  void on_message(std::int64_t recv_ns, const cratchet::coinbase::message& message);

  [[nodiscard]] bool healthy() const noexcept { return seen_ && !open_; }
  [[nodiscard]] const cratchet::order_book& book() const noexcept { return book_; }

  // The windows so far, in order. A window still open ends at the last recv_ns seen; empty
  // windows are left out.
  [[nodiscard]] std::vector<unhealthy_window> windows() const;
  [[nodiscard]] book_health_counters counters() const;
  // Time between the first and the last message, and the unhealthy part of it.
  [[nodiscard]] std::int64_t observed_ns() const noexcept;
  [[nodiscard]] std::int64_t unhealthy_ns() const;
  // 1 - unhealthy/observed; 0 if no time was observed.
  [[nodiscard]] double healthy_fraction() const;

 private:
  struct top {
    std::optional<std::int64_t> bid_ticks;
    std::optional<std::int64_t> ask_ticks;
  };

  std::int64_t advance(std::int64_t recv_ns);
  void open(std::int64_t start_ns, unhealthy_reason reason);
  void close(std::int64_t end_ns);
  [[nodiscard]] std::optional<std::int64_t> to_ticks(double price) const;
  // Compares the book's top with `ticker`; nullopt if no side can be compared.
  [[nodiscard]] std::optional<bool> top_agrees(const top& ticker) const;

  cratchet::order_book book_;
  std::int64_t skew_ns_;
  bool seen_ = false;  // any message yet
  bool have_snapshot_ = false;
  std::int64_t first_ns_ = 0;
  std::int64_t last_ns_ = 0;
  bool open_ = false;
  unhealthy_window current_;
  std::vector<unhealthy_window> closed_;
  std::optional<top> last_ticker_;
  std::optional<std::int64_t> mismatch_since_ns_;  // first ticker of the current disagreement
  book_health_counters counters_;
};

}  // namespace dantes
