#include "dantes/bar_store.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

namespace fs = std::filesystem;
using namespace dantes;

namespace {

constexpr std::int64_t sec_ns = 1'000'000'000;
constexpr std::int64_t min_ns = 60 * sec_ns;
// 2025-03-31T00:00:00Z and 2025-04-01T00:00:00Z
constexpr std::int64_t mar31 = 1'743'379'200LL * sec_ns;
constexpr std::int64_t apr01 = mar31 + 86'400 * sec_ns;

Bar make_bar(std::int64_t ts, fixed base) {
  return Bar{ts, base, base + 5, base - 5, base + 1, base / 1000 + 7};
}

std::vector<Bar> minute_bars(std::int64_t first, int n, fixed base = 2'712'345'000'000) {
  std::vector<Bar> v;
  v.reserve(static_cast<std::size_t>(n));
  for (int i = 0; i < n; ++i) v.push_back(make_bar(first + i * min_ns, base + i));
  return v;
}

std::vector<Bar> drain(BarReader& r) {
  std::vector<Bar> out;
  for (auto c = r.next_chunk(); !c.empty(); c = r.next_chunk())
    out.insert(out.end(), c.begin(), c.end());
  return out;
}

class bar_store : public ::testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("dantes_bar_store_" + std::to_string(::getpid()) + "_" +
             ::testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    store_ = make_binary_bar_store(root_);
  }
  void TearDown() override { fs::remove_all(root_); }

  std::vector<Bar> read_all(const BarKey& k, std::int64_t a, std::int64_t b) {
    auto r = store_->read(k, a, b);
    EXPECT_TRUE(r.has_value());
    if (!r) return {};
    return drain(*r.value());
  }
  fs::path month_file(const char* name) const { return root_ / "BTC-USD" / "1m" / name; }

  std::vector<char> slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
  }
  void spit(const fs::path& p, const std::vector<char>& d) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(d.data(), static_cast<std::streamsize>(d.size()));
  }

  fs::path root_;
  std::unique_ptr<BarStore> store_;
  BarKey key_{"BTC-USD", std::chrono::seconds{60}};
};

}  // namespace

TEST_F(bar_store, round_trip_across_month_boundary) {
  // 120 bars starting 60 minutes before the Mar/Apr boundary.
  const auto bars = minute_bars(apr01 - 60 * min_ns, 120);
  ASSERT_TRUE(store_->write(key_, bars).has_value());
  EXPECT_TRUE(fs::exists(month_file("2025-03.bin")));
  EXPECT_TRUE(fs::exists(month_file("2025-04.bin")));
  EXPECT_EQ(read_all(key_, apr01 - 60 * min_ns, apr01 + 60 * min_ns), bars);
}

TEST_F(bar_store, mid_month_range_is_half_open) {
  const auto bars = minute_bars(mar31, 3 * 1440);  // Mar 31 .. Apr 2
  ASSERT_TRUE(store_->write(key_, bars).has_value());
  const std::int64_t a = mar31 + 100 * min_ns;
  const std::int64_t b = apr01 + 50 * min_ns;
  const auto got = read_all(key_, a, b);
  const std::vector<Bar> want(bars.begin() + 100, bars.begin() + 1440 + 50);
  EXPECT_EQ(got, want);
  // Unaligned bounds select the bars at or after start and strictly before end.
  const auto got2 = read_all(key_, a + 1, b + 1);
  EXPECT_EQ(got2, std::vector<Bar>(bars.begin() + 101, bars.begin() + 1440 + 51));
}

TEST_F(bar_store, empty_and_missing_ranges) {
  EXPECT_TRUE(read_all(key_, 0, apr01).empty());  // nothing written yet
  ASSERT_TRUE(store_->write(key_, minute_bars(mar31, 10)).has_value());
  EXPECT_TRUE(read_all(key_, mar31 + 20 * min_ns, mar31 + 30 * min_ns).empty());
  EXPECT_TRUE(read_all(key_, mar31 + 5 * min_ns, mar31 + 5 * min_ns).empty());
  EXPECT_TRUE(read_all(key_, apr01, mar31).empty());
  EXPECT_TRUE(read_all({"ETH-USD", std::chrono::seconds{60}}, 0, apr01).empty());
}

TEST_F(bar_store, gaps_are_not_synthesized) {
  std::vector<Bar> bars = {make_bar(mar31, 100), make_bar(mar31 + 5 * min_ns, 200),
                           make_bar(mar31 + 9 * min_ns, 300)};
  ASSERT_TRUE(store_->write(key_, bars).has_value());
  EXPECT_EQ(read_all(key_, mar31, mar31 + 10 * min_ns), bars);
}

TEST_F(bar_store, rewrite_upserts_without_duplicates) {
  auto first = minute_bars(mar31, 10);
  ASSERT_TRUE(store_->write(key_, first).has_value());
  // Overlap bars 5..14; 5..9 change, 10..14 are new.
  auto second = minute_bars(mar31 + 5 * min_ns, 10, 9'000'000'000);
  ASSERT_TRUE(store_->write(key_, second).has_value());
  ASSERT_TRUE(store_->write(key_, second).has_value());  // idempotent

  std::vector<Bar> want(first.begin(), first.begin() + 5);
  want.insert(want.end(), second.begin(), second.end());
  EXPECT_EQ(read_all(key_, mar31, mar31 + 20 * min_ns), want);
}

TEST_F(bar_store, unsorted_input_with_duplicates_last_wins) {
  const Bar a0 = make_bar(mar31, 1);
  const Bar a1 = make_bar(mar31 + min_ns, 2);
  const Bar a1b = make_bar(mar31 + min_ns, 3);
  ASSERT_TRUE(store_->write(key_, std::vector<Bar>{a1, a0, a1b}).has_value());
  EXPECT_EQ(read_all(key_, mar31, mar31 + 5 * min_ns), (std::vector<Bar>{a0, a1b}));
}

TEST_F(bar_store, rejects_bad_keys_and_unaligned_bars) {
  EXPECT_FALSE(
      store_->write({"../x", std::chrono::seconds{60}}, minute_bars(mar31, 1)).has_value());
  EXPECT_FALSE(store_->write({"", std::chrono::seconds{60}}, minute_bars(mar31, 1)).has_value());
  EXPECT_FALSE(
      store_->write({"BTC-USD", std::chrono::seconds{0}}, minute_bars(mar31, 1)).has_value());
  EXPECT_FALSE(store_->write({"ABCDEFGHIJKLMNOPQ", std::chrono::seconds{60}}, {}).has_value());
  auto r = store_->write(key_, std::vector<Bar>{make_bar(mar31 + sec_ns, 1)});
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ErrorCode::invalid_argument);
  EXPECT_FALSE(store_->write(key_, std::vector<Bar>{make_bar(-(1LL << 62), 1)}).has_value());
  EXPECT_FALSE(store_->read({"../x", std::chrono::seconds{60}}, 0, 1).has_value());
}

TEST_F(bar_store, sixteen_char_product_and_other_bar_sizes) {
  const BarKey k{"ABCDEFGHIJKLMNOP", std::chrono::seconds{3600}};
  const std::vector<Bar> bars = {make_bar(mar31, 5), make_bar(mar31 + 3600 * sec_ns, 6)};
  ASSERT_TRUE(store_->write(k, bars).has_value());
  EXPECT_TRUE(fs::exists(root_ / "ABCDEFGHIJKLMNOP" / "1h" / "2025-03.bin"));
  EXPECT_EQ(read_all(k, 0, apr01), bars);
}

TEST_F(bar_store, header_layout_matches_spec) {
  ASSERT_TRUE(store_->write(key_, minute_bars(mar31, 4)).has_value());
  const auto raw = slurp(month_file("2025-03.bin"));
  ASSERT_EQ(raw.size(), 64U + 4 * 48);
  EXPECT_EQ(std::memcmp(raw.data(), "DNTSBAR\0", 8), 0);
  std::uint16_t v = 0;
  std::uint16_t rs = 0;
  std::uint32_t secs = 0;
  std::uint64_t n = 0;
  std::memcpy(&v, &raw[8], 2);
  std::memcpy(&rs, &raw[10], 2);
  std::memcpy(&secs, &raw[12], 4);
  std::memcpy(&n, &raw[40], 8);
  EXPECT_EQ(v, 1);
  EXPECT_EQ(rs, 48);
  EXPECT_EQ(secs, 60U);
  EXPECT_EQ(raw[16], 8);
  EXPECT_STREQ(&raw[17], "BTC-USD");
  EXPECT_EQ(n, 4U);
}

TEST_F(bar_store, corrupt_magic) {
  ASSERT_TRUE(store_->write(key_, minute_bars(mar31, 4)).has_value());
  auto raw = slurp(month_file("2025-03.bin"));
  raw[0] = 'X';
  spit(month_file("2025-03.bin"), raw);
  auto r = store_->read(key_, 0, apr01);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ErrorCode::corrupt);
  EXPECT_FALSE(store_->write(key_, minute_bars(mar31, 1)).has_value());  // no silent overwrite
}

TEST_F(bar_store, bad_crc) {
  ASSERT_TRUE(store_->write(key_, minute_bars(mar31, 4)).has_value());
  auto raw = slurp(month_file("2025-03.bin"));
  raw[64 + 20] ^= 0x01;
  spit(month_file("2025-03.bin"), raw);
  auto r = store_->read(key_, 0, apr01);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ErrorCode::corrupt);
}

TEST_F(bar_store, truncated_files) {
  ASSERT_TRUE(store_->write(key_, minute_bars(mar31, 4)).has_value());
  const auto raw = slurp(month_file("2025-03.bin"));
  for (std::size_t n : {std::size_t{0}, std::size_t{10}, std::size_t{63}, std::size_t{64},
                        std::size_t{64 + 48}, raw.size() - 1, raw.size() - 47}) {
    spit(month_file("2025-03.bin"),
         std::vector<char>(raw.begin(), raw.begin() + static_cast<std::ptrdiff_t>(n)));
    auto r = store_->read(key_, 0, apr01);
    ASSERT_FALSE(r.has_value()) << "size " << n;
    EXPECT_EQ(r.error().code, ErrorCode::corrupt) << "size " << n;
  }
}

TEST_F(bar_store, trailing_garbage_and_huge_count) {
  ASSERT_TRUE(store_->write(key_, minute_bars(mar31, 4)).has_value());
  auto raw = slurp(month_file("2025-03.bin"));
  auto big = raw;
  const std::uint64_t huge = ~0ULL;
  std::memcpy(&big[40], &huge, 8);
  spit(month_file("2025-03.bin"), big);
  EXPECT_FALSE(store_->read(key_, 0, apr01).has_value());
  raw.push_back('x');
  spit(month_file("2025-03.bin"), raw);
  EXPECT_FALSE(store_->read(key_, 0, apr01).has_value());
}

TEST_F(bar_store, wrong_product_or_bar_size) {
  ASSERT_TRUE(store_->write(key_, minute_bars(mar31, 4)).has_value());
  // Copy the BTC-USD file into places where it does not belong.
  fs::create_directories(root_ / "ETH-USD" / "1m");
  fs::copy_file(month_file("2025-03.bin"), root_ / "ETH-USD" / "1m" / "2025-03.bin");
  auto r = store_->read({"ETH-USD", std::chrono::seconds{60}}, 0, apr01);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ErrorCode::mismatch);

  fs::create_directories(root_ / "BTC-USD" / "5m");
  fs::copy_file(month_file("2025-03.bin"), root_ / "BTC-USD" / "5m" / "2025-03.bin");
  r = store_->read({"BTC-USD", std::chrono::seconds{300}}, 0, apr01);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ErrorCode::mismatch);
}

TEST_F(bar_store, swapped_records_rejected) {
  ASSERT_TRUE(store_->write(key_, minute_bars(mar31, 2)).has_value());
  auto raw = slurp(month_file("2025-03.bin"));
  std::swap_ranges(raw.begin() + 64, raw.begin() + 64 + 48, raw.begin() + 64 + 48);
  spit(month_file("2025-03.bin"), raw);
  // The CRC catches this first; the ordering check is a second line of defense.
  auto r = store_->read(key_, 0, apr01);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ErrorCode::corrupt);
}

TEST_F(bar_store, ignores_unrelated_files_and_leaves_no_temp_files) {
  ASSERT_TRUE(store_->write(key_, minute_bars(mar31, 4)).has_value());
  spit(root_ / "BTC-USD" / "1m" / "notes.txt", {'h', 'i'});
  spit(root_ / "BTC-USD" / "1m" / "2025-03.bin.tmp.1", {'h', 'i'});
  EXPECT_EQ(read_all(key_, 0, apr01).size(), 4U);
  for (const auto& e : fs::directory_iterator(root_ / "BTC-USD" / "1m")) {
    const auto n = e.path().filename().string();
    EXPECT_TRUE(n == "2025-03.bin" || n == "notes.txt" || n == "2025-03.bin.tmp.1") << n;
  }
}
