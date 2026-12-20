#include <cmath>
#include <cstddef>
#include <string>

#include "strategies/strategies.hpp"

namespace dantes {

namespace {

class breakout final : public Strategy {
 public:
  breakout(std::size_t lookback, std::size_t exit_lookback)
      : lookback_(lookback), exit_lookback_(exit_lookback) {}

  // Donchian breakout. Flat to long (target 1) when close > the highest high of the previous
  // `lookback` bars; long to flat when close < the lowest low of the previous `exit_lookback`
  // bars. The current bar is not part of either channel. Silent until both channels have their
  // full history.
  std::optional<TargetPosition> on_bar(const StrategyContext& ctx) override {
    const auto h = ctx.history;
    const std::size_t need = (lookback_ > exit_lookback_ ? lookback_ : exit_lookback_) + 1;
    if (h.size() < need) return std::nullopt;
    const fixed close = h.back().close;
    const std::size_t last = h.size() - 1;  // index of the current bar
    if (!long_) {
      fixed hi = h[last - 1].high;
      for (std::size_t i = 2; i <= lookback_; ++i) hi = std::max(hi, h[last - i].high);
      if (close > hi) long_ = true;
    } else {
      fixed lo = h[last - 1].low;
      for (std::size_t i = 2; i <= exit_lookback_; ++i) lo = std::min(lo, h[last - i].low);
      if (close < lo) long_ = false;
    }
    return long_ ? 1.0 : 0.0;
  }

 private:
  std::size_t lookback_;
  std::size_t exit_lookback_;
  bool long_ = false;
};

Result<std::size_t> int_param(const Params& params, const std::string& key) {
  const auto it = params.find(key);
  if (it == params.end()) {
    return Result<std::size_t>::fail(
        Error{ErrorCode::invalid_argument, "breakout: missing parameter '" + key + "'"});
  }
  const double v = it->second;
  if (!std::isfinite(v) || v != std::floor(v) || v < 1.0 || v > 1e6) {
    return Result<std::size_t>::fail(Error{
        ErrorCode::invalid_argument, "breakout: '" + key + "' must be an integer in [1, 1e6]"});
  }
  return Result<std::size_t>::ok(static_cast<std::size_t>(v));
}

}  // namespace

Result<std::unique_ptr<Strategy>> make_breakout(const Params& params) {
  using result_t = Result<std::unique_ptr<Strategy>>;
  for (const auto& [key, value] : params) {
    if (key != "lookback" && key != "exit_lookback") {
      return result_t::fail(
          Error{ErrorCode::invalid_argument, "breakout: unknown parameter '" + key + "'"});
    }
  }
  auto lookback = int_param(params, "lookback");
  if (!lookback) return result_t::fail(std::move(lookback.error()));
  auto exit_lookback = int_param(params, "exit_lookback");
  if (!exit_lookback) return result_t::fail(std::move(exit_lookback.error()));
  return result_t::ok(std::make_unique<breakout>(lookback.value(), exit_lookback.value()));
}

}  // namespace dantes
