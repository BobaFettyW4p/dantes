#include <cmath>
#include <cstddef>
#include <string>

#include "dantes/wide_math.hpp"
#include "strategies/strategies.hpp"

namespace dantes {

namespace {

class mean_reversion final : public Strategy {
 public:
  mean_reversion(std::size_t window, double entry_z, double exit_z, bool allow_short)
      : window_(window), entry_z_(entry_z), exit_z_(exit_z), allow_short_(allow_short) {}

  // z = (close - SMA(window)) / stdev(window), population stdev, over the last `window` closes
  // including the current one. Long when z < -entry_z, flat when z > -exit_z. With allow_short,
  // short (-1) when z > entry_z and flat when z < exit_z. Silent until `window` bars exist. A
  // zero-variance window has no z-score, so the position is held.
  std::optional<TargetPosition> on_bar(const StrategyContext& ctx) override {
    const auto h = ctx.history;
    if (h.size() < window_) return std::nullopt;
    int128 sum = 0;
    int128 sum_sq = 0;
    for (std::size_t i = 0; i < window_; ++i) {
      const auto c = static_cast<int128>(h[h.size() - 1 - i].close);
      sum += c;
      sum_sq += c * c;
    }
    const auto n = static_cast<int128>(window_);
    const int128 spread = n * sum_sq - sum * sum;  // n^2 * variance, exact
    if (spread > 0) {
      const auto dev = static_cast<long double>(static_cast<int128>(h.back().close) * n - sum);
      const long double z = dev / sqrtl(static_cast<long double>(spread));
      if (state_ == 0) {
        if (z < -entry_z_) {
          state_ = 1;
        } else if (allow_short_ && z > entry_z_) {
          state_ = -1;
        }
      } else if (state_ > 0) {
        if (z > -exit_z_) state_ = 0;
      } else if (z < exit_z_) {
        state_ = 0;
      }
    }
    return static_cast<double>(state_);
  }

 private:
  std::size_t window_;
  double entry_z_;
  double exit_z_;
  bool allow_short_;
  int state_ = 0;
};

Error bad(const std::string& what) {
  return Error{ErrorCode::invalid_argument, "mean_reversion: " + what};
}

}  // namespace

Result<std::unique_ptr<Strategy>> make_mean_reversion(const Params& params) {
  using result_t = Result<std::unique_ptr<Strategy>>;
  for (const auto& [key, value] : params) {
    if (key != "window" && key != "entry_z" && key != "exit_z" && key != "allow_short") {
      return result_t::fail(bad("unknown parameter '" + key + "'"));
    }
  }
  const auto get = [&params](const char* key, std::optional<double> def) -> std::optional<double> {
    const auto it = params.find(key);
    return it == params.end() ? def : std::optional<double>(it->second);
  };
  const auto window = get("window", std::nullopt);
  const auto entry_z = get("entry_z", std::nullopt);
  const auto exit_z = get("exit_z", std::nullopt);
  // Has a default, so it is never empty; value_or says so in a way clang-tidy can follow.
  const double allow_short = get("allow_short", 0.0).value_or(0.0);
  if (!window) return result_t::fail(bad("missing parameter 'window'"));
  if (!entry_z) return result_t::fail(bad("missing parameter 'entry_z'"));
  if (!exit_z) return result_t::fail(bad("missing parameter 'exit_z'"));
  if (!std::isfinite(*window) || *window != std::floor(*window) || *window < 2.0 || *window > 1e6) {
    return result_t::fail(bad("'window' must be an integer in [2, 1e6]"));
  }
  if (!std::isfinite(*entry_z) || *entry_z <= 0.0) {
    return result_t::fail(bad("'entry_z' must be finite and > 0"));
  }
  if (!std::isfinite(*exit_z) || *exit_z < 0.0 || *exit_z >= *entry_z) {
    return result_t::fail(bad("'exit_z' must be finite, >= 0 and < entry_z"));
  }
  if (allow_short != 0.0 && allow_short != 1.0) {
    return result_t::fail(bad("'allow_short' must be 0 or 1"));
  }
  return result_t::ok(std::make_unique<mean_reversion>(static_cast<std::size_t>(*window), *entry_z,
                                                       *exit_z, allow_short == 1.0));
}

}  // namespace dantes
