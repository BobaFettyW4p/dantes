#pragma once

#include <optional>

#include "dantes/bar.hpp"
#include "dantes/event.hpp"
#include "dantes/portfolio.hpp"

namespace dantes {

// NOLINTBEGIN(readability-identifier-naming)  // contract names

struct CostModel {
  double fees_bps = 0.0;      // fee = fees_bps / 1e4 * notional
  double slippage_bps = 0.0;  // fill = open * (1 +/- slippage_bps / 1e4), against the trader
  bool allow_short = false;   // targets below 0 are clamped to 0 unless set
};

// A fraction of equity in [-1, 1]; 0 is flat.
using TargetPosition = double;

// The fill model. A target decided on bar t is executed at the open of bar t+1:
//  - The target quantity is target * equity / open, where equity is cash + qty * open, rounded
//    toward zero to 1e-8.
//  - The fill price is open moved by slippage against the trader; the fee is charged on the
//    filled notional. Both are rounded half away from zero.
//  - Fills are complete, never partial, except that a buy which would leave cash negative while
//    long is reduced to the largest quantity that fits (so 100% long never borrows to pay for
//    slippage and fees). Covering a short is never reduced.
class Broker {
 public:
  explicit Broker(CostModel costs) : costs_(costs) {}

  // The fill that moves the portfolio to `target` at `bar`'s open; nullopt if nothing to trade.
  [[nodiscard]] std::optional<FillEvent> fill(const Bar& bar, TargetPosition target,
                                              const Portfolio& portfolio) const;
  [[nodiscard]] const CostModel& costs() const noexcept { return costs_; }

 private:
  CostModel costs_;
};

// NOLINTEND(readability-identifier-naming)

}  // namespace dantes
