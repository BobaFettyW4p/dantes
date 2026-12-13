#include "dantes/portfolio.hpp"

#include <algorithm>
#include <cstdlib>

#include "dantes/wide_math.hpp"

namespace dantes {

Portfolio::Portfolio(fixed initial_cash, bool allow_short)
    : cash_(initial_cash), allow_short_(allow_short) {}

fixed Portfolio::equity_at(fixed price) const noexcept {
  return cash_ + mul_fixed(pos_.qty, price);
}

Result<void> Portfolio::apply_fill(const FillEvent& fill) {
  const fixed delta = fill.dir == side::buy ? fill.qty : -fill.qty;
  const fixed new_qty = pos_.qty + delta;
  if (new_qty < 0 && !allow_short_) {
    return Result<void>::fail(
        Error{ErrorCode::invalid_argument, "fill would open a short but allow_short is false"});
  }

  const fixed notional = mul_fixed(fill.qty, fill.price);
  cash_ += (fill.dir == side::buy ? -notional : notional) - fill.fee;
  cycle_fees_ += fill.fee;

  const fixed old_abs = std::abs(pos_.qty);
  const bool increasing = pos_.qty == 0 || (pos_.qty > 0) == (delta > 0);
  if (increasing) {
    const long double total =
        static_cast<long double>(old_abs) * static_cast<long double>(pos_.avg_price) +
        static_cast<long double>(fill.qty) * static_cast<long double>(fill.price);
    pos_.avg_price = round_to_fixed(total / static_cast<long double>(old_abs + fill.qty));
  } else {
    const fixed closed = std::min(fill.qty, old_abs);
    const fixed pnl = mul_fixed(closed, fill.price - pos_.avg_price);
    cycle_realized_ += pos_.qty > 0 ? pnl : -pnl;
    if (fill.qty >= old_abs) {
      round_trips_.push_back(cycle_realized_ - cycle_fees_);
      cycle_realized_ = 0;
      cycle_fees_ = 0;
      pos_.avg_price = fill.qty > old_abs ? fill.price : 0;
    }
  }
  pos_.qty = new_qty;
  return Result<void>::ok({});
}

}  // namespace dantes
