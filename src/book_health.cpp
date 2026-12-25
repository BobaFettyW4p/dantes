#include "dantes/book_health.hpp"

#include <algorithm>
#include <cmath>
#include <variant>

namespace dantes {

namespace {

constexpr double max_ticks = 9.0e15;  // below 2^53: llround stays exact

}  // namespace

std::string_view to_string(unhealthy_reason reason) noexcept {
  switch (reason) {
    case unhealthy_reason::no_snapshot:
      return "no_snapshot";
    case unhealthy_reason::crossed:
      return "crossed";
    case unhealthy_reason::top_of_book_mismatch:
      return "top_of_book_mismatch";
  }
  return "unknown";
}

book_health::book_health(double tick_size, std::int64_t skew_ns)
    : book_(tick_size), skew_ns_(skew_ns) {}

std::int64_t book_health::advance(std::int64_t recv_ns) {
  if (!seen_) {
    seen_ = true;
    first_ns_ = recv_ns;
    last_ns_ = recv_ns;
    open(recv_ns, unhealthy_reason::no_snapshot);
  }
  last_ns_ = std::max(last_ns_, recv_ns);
  return last_ns_;
}

void book_health::open(std::int64_t start_ns, unhealthy_reason reason) {
  open_ = true;
  current_ = unhealthy_window{start_ns, start_ns, reason};
}

void book_health::close(std::int64_t end_ns) {
  if (!open_) {
    return;
  }
  open_ = false;
  current_.end_ns = end_ns;
  if (current_.end_ns > current_.start_ns) {
    closed_.push_back(current_);
  }
}

std::optional<std::int64_t> book_health::to_ticks(double price) const {
  const double ticks = price / book_.tick_size();
  if (!std::isfinite(ticks) || ticks < 0 || ticks > max_ticks) {
    return std::nullopt;
  }
  return std::llround(ticks);
}

std::optional<bool> book_health::top_agrees(const top& ticker) const {
  const auto bid = book_.best_bid();
  const auto ask = book_.best_ask();
  bool compared = false;
  bool agrees = true;
  if (ticker.bid_ticks && bid) {
    compared = true;
    agrees = agrees && bid->price_ticks == *ticker.bid_ticks;
  }
  if (ticker.ask_ticks && ask) {
    compared = true;
    agrees = agrees && ask->price_ticks == *ticker.ask_ticks;
  }
  if (!compared) {
    return std::nullopt;
  }
  return agrees;
}

void book_health::on_snapshot(std::int64_t recv_ns, const cratchet::coinbase::snapshot& snap) {
  const std::int64_t now = advance(recv_ns);
  close(now);
  book_.apply(snap);
  have_snapshot_ = true;
  ++counters_.snapshots;
  last_ticker_.reset();
  mismatch_since_ns_.reset();
  if (book_.is_crossed()) {
    open(now, unhealthy_reason::crossed);
  }
}

void book_health::on_l2update(std::int64_t recv_ns, const cratchet::coinbase::l2update& update) {
  const std::int64_t now = advance(recv_ns);
  if (!have_snapshot_) {
    return;  // nothing to apply an update to; the snapshot will replace the book anyway
  }
  ++counters_.l2updates;
  book_.apply(update);
  if (!open_ && book_.is_crossed()) {
    open(now, unhealthy_reason::crossed);
    return;
  }
  // The book may just have caught up with a ticker that was ahead of it.
  if (mismatch_since_ns_ && last_ticker_ && top_agrees(*last_ticker_).value_or(false)) {
    mismatch_since_ns_.reset();
  }
}

void book_health::on_ticker(std::int64_t recv_ns, const cratchet::coinbase::ticker& tick) {
  const std::int64_t now = advance(recv_ns);
  if (!have_snapshot_) {
    return;
  }
  top t;
  if (tick.best_bid) {
    t.bid_ticks = to_ticks(*tick.best_bid);
  }
  if (tick.best_ask) {
    t.ask_ticks = to_ticks(*tick.best_ask);
  }
  last_ticker_ = t;
  const auto agrees = top_agrees(t);
  if (!agrees) {
    return;  // a missing field is not a disagreement
  }
  ++counters_.tickers_checked;
  if (*agrees) {
    mismatch_since_ns_.reset();
    return;
  }
  ++counters_.tickers_disagreed;
  if (!mismatch_since_ns_) {
    mismatch_since_ns_ = now;
  }
  if (!open_ && now - *mismatch_since_ns_ > skew_ns_) {
    open(*mismatch_since_ns_, unhealthy_reason::top_of_book_mismatch);
  }
}

void book_health::on_message(std::int64_t recv_ns, const cratchet::coinbase::message& message) {
  namespace cb = cratchet::coinbase;
  if (const auto* snap = std::get_if<cb::snapshot>(&message)) {
    on_snapshot(recv_ns, *snap);
  } else if (const auto* update = std::get_if<cb::l2update>(&message)) {
    on_l2update(recv_ns, *update);
  } else if (const auto* tick = std::get_if<cb::ticker>(&message)) {
    on_ticker(recv_ns, *tick);
  } else {
    advance(recv_ns);
  }
}

std::vector<unhealthy_window> book_health::windows() const {
  std::vector<unhealthy_window> out = closed_;
  if (open_ && last_ns_ > current_.start_ns) {
    unhealthy_window w = current_;
    w.end_ns = last_ns_;
    out.push_back(w);
  }
  return out;
}

book_health_counters book_health::counters() const {
  book_health_counters c = counters_;
  c.rejected_changes = book_.rejected_changes();
  c.absent_removals = book_.absent_removals();
  return c;
}

std::int64_t book_health::observed_ns() const noexcept { return seen_ ? last_ns_ - first_ns_ : 0; }

std::int64_t book_health::unhealthy_ns() const {
  std::int64_t total = 0;
  for (const unhealthy_window& w : windows()) {
    total += w.end_ns - w.start_ns;
  }
  return total;
}

double book_health::healthy_fraction() const {
  const std::int64_t observed = observed_ns();
  if (observed <= 0) {
    return 0.0;
  }
  return 1.0 - static_cast<double>(unhealthy_ns()) / static_cast<double>(observed);
}

}  // namespace dantes
