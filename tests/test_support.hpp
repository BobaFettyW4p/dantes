#pragma once

#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "dantes/bar_store.hpp"
#include "dantes/data_source.hpp"
#include "dantes/strategy.hpp"

namespace dantes::testing {

// A fresh directory under the system temp dir, removed on destruction.
class temp_dir {
 public:
  explicit temp_dir(const std::string& prefix = "dantes_test") {
    std::string tmpl = (std::filesystem::temp_directory_path() / (prefix + "_XXXXXX")).string();
    if (::mkdtemp(tmpl.data()) == nullptr) throw std::runtime_error("mkdtemp failed");
    path_ = tmpl;
  }
  temp_dir(const temp_dir&) = delete;
  temp_dir& operator=(const temp_dir&) = delete;
  temp_dir(temp_dir&&) = delete;
  temp_dir& operator=(temp_dir&&) = delete;
  ~temp_dir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }
  [[nodiscard]] const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

constexpr std::int64_t min_ns = 60LL * 1'000'000'000;

// Unwraps an optional that a test has already asserted on; clang-tidy cannot see through gtest's
// ASSERT_* macros, so it would flag every access.
template <typename T>
const T& req(const std::optional<T>& o) {
  if (!o.has_value()) throw std::logic_error("empty optional in test");
  return o.value();
}

inline fixed fx(std::int64_t whole) { return whole * kFixedOne; }

inline Bar make_bar(std::int64_t ts, fixed open, fixed close) {
  return Bar{ts, open, std::max(open, close), std::min(open, close), close, fx(1)};
}

// Serves a vector in chunks of `chunk` bars.
class vector_reader final : public BarReader {
 public:
  explicit vector_reader(std::vector<Bar> bars, std::size_t chunk = 4)
      : bars_(std::move(bars)), chunk_(chunk) {}
  std::span<const Bar> next_chunk() override {
    const std::size_t n = std::min(chunk_, bars_.size() - pos_);
    pos_ += n;
    return {bars_.data() + pos_ - n, n};
  }

 private:
  std::vector<Bar> bars_;
  std::size_t chunk_;
  std::size_t pos_ = 0;
};

inline BarSource make_source(std::vector<Bar> bars, std::size_t chunk = 4) {
  return {std::make_unique<vector_reader>(std::move(bars), chunk), std::chrono::seconds(60)};
}

// Bars on a 60 s grid with the given closes; open = previous close (first open = first close).
inline std::vector<Bar> bars_from_closes(const std::vector<std::int64_t>& closes) {
  std::vector<Bar> out;
  fixed prev = closes.empty() ? 0 : fx(closes[0]);
  std::int64_t ts = 1'700'000'000LL * 1'000'000'000 / min_ns * min_ns;
  for (const std::int64_t c : closes) {
    out.push_back(make_bar(ts, prev, fx(c)));
    prev = fx(c);
    ts += min_ns;
  }
  return out;
}

// Wraps a strategy: records every decision and checks what the engine shows it. `expected` is
// the full bar list the engine is fed; on call k the history must be exactly bars [0..k].
class recording_strategy final : public Strategy {
 public:
  recording_strategy(Strategy& inner, std::vector<Bar> expected)
      : inner_(inner), expected_(std::move(expected)) {}
  std::optional<TargetPosition> on_bar(const StrategyContext& ctx) override {
    const std::size_t k = decisions.size();
    if (ctx.history.size() != k + 1 || k >= expected_.size() ||
        !std::equal(ctx.history.begin(), ctx.history.end(), expected_.begin())) {
      history_ok = false;
    }
    for (const Bar& b : ctx.history) {
      if (k < expected_.size() && b.ts_open_ns > expected_[k].ts_open_ns) history_ok = false;
    }
    auto d = inner_.on_bar(ctx);
    decisions.push_back(d);
    return d;
  }
  std::vector<std::optional<TargetPosition>> decisions;
  bool history_ok = true;

 private:
  Strategy& inner_;
  std::vector<Bar> expected_;
};

}  // namespace dantes::testing
