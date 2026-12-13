#include "dantes/engine.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <optional>
#include <utility>

#include "dantes/wide_math.hpp"

namespace dantes {

namespace {

// Fixed notation, 10 decimals, locale independent.
std::string f8(double v) {
  std::array<char, 400> buf{};
  const auto res =
      std::to_chars(buf.data(), buf.data() + buf.size(), v, std::chars_format::fixed, 10);
  return {buf.data(), res.ptr};
}

}  // namespace

std::string dump_text(const RunResult& r) {
  std::string out = "trades " + std::to_string(r.trades.size()) + "\n";
  for (const FillEvent& t : r.trades) {
    out += "T " + std::to_string(t.ts_ns) + (t.dir == side::buy ? " buy " : " sell ") +
           format_fixed(t.qty) + " " + format_fixed(t.price) + " " + format_fixed(t.fee) + "\n";
  }
  out += "equity " + std::to_string(r.equity_curve.size()) + "\n";
  for (const EquityPoint& e : r.equity_curve) {
    out += "E " + std::to_string(e.ts_open_ns) + " " + format_fixed(e.cash) + " " +
           format_fixed(e.position) + " " + format_fixed(e.equity) + "\n";
  }
  const Metrics& m = r.metrics;
  out += "total_return " + f8(m.total_return) + "\n";
  out += "cagr " + f8(m.cagr) + "\n";
  out += "volatility " + f8(m.volatility) + "\n";
  out += "sharpe " + f8(m.sharpe) + "\n";
  out += "max_drawdown " + f8(m.max_drawdown) + "\n";
  out += "max_drawdown_bars " + std::to_string(m.max_drawdown_bars) + "\n";
  out += "trades " + std::to_string(m.trades) + "\n";
  out += "win_rate " + f8(m.win_rate) + "\n";
  out += "exposure " + f8(m.exposure) + "\n";
  out += "turnover " + f8(m.turnover) + "\n";
  return out;
}

namespace engine {

Result<RunResult> run(BarSource& source, Strategy& strategy, const CostModel& costs,
                      fixed initial_cash) {
  using result_t = Result<RunResult>;
  if (initial_cash <= 0) {
    return result_t::fail(Error{ErrorCode::invalid_argument, "initial_cash must be positive"});
  }

  Broker broker(costs);
  Portfolio portfolio(initial_cash, costs.allow_short);
  RunResult result;
  std::vector<Bar> history;
  std::optional<TargetPosition> pending;  // decided on the previous bar, fills at this open
  TargetPosition applied = 0.0;           // the last target the engine acted on

  for (;;) {
    auto next = source.next();
    if (!next) return result_t::fail(std::move(next.error()));
    const std::optional<BarEvent>& event = next.value();
    if (!event) break;
    const Bar& bar = event->bar;
    history.push_back(bar);

    if (pending.has_value()) {
      const TargetPosition target = pending.value();
      if (target != applied) {
        if (const auto fill = broker.fill(bar, target, portfolio)) {
          if (auto ok = portfolio.apply_fill(fill.value()); !ok) {
            return result_t::fail(std::move(ok.error()));
          }
          result.trades.push_back(fill.value());
        }
        applied = target;
      }
      pending.reset();
    }

    result.equity_curve.push_back(EquityPoint{bar.ts_open_ns, portfolio.cash(),
                                              portfolio.position().qty,
                                              portfolio.equity_at(bar.close)});

    const StrategyContext ctx{std::span<const Bar>(history), portfolio.position()};
    const std::optional<TargetPosition> decision = strategy.on_bar(ctx);
    if (decision.has_value()) {
      const TargetPosition target = decision.value();
      if (!std::isfinite(target) || target < -1.0 || target > 1.0) {
        return result_t::fail(
            Error{ErrorCode::invalid_argument,
                  "strategy target outside [-1, 1] at bar " + std::to_string(event->index)});
      }
      pending = target;
    }
  }

  result.metrics = compute_metrics(result.equity_curve, result.trades, portfolio.round_trip_pnl(),
                                   source.bar().count());
  return result_t::ok(std::move(result));
}

}  // namespace engine

}  // namespace dantes
