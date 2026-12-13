// Reads one year of 1m bars (525,600 records, 12 month files) and reports the time.
// Usage: bar_store_bench [--max-ms N]   (exit 1 if the median of 5 reads exceeds N ms)
// Meaningful only in the release preset.
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#include "dantes/bar_store.hpp"

int main(int argc, char** argv) {
  using namespace dantes;
  double max_ms = -1;
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::strcmp(argv[i], "--max-ms") == 0) max_ms = std::atof(argv[i + 1]);
  }

  constexpr std::int64_t sec_ns = 1'000'000'000;
  constexpr std::int64_t start_ns = 1'735'689'600LL * sec_ns;  // 2025-01-01T00:00:00Z
  constexpr std::int64_t end_ns = 1'767'225'600LL * sec_ns;    // 2026-01-01T00:00:00Z
  const BarKey key{"BTC-USD", std::chrono::seconds{60}};

  const auto root =
      std::filesystem::temp_directory_path() / ("dantes_bar_bench_" + std::to_string(::getpid()));
  std::filesystem::remove_all(root);
  auto store = make_binary_bar_store(root);

  std::vector<Bar> bars;
  for (std::int64_t t = start_ns; t < end_ns; t += 60 * sec_ns) {
    const fixed p = 2'000'000'000'000 + (t / (60 * sec_ns)) % 1000;
    bars.push_back(Bar{t, p, p + 10, p - 10, p + 1, 123'456'789});
  }
  if (auto w = store->write(key, bars); !w) {
    std::cerr << "write failed: " << w.error().message << "\n";
    return 2;
  }

  std::vector<double> ms;
  std::int64_t checksum = 0;
  std::size_t n = 0;
  for (int rep = 0; rep < 5; ++rep) {
    const auto t0 = std::chrono::steady_clock::now();
    auto r = store->read(key, start_ns, end_ns);
    if (!r) {
      std::cerr << "read failed: " << r.error().message << "\n";
      return 2;
    }
    n = 0;
    for (auto c = r.value()->next_chunk(); !c.empty(); c = r.value()->next_chunk()) {
      n += c.size();
      for (const Bar& b : c) checksum += b.close;
    }
    const auto t1 = std::chrono::steady_clock::now();
    ms.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
  }
  std::filesystem::remove_all(root);
  std::sort(ms.begin(), ms.end());
  std::cout << std::fixed << std::setprecision(2) << "read " << n << " bars: min " << ms.front()
            << " ms, median " << ms[ms.size() / 2] << " ms, max " << ms.back() << " ms (checksum "
            << checksum << ")\n";
  if (n != bars.size()) return 2;
  return (max_ms >= 0 && ms[ms.size() / 2] > max_ms) ? 1 : 0;
}
