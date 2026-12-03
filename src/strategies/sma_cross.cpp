#include <cmath>
#include <cstddef>
#include <string>

#include "dantes/wide_math.hpp"
#include "strategies/strategies.hpp"

namespace dantes {

namespace {

class sma_cross final : public Strategy {
 public:
  sma_cross(std::size_t fast, std::size_t slow) : fast_(fast), slow_(slow) {}

  // Target 1 when SMA(fast) > SMA(slow) of the closes, else 0. Silent until `slow` bars exist.
  // Compares sum_fast * slow with sum_slow * fast in 128 bits, so ties are exact.
  std::optional<TargetPosition> on_bar(const StrategyContext& ctx) override {
    const auto h = ctx.history;
    if (h.size() < slow_) return std::nullopt;
    int128 sum_fast = 0;
    int128 sum_slow = 0;
    for (std::size_t i = 0; i < slow_; ++i) {
      const fixed close = h[h.size() - 1 - i].close;
      sum_slow += close;
      if (i < fast_) sum_fast += close;
    }
    const bool long_signal =
        sum_fast * static_cast<int128>(slow_) > sum_slow * static_cast<int128>(fast_);
    return long_signal ? 1.0 : 0.0;
  }

 private:
  std::size_t fast_;
  std::size_t slow_;
};

Result<std::size_t> int_param(const Params& params, const std::string& key) {
  const auto it = params.find(key);
  if (it == params.end()) {
    return Result<std::size_t>::fail(
        Error{ErrorCode::invalid_argument, "sma_cross: missing parameter '" + key + "'"});
  }
  const double v = it->second;
  if (!std::isfinite(v) || v != std::floor(v) || v < 1.0 || v > 1e6) {
    return Result<std::size_t>::fail(Error{
        ErrorCode::invalid_argument, "sma_cross: '" + key + "' must be an integer in [1, 1e6]"});
  }
  return Result<std::size_t>::ok(static_cast<std::size_t>(v));
}

}  // namespace

Result<std::unique_ptr<Strategy>> make_sma_cross(const Params& params) {
  using result_t = Result<std::unique_ptr<Strategy>>;
  for (const auto& [key, value] : params) {
    if (key != "fast" && key != "slow") {
      return result_t::fail(
          Error{ErrorCode::invalid_argument, "sma_cross: unknown parameter '" + key + "'"});
    }
  }
  auto fast = int_param(params, "fast");
  if (!fast) return result_t::fail(std::move(fast.error()));
  auto slow = int_param(params, "slow");
  if (!slow) return result_t::fail(std::move(slow.error()));
  if (fast.value() >= slow.value()) {
    return result_t::fail(
        Error{ErrorCode::invalid_argument, "sma_cross: fast must be less than slow"});
  }
  return result_t::ok(std::make_unique<sma_cross>(fast.value(), slow.value()));
}

}  // namespace dantes
