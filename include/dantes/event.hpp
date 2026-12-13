#pragma once

#include <cstddef>
#include <cstdint>

#include "dantes/bar.hpp"
#include "dantes/fixed.hpp"

namespace dantes {

// Engine event types follow the task-card names (CamelCase), exempt from the snake_case rule.
// NOLINTBEGIN(readability-identifier-naming)

// One bar delivered by a BarSource. `index` counts from 0.
struct BarEvent {
  Bar bar;
  std::size_t index;
};

enum class side : std::uint8_t { buy, sell };

// A complete fill (no partials). qty is always positive; side gives the direction.
struct FillEvent {
  std::int64_t ts_ns;  // open time of the bar whose open price was used
  side dir;
  fixed qty;
  fixed price;  // after slippage
  fixed fee;
};

// NOLINTEND(readability-identifier-naming)

}  // namespace dantes
