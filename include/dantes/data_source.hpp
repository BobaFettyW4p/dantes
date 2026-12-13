#pragma once

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>

#include "dantes/bar_store.hpp"
#include "dantes/error.hpp"
#include "dantes/event.hpp"

namespace dantes {

// NOLINTBEGIN(readability-identifier-naming)  // contract names

// Adapts a BarReader (chunks) into a stream of single bars and checks that ts_open_ns is
// strictly increasing. A violation is reported as ErrorCode::corrupt.
class BarSource {
 public:
  BarSource(std::unique_ptr<BarReader> reader, std::chrono::seconds bar);

  // nullopt at the end of the data.
  [[nodiscard]] Result<std::optional<BarEvent>> next();
  [[nodiscard]] std::chrono::seconds bar() const noexcept { return bar_; }

 private:
  std::unique_ptr<BarReader> reader_;
  std::chrono::seconds bar_;
  std::span<const Bar> chunk_;
  std::size_t offset_ = 0;
  std::size_t index_ = 0;
  std::optional<std::int64_t> last_ts_;
  bool done_ = false;
};

// NOLINTEND(readability-identifier-naming)

}  // namespace dantes
