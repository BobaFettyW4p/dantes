#pragma once

#include <vector>

#include "dantes/error.hpp"
#include "dantes/event.hpp"
#include "dantes/fixed.hpp"

namespace dantes {

// NOLINTBEGIN(readability-identifier-naming)  // contract names

struct Position {
  fixed qty = 0;        // signed; negative is short
  fixed avg_price = 0;  // volume-weighted entry price, 0 when flat
};

// Tracks cash and one position. All stored values are `fixed`; products are computed exactly in
// 128 bits and rounded half away from zero (see wide_math.hpp). Weighted averages use long double
// and are rounded the same way.
//
// A "round trip" starts when the position leaves zero and ends when it returns to zero or flips
// sign. Its P&L is realized price P&L minus the fees of every fill in it. When a fill flips the
// position, its whole fee is charged to the round trip it closes.
class Portfolio {
 public:
  Portfolio(fixed initial_cash, bool allow_short);

  // Fails with invalid_argument (state unchanged) if the fill would go short while shorting is
  // disallowed.
  [[nodiscard]] Result<void> apply_fill(const FillEvent& fill);

  [[nodiscard]] fixed cash() const noexcept { return cash_; }
  [[nodiscard]] const Position& position() const noexcept { return pos_; }
  // cash + qty * price
  [[nodiscard]] fixed equity_at(fixed price) const noexcept;
  [[nodiscard]] bool allow_short() const noexcept { return allow_short_; }
  // Net P&L of each completed round trip, in order.
  [[nodiscard]] const std::vector<fixed>& round_trip_pnl() const noexcept { return round_trips_; }

 private:
  fixed cash_;
  bool allow_short_;
  Position pos_;
  fixed cycle_realized_ = 0;
  fixed cycle_fees_ = 0;
  std::vector<fixed> round_trips_;
};

// NOLINTEND(readability-identifier-naming)

}  // namespace dantes
