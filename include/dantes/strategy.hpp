#pragma once

#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "dantes/bar.hpp"
#include "dantes/broker.hpp"
#include "dantes/error.hpp"
#include "dantes/portfolio.hpp"

namespace dantes {

// NOLINTBEGIN(readability-identifier-naming)  // contract names

// Strategy parameters: name to number (the CLI parses these from JSON). Ordered, so iteration is
// deterministic.
using Params = std::map<std::string, double>;

struct StrategyContext {
  std::span<const Bar> history;  // bars [0..t] inclusive, never beyond
  Position pos;                  // position after any fill at bar t's open
};

class Strategy {
 public:
  Strategy() = default;
  Strategy(const Strategy&) = delete;
  Strategy& operator=(const Strategy&) = delete;
  Strategy(Strategy&&) = delete;
  Strategy& operator=(Strategy&&) = delete;
  virtual ~Strategy() = default;
  // Called once per bar, after bar t closes. Return a new target position (executed at the open
  // of bar t+1), or nullopt for "no signal". A target equal to the previous one is a no-op: the
  // engine does not rebalance for price drift.
  virtual std::optional<TargetPosition> on_bar(const StrategyContext& ctx) = 0;
};

// The strategy registry. Fails with invalid_argument for an unknown name or bad parameters
// (strategies validate their own). New strategies are added to the table in strategy.cpp.
[[nodiscard]] Result<std::unique_ptr<Strategy>> make_strategy(std::string_view name,
                                                              const Params& params);

// NOLINTEND(readability-identifier-naming)

}  // namespace dantes
