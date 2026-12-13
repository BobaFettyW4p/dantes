#include "dantes/broker.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "dantes/wide_math.hpp"

namespace dantes {

namespace {

constexpr long double bps_scale = 1e4L;

}  // namespace

std::optional<FillEvent> Broker::fill(const Bar& bar, TargetPosition target,
                                      const Portfolio& portfolio) const {
  const fixed open = bar.open;
  if (open <= 0) return std::nullopt;
  const Position& pos = portfolio.position();
  const fixed cash = portfolio.cash();

  const double lo = costs_.allow_short ? -1.0 : 0.0;
  const long double frac = std::clamp(target, lo, 1.0);
  const fixed equity = portfolio.equity_at(open);
  // Target quantity in raw units: frac * equity / open (real units) * 1e8, truncated toward zero.
  const long double target_raw = frac * static_cast<long double>(equity) *
                                 static_cast<long double>(kFixedOne) /
                                 static_cast<long double>(open);
  fixed delta = static_cast<fixed>(std::truncl(target_raw)) - pos.qty;
  if (delta == 0) return std::nullopt;

  const bool buy = delta > 0;
  const long double slip = static_cast<long double>(costs_.slippage_bps) / bps_scale;
  const long double fee_rate = static_cast<long double>(costs_.fees_bps) / bps_scale;
  const fixed price =
      round_to_fixed(static_cast<long double>(open) * (buy ? 1.0L + slip : 1.0L - slip));
  auto notional_of = [&](fixed q) { return mul_fixed(q, price); };
  auto fee_of = [&](fixed q) {
    return round_to_fixed(static_cast<long double>(notional_of(std::abs(q))) * fee_rate);
  };

  if (buy && pos.qty + delta > 0) {
    // Ends long: cash must stay >= 0. Covering an existing short is always allowed in full.
    const fixed cover = pos.qty < 0 ? -pos.qty : 0;
    auto cost_of = [&](fixed q) { return notional_of(q) + fee_of(q); };
    if (cash - cost_of(delta) < 0) {
      const fixed spare = cash - cost_of(cover);
      fixed extra = 0;
      if (spare > 0) {
        extra = static_cast<fixed>(
            std::floorl(static_cast<long double>(spare) * static_cast<long double>(kFixedOne) /
                        (static_cast<long double>(price) * (1.0L + fee_rate))));
      }
      delta = std::min(delta, cover + extra);
      // Rounding of notional and fee can leave us a hair over; step down until it fits.
      while (delta > cover && cash - cost_of(delta) < 0) --delta;
    }
    if (delta == 0) return std::nullopt;
  }

  const fixed qty = std::abs(delta);
  return FillEvent{bar.ts_open_ns, buy ? side::buy : side::sell, qty, price, fee_of(qty)};
}

}  // namespace dantes
