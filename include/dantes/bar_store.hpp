#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>

#include "dantes/bar.hpp"
#include "dantes/error.hpp"

namespace dantes {

// The names below are the D2 hand-off contract (CamelCase, per the task card), so they are exempt
// from the snake_case rule in .clang-tidy.
// NOLINTBEGIN(readability-identifier-naming)

// Forward iteration over [start, end), ordered by ts_open_ns.
class BarReader {
 public:
  BarReader() = default;
  BarReader(const BarReader&) = delete;
  BarReader& operator=(const BarReader&) = delete;
  BarReader(BarReader&&) = delete;
  BarReader& operator=(BarReader&&) = delete;
  virtual ~BarReader() = default;
  // The returned span stays valid until the reader is destroyed.
  // Returns an empty span at the end.
  virtual std::span<const Bar> next_chunk() = 0;
};

class BarStore {
 public:
  BarStore() = default;
  BarStore(const BarStore&) = delete;
  BarStore& operator=(const BarStore&) = delete;
  BarStore(BarStore&&) = delete;
  BarStore& operator=(BarStore&&) = delete;
  virtual ~BarStore() = default;
  // Missing data is not an error: gaps are simply absent bars. A corrupt or mismatching
  // backing file is reported here, up front, never from the reader.
  virtual Result<std::unique_ptr<BarReader>> read(const BarKey& key, std::int64_t start_ns,
                                                  std::int64_t end_ns) = 0;
  // Idempotent upsert by ts_open_ns; input need not be sorted. Within the input, the last bar
  // with a given timestamp wins. Bars must be aligned to the bar size.
  virtual Result<void> write(const BarKey& key, std::span<const Bar> bars) = 0;
};

// Fixed-width binary backend, layout in docs/bar-format.md.
std::unique_ptr<BarStore> make_binary_bar_store(std::filesystem::path root);

// NOLINTEND(readability-identifier-naming)

}  // namespace dantes
