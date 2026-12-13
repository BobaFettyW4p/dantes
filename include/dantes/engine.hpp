#pragma once

#include <string>
#include <vector>

#include "dantes/broker.hpp"
#include "dantes/data_source.hpp"
#include "dantes/error.hpp"
#include "dantes/event.hpp"
#include "dantes/metrics.hpp"
#include "dantes/strategy.hpp"

namespace dantes {

// NOLINTBEGIN(readability-identifier-naming)  // contract names

struct RunResult {
  std::vector<FillEvent> trades;          // every fill, in order
  std::vector<EquityPoint> equity_curve;  // one point per bar
  Metrics metrics;
};

// Stable, locale-independent text rendering of a RunResult (one line per record, fixed float
// formatting). Meant for determinism tests; the JSON writer lives in dantes-bt.
[[nodiscard]] std::string dump_text(const RunResult& result);

namespace engine {

// Event loop. For each bar t: fill the target decided on bar t-1 at bar t's open, mark equity at
// t's close, then call the strategy with bars [0..t]. A target decided on the last bar is never
// filled. Never reads the clock. Errors: bad input (initial_cash <= 0, target not finite or
// outside [-1, 1]) is invalid_argument; a BarSource failure is passed through.
[[nodiscard]] Result<RunResult> run(BarSource& source, Strategy& strategy, const CostModel& costs,
                                    fixed initial_cash);

}  // namespace engine

// NOLINTEND(readability-identifier-naming)

}  // namespace dantes
