// dantes-bars: bar diff, capture reading, and the build/diff CLI on a synthetic capture/REST pair
// (tests/data/bars/README.md).
#include <fcntl.h>
#include <gtest/gtest.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "dantes/bar_builder.hpp"
#include "dantes/bar_diff.hpp"
#include "dantes/bar_store.hpp"
#include "dantes/capture_trades.hpp"
#include "dantes/coinbase_rest.hpp"
#include "dantes/fixed.hpp"
#include "dantes/json.hpp"
#include "test_support.hpp"

extern char** environ;  // NOLINT

namespace {

namespace fs = std::filesystem;
using dantes::testing::fx;
using dantes::testing::min_ns;
using dantes::testing::req;
using dantes::testing::temp_dir;

constexpr std::int64_t t0 = 1'796'083'200LL * 1'000'000'000;  // 2026-12-01T00:00:00Z
const fs::path data_dir = fs::path(DANTES_TEST_DATA_DIR) / "bars";
const dantes::BarKey key{"BTC-USD", std::chrono::seconds(60)};

std::string slurp(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::vector<dantes::Bar> read_range(const fs::path& root, std::int64_t start, std::int64_t end) {
  const auto store = dantes::make_binary_bar_store(root);
  auto reader = store->read(key, start, end);
  EXPECT_TRUE(reader.has_value());
  std::vector<dantes::Bar> out;
  if (!reader) return out;
  for (auto c = reader.value()->next_chunk(); !c.empty(); c = reader.value()->next_chunk()) {
    out.insert(out.end(), c.begin(), c.end());
  }
  return out;
}

// The REST fixture, written into a store at `root`.
void load_rest_fixture(const fs::path& root) {
  auto bars = dantes::parse_candles(slurp(data_dir / "rest_candles.json"));
  ASSERT_TRUE(bars.has_value());
  ASSERT_EQ(bars.value().size(), 5U);
  const auto store = dantes::make_binary_bar_store(root);
  ASSERT_TRUE(store->write(key, bars.value()).has_value());
}

// ---- diff ----------------------------------------------------------------------------------

dantes::Bar bar_at(std::int64_t minute, std::int64_t volume_raw = 100'000'000) {
  return dantes::Bar{t0 + minute * min_ns, fx(10), fx(12), fx(9), fx(11), volume_raw};
}

TEST(bars_diff, identical_series_match) {
  const std::vector<dantes::Bar> a{bar_at(0), bar_at(1)};
  std::vector<dantes::bar_mismatch> out;
  const auto s = dantes::diff_bars(a, a, 1000, out);
  EXPECT_TRUE(s.ok());
  EXPECT_EQ(s.matched, 2U);
  EXPECT_TRUE(out.empty());
}

TEST(bars_diff, reports_missing_bars_on_either_side_in_time_order) {
  const std::vector<dantes::Bar> a{bar_at(0), bar_at(2)};
  const std::vector<dantes::Bar> b{bar_at(1), bar_at(2), bar_at(3)};
  std::vector<dantes::bar_mismatch> out;
  const auto s = dantes::diff_bars(a, b, 1000, out);
  EXPECT_FALSE(s.ok());
  EXPECT_EQ(s.matched, 1U);
  EXPECT_EQ(s.missing_b, 1U);  // only in A
  EXPECT_EQ(s.missing_a, 2U);  // only in B
  ASSERT_EQ(out.size(), 3U);
  EXPECT_EQ(out[0].kind, dantes::diff_kind::missing_b);
  EXPECT_EQ(out[0].ts_open_ns, t0);
  EXPECT_EQ(out[1].kind, dantes::diff_kind::missing_a);
  EXPECT_EQ(out[2].ts_open_ns, t0 + 3 * min_ns);
}

TEST(bars_diff, ohlc_must_match_exactly) {
  dantes::Bar x = bar_at(0);
  dantes::Bar y = x;
  y.close += 1;  // one unit of 1e-8
  y.low -= 1;
  std::vector<dantes::bar_mismatch> out;
  const auto s = dantes::diff_bars(std::vector{x}, std::vector{y}, 1000, out);
  EXPECT_EQ(s.differs, 1U);
  ASSERT_EQ(out.size(), 1U);
  EXPECT_TRUE(out[0].close);
  EXPECT_TRUE(out[0].low);
  EXPECT_FALSE(out[0].open);
  EXPECT_FALSE(out[0].high);
  EXPECT_FALSE(out[0].volume);
}

TEST(bars_diff, volume_tolerance_is_relative_and_exact) {
  // Relative to the larger value: 1'000'000 * 1000 / 1e6 == 1000 exactly.
  EXPECT_TRUE(dantes::volume_within(999'000, 1'000'000, 1000));
  EXPECT_FALSE(dantes::volume_within(998'999, 1'000'000, 1000));
  EXPECT_TRUE(dantes::volume_within(1'000'000, 999'000, 1000));  // symmetric
  EXPECT_TRUE(dantes::volume_within(5, 5, 0));
  EXPECT_FALSE(dantes::volume_within(5, 6, 0));
  EXPECT_TRUE(dantes::volume_within(0, 0, 1000));
  EXPECT_FALSE(dantes::volume_within(0, 1, 1000));
  // No overflow near the top of the range.
  constexpr std::int64_t big = INT64_MAX;
  EXPECT_TRUE(dantes::volume_within(big, big - 1, 1000));
  EXPECT_FALSE(dantes::volume_within(big, 1, 1000));
  EXPECT_FALSE(dantes::volume_within(-1, -1, 1000));
}

TEST(bars_diff, mark_explained_covers_only_minutes_inside_a_span) {
  const std::vector<dantes::Bar> a{bar_at(1), bar_at(3)};
  const std::vector<dantes::Bar> b{bar_at(2), bar_at(3, 200'000'000)};
  std::vector<dantes::bar_mismatch> out;
  auto s = dantes::diff_bars(a, b, 1000, out);
  ASSERT_EQ(out.size(), 3U);  // minute 1 only in A, minute 2 only in B, minute 3 differs
  const std::vector<dantes::time_span> spans{{t0 + 2 * min_ns, t0 + 3 * min_ns}};
  dantes::mark_explained(out, spans, s);
  EXPECT_FALSE(out[0].explained);
  EXPECT_TRUE(out[1].explained);   // [start, end) contains minute 2
  EXPECT_FALSE(out[2].explained);  // the end is exclusive
  EXPECT_EQ(s.explained, 1U);
  EXPECT_FALSE(s.ok());  // explained mismatches are still mismatches
}

// ---- capture reading -----------------------------------------------------------------------

TEST(bars_capture, fixture_builds_the_expected_bars) {
  dantes::bar_builder builder{std::chrono::seconds(60)};
  const auto summary = dantes::read_capture_trades(data_dir.string(), "BTC-USD", "", "", builder);
  ASSERT_TRUE(summary.has_value());
  EXPECT_EQ(summary.value().files, 1U);
  EXPECT_EQ(summary.value().frames, 21U);
  EXPECT_EQ(summary.value().bad_frames, 0U);
  EXPECT_EQ(summary.value().matches,
            15U);  // 14 distinct trades plus the replayed 109; no last_match
  EXPECT_EQ(builder.stats().trades, 14U);
  EXPECT_EQ(builder.stats().duplicates, 1U);
  EXPECT_TRUE(builder.gaps().empty());
  EXPECT_EQ(summary.value().first_recv_ns, t0 + 30'500'000'000);
  EXPECT_EQ(summary.value().last_recv_ns, t0 + 320 * 1'000'000'000LL);

  const auto bars = builder.bars();
  ASSERT_EQ(bars.size(), 5U);  // minutes 0, 1, 2, 4, 5; minute 3 is empty
  const auto p = [](const char* text) { return dantes::parse_fixed(text).value(); };
  EXPECT_EQ(bars[1], (dantes::Bar{t0 + min_ns, p("93005.5"), p("93010.25"), p("93002"),
                                  p("93004.75"), p("1.87345678")}));
  EXPECT_EQ(bars[2], (dantes::Bar{t0 + 2 * min_ns, p("93004.75"), p("93020"), p("93004.75"),
                                  p("93015"), p("0.85")}));
  EXPECT_EQ(bars[3].ts_open_ns, t0 + 4 * min_ns);
  EXPECT_EQ(bars[3].volume, p("4.375"));
}

TEST(bars_capture, a_missing_directory_or_empty_range_is_an_io_error) {
  dantes::bar_builder builder{std::chrono::seconds(60)};
  const auto none =
      dantes::read_capture_trades((data_dir / "nope").string(), "BTC-USD", "", "", builder);
  ASSERT_FALSE(none.has_value());
  EXPECT_EQ(none.error().code, dantes::ErrorCode::io);
  const auto later =
      dantes::read_capture_trades(data_dir.string(), "BTC-USD", "2026-12-02", "", builder);
  ASSERT_FALSE(later.has_value());
}

TEST(bars_capture, capture_bars_match_rest_once_partial_minutes_are_excluded) {
  dantes::bar_builder builder{std::chrono::seconds(60)};
  const auto summary = dantes::read_capture_trades(data_dir.string(), "BTC-USD", "", "", builder);
  ASSERT_TRUE(summary.has_value());
  const auto range = dantes::capture_complete_range(
      summary.value().first_recv_ns, summary.value().last_recv_ns, std::chrono::seconds(60));
  ASSERT_TRUE(range.has_value());
  EXPECT_EQ(req(range).start_ns, t0 + min_ns);
  EXPECT_EQ(req(range).end_ns, t0 + 5 * min_ns);

  temp_dir tmp;
  load_rest_fixture(tmp.path() / "rest");
  const auto rest = read_range(tmp.path() / "rest", req(range).start_ns, req(range).end_ns);
  std::vector<dantes::Bar> built = builder.bars();
  std::erase_if(built, [&](const dantes::Bar& b) {
    return b.ts_open_ns < req(range).start_ns || b.ts_open_ns >= req(range).end_ns;
  });
  std::vector<dantes::bar_mismatch> out;
  const auto s = dantes::diff_bars(built, rest, 1000, out);
  EXPECT_TRUE(s.ok());
  EXPECT_EQ(s.matched, 3U);
  EXPECT_TRUE(out.empty());

  // Without the exclusion, the partial minutes show up as real differences.
  const auto all_rest = read_range(tmp.path() / "rest", t0, t0 + 6 * min_ns);
  out.clear();
  const auto raw = dantes::diff_bars(builder.bars(), all_rest, 1000, out);
  EXPECT_EQ(raw.differs, 2U);  // minutes 0 and 5
  EXPECT_EQ(raw.matched, 3U);
}

// ---- CLI -----------------------------------------------------------------------------------

struct outcome {
  int exit_code = -1;
  std::string out;
  std::string err;
};

outcome run_bars(const fs::path& scratch, const std::vector<std::string>& args) {
  std::vector<std::string> storage{DANTES_BARS_EXE};
  storage.insert(storage.end(), args.begin(), args.end());
  std::vector<char*> argv;
  argv.reserve(storage.size() + 1);
  for (auto& s : storage) argv.push_back(s.data());
  argv.push_back(nullptr);
  const std::string out_path = (scratch / "stdout.txt").string();
  const std::string err_path = (scratch / "stderr.txt").string();
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, out_path.c_str(),
                                   O_WRONLY | O_CREAT | O_TRUNC, 0644);
  posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, err_path.c_str(),
                                   O_WRONLY | O_CREAT | O_TRUNC, 0644);
  pid_t pid = 0;
  const int rc = ::posix_spawn(&pid, DANTES_BARS_EXE, &actions, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  outcome result;
  if (rc != 0) return result;
  int status = 0;
  if (::waitpid(pid, &status, 0) < 0) return result;
  result.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -2;
  result.out = slurp(out_path);
  result.err = slurp(err_path);
  return result;
}

std::vector<std::string> lines_of(const std::string& text) {
  std::vector<std::string> lines;
  std::istringstream in(text);
  for (std::string line; std::getline(in, line);) lines.push_back(line);
  return lines;
}

dantes::json parse_line(const std::string& line) {
  auto parsed = dantes::parse_json(line);
  EXPECT_TRUE(parsed.has_value()) << line;
  return parsed ? parsed.value() : dantes::json();
}

TEST(bars_cli, build_then_diff_against_rest_passes_over_the_complete_range) {
  temp_dir tmp;
  const fs::path root = tmp.path() / "capture";
  const auto build = run_bars(tmp.path(), {"build", "--captures", data_dir.string(), "--product",
                                           "BTC-USD", "--out", root.string()});
  ASSERT_EQ(build.exit_code, 0) << build.err;
  const auto lines = lines_of(build.out);
  ASSERT_EQ(lines.size(), 1U);
  const dantes::json summary = parse_line(lines[0]);
  EXPECT_EQ(summary.find("type")->as_string(), "build");
  EXPECT_EQ(summary.find("trades")->as_int(), 14);
  EXPECT_EQ(summary.find("duplicates")->as_int(), 1);
  EXPECT_EQ(summary.find("trade_gaps")->as_int(), 0);
  EXPECT_EQ(summary.find("trades_missing")->as_int(), 0);
  EXPECT_EQ(summary.find("bars_written")->as_int(), 3);
  EXPECT_EQ(summary.find("bars_partial_skipped")->as_int(), 2);
  EXPECT_EQ(summary.find("complete_start")->as_string(), "2026-12-01T00:01:00Z");
  EXPECT_EQ(summary.find("complete_end")->as_string(), "2026-12-01T00:05:00Z");
  EXPECT_EQ(read_range(root, t0, t0 + 6 * min_ns).size(), 3U);  // partial minutes not stored

  load_rest_fixture(tmp.path() / "rest");
  const auto diff = run_bars(
      tmp.path(), {"diff", "--a", root.string(), "--b", (tmp.path() / "rest").string(), "--product",
                   "BTC-USD", "--start", "2026-12-01T00:01:00Z", "--end", "2026-12-01T00:05:00Z"});
  EXPECT_EQ(diff.exit_code, 0) << diff.err << diff.out;
  const auto diff_lines = lines_of(diff.out);
  ASSERT_EQ(diff_lines.size(), 1U);  // no mismatches, just the summary
  const dantes::json s = parse_line(diff_lines[0]);
  EXPECT_EQ(s.find("type")->as_string(), "summary");
  EXPECT_EQ(s.find("matched")->as_int(), 3);
  EXPECT_TRUE(s.find("ok")->as_bool());
}

TEST(bars_cli, diff_is_deterministic_machine_readable_and_exits_nonzero_over_tolerance) {
  temp_dir tmp;
  const fs::path root = tmp.path() / "capture";
  ASSERT_EQ(run_bars(tmp.path(), {"build", "--captures", data_dir.string(), "--product", "BTC-USD",
                                  "--out", root.string()})
                .exit_code,
            0);
  load_rest_fixture(tmp.path() / "rest");
  // The whole window includes the two partial minutes, which only REST has.
  const std::vector<std::string> args{
      "diff",      "--a",     root.string(), "--b",        (tmp.path() / "rest").string(),
      "--product", "BTC-USD", "--start",     "2026-12-01", "--end",
      "2026-12-02"};
  const auto first = run_bars(tmp.path(), args);
  const auto second = run_bars(tmp.path(), args);
  EXPECT_EQ(first.exit_code, 1);
  EXPECT_EQ(first.out, second.out);
  const auto lines = lines_of(first.out);
  ASSERT_EQ(lines.size(), 3U);  // two mismatches and the summary
  const dantes::json m0 = parse_line(lines[0]);
  EXPECT_EQ(m0.find("type")->as_string(), "mismatch");
  EXPECT_EQ(m0.find("kind")->as_string(), "missing_a");
  EXPECT_EQ(m0.find("ts")->as_string(), "2026-12-01T00:00:00Z");
  EXPECT_TRUE(m0.find("a")->is_null());
  EXPECT_EQ(m0.find("b")->find("open")->as_string(), "92999.5");
  const dantes::json m1 = parse_line(lines[1]);
  EXPECT_EQ(m1.find("ts")->as_string(), "2026-12-01T00:05:00Z");
  const dantes::json s = parse_line(lines[2]);
  EXPECT_EQ(s.find("missing_a")->as_int(), 2);
  EXPECT_FALSE(s.find("ok")->as_bool());
}

// A copy of the fixture capture without the frame of trade 108 (minute 00:02).
fs::path capture_without_trade_108(const fs::path& tmp) {
  const fs::path dir = tmp / "capture_gap";
  fs::create_directories(dir);
  std::istringstream in(slurp(data_dir / "2026-12-01.jsonl"));
  std::ofstream out(dir / "2026-12-01.jsonl");
  for (std::string line; std::getline(in, line);) {
    if (line.find(R"(\"trade_id\":108,)") == std::string::npos) out << line << '\n';
  }
  return dir;
}

TEST(bars_cli, a_dropped_frame_is_reported_as_a_gap_and_explains_the_mismatch) {
  temp_dir tmp;
  const fs::path capture = capture_without_trade_108(tmp.path());
  const fs::path root = tmp.path() / "bars";
  const auto build = run_bars(tmp.path(), {"build", "--captures", capture.string(), "--product",
                                           "BTC-USD", "--out", root.string()});
  ASSERT_EQ(build.exit_code, 0) << build.err;
  const auto lines = lines_of(build.out);
  ASSERT_EQ(lines.size(), 2U);  // the gap, then the summary
  const dantes::json gap = parse_line(lines[0]);
  EXPECT_EQ(gap.find("type")->as_string(), "gap");
  EXPECT_EQ(gap.find("first_missing_id")->as_int(), 108);
  EXPECT_EQ(gap.find("last_missing_id")->as_int(), 108);
  EXPECT_EQ(gap.find("missing")->as_int(), 1);
  EXPECT_EQ(gap.find("after")->as_string(), "2026-12-01T00:02:00Z");
  EXPECT_EQ(gap.find("before")->as_string(), "2026-12-01T00:02:59Z");
  EXPECT_EQ(gap.find("affected_start")->as_string(), "2026-12-01T00:02:00Z");
  EXPECT_EQ(gap.find("affected_end")->as_string(), "2026-12-01T00:03:00Z");
  const dantes::json summary = parse_line(lines[1]);
  EXPECT_EQ(summary.find("trade_gaps")->as_int(), 1);
  EXPECT_EQ(summary.find("trades_missing")->as_int(), 1);
  const fs::path gaps_file = tmp.path() / "build.jsonl";
  { std::ofstream(gaps_file) << build.out; }

  load_rest_fixture(tmp.path() / "rest");
  const std::vector<std::string> base{"diff",
                                      "--a",
                                      root.string(),
                                      "--b",
                                      (tmp.path() / "rest").string(),
                                      "--product",
                                      "BTC-USD",
                                      "--start",
                                      "2026-12-01T00:01:00Z",
                                      "--end",
                                      "2026-12-01T00:05:00Z"};
  const auto plain = run_bars(tmp.path(), base);
  EXPECT_EQ(plain.exit_code, 1);
  auto plain_lines = lines_of(plain.out);
  ASSERT_EQ(plain_lines.size(), 2U);
  EXPECT_FALSE(parse_line(plain_lines[0]).find("explained")->as_bool());
  EXPECT_EQ(parse_line(plain_lines[1]).find("unexplained")->as_int(), 1);

  auto with_gaps = base;
  with_gaps.insert(with_gaps.end(), {"--gaps", gaps_file.string()});
  const auto explained = run_bars(tmp.path(), with_gaps);
  EXPECT_EQ(explained.exit_code, 1);  // still a mismatch
  const auto explained_lines = lines_of(explained.out);
  ASSERT_EQ(explained_lines.size(), 2U);
  const dantes::json m = parse_line(explained_lines[0]);
  EXPECT_EQ(m.find("ts")->as_string(), "2026-12-01T00:02:00Z");
  EXPECT_EQ(m.find("kind")->as_string(), "differs");
  EXPECT_TRUE(m.find("explained")->as_bool());
  const dantes::json s = parse_line(explained_lines[1]);
  EXPECT_EQ(s.find("explained")->as_int(), 1);
  EXPECT_EQ(s.find("unexplained")->as_int(), 0);

  EXPECT_EQ(run_bars(tmp.path(),
                     [&] {
                       auto args = base;
                       args.insert(args.end(), {"--gaps", (tmp.path() / "missing.jsonl").string()});
                       return args;
                     }())
                .exit_code,
            3);
}

TEST(bars_cli, a_window_with_no_bars_on_either_side_is_not_a_pass) {
  temp_dir tmp;
  load_rest_fixture(tmp.path() / "a");
  load_rest_fixture(tmp.path() / "b");
  // Valid window, but the fixture bars are on 2026-12-01.
  const auto empty = run_bars(
      tmp.path(), {"diff", "--a", (tmp.path() / "a").string(), "--b", (tmp.path() / "b").string(),
                   "--product", "BTC-USD", "--start", "2026-12-05", "--end", "2026-12-06"});
  EXPECT_EQ(empty.exit_code, 3);
  EXPECT_TRUE(empty.out.empty());
  // The same stores over the right window match.
  const auto full = run_bars(
      tmp.path(), {"diff", "--a", (tmp.path() / "a").string(), "--b", (tmp.path() / "b").string(),
                   "--product", "BTC-USD", "--start", "2026-12-01", "--end", "2026-12-02"});
  EXPECT_EQ(full.exit_code, 0);
}

TEST(bars_cli, usage_errors_and_missing_input) {
  temp_dir tmp;
  EXPECT_EQ(run_bars(tmp.path(), {}).exit_code, 2);
  EXPECT_EQ(run_bars(tmp.path(), {"bogus"}).exit_code, 2);
  EXPECT_EQ(run_bars(tmp.path(), {"build", "--product", "BTC-USD"}).exit_code, 2);
  EXPECT_EQ(run_bars(tmp.path(), {"build", "--wat", "x"}).exit_code, 2);
  EXPECT_EQ(run_bars(tmp.path(), {"diff", "--a", "x"}).exit_code, 2);
  EXPECT_EQ(run_bars(tmp.path(), {"diff", "--a", "x", "--b", "y", "--product", "BTC-USD", "--start",
                                  "2026-12-01", "--end", "2026-12-02", "--volume-tol-ppm", "-1"})
                .exit_code,
            2);
  // A flag cannot be another flag's value.
  EXPECT_EQ(
      run_bars(tmp.path(), {"build", "--captures", "--product", "BTC-USD", "--out", "o"}).exit_code,
      2);
  // Swapped, equal and unaligned windows are usage errors, not vacuous passes.
  const auto window = [&](const char* start, const char* end) {
    return run_bars(tmp.path(), {"diff", "--a", "x", "--b", "y", "--product", "BTC-USD", "--start",
                                 start, "--end", end})
        .exit_code;
  };
  EXPECT_EQ(window("2026-12-02", "2026-12-01"), 2);
  EXPECT_EQ(window("2026-12-01", "2026-12-01"), 2);
  EXPECT_EQ(window("2026-12-01T00:00:30Z", "2026-12-02"), 2);
  // A store that does not exist is a read error (3), not a mismatch (1).
  EXPECT_EQ(run_bars(tmp.path(), {"diff", "--a", (tmp.path() / "x").string(), "--b",
                                  (tmp.path() / "y").string(), "--product", "BTC-USD", "--start",
                                  "2026-12-01", "--end", "2026-12-02"})
                .exit_code,
            3);
  // No capture files: build fails with 1.
  EXPECT_EQ(run_bars(tmp.path(), {"build", "--captures", tmp.path().string(), "--product",
                                  "BTC-USD", "--out", (tmp.path() / "o").string()})
                .exit_code,
            1);
}

}  // namespace
