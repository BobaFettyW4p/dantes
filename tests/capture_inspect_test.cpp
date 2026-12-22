// dantes-bars inspect: the capture inspection library and the CLI, on the small hand-written
// captures in tests/data/capture_inspect/ (full, bars_only, messy, malformed).
#include "dantes/capture_inspect.hpp"

#include <fcntl.h>
#include <gtest/gtest.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "dantes/json.hpp"
#include "test_support.hpp"

extern char** environ;  // NOLINT

namespace {

namespace fs = std::filesystem;
using dantes::testing::temp_dir;

const fs::path data_dir = fs::path(DANTES_TEST_DATA_DIR) / "capture_inspect";

std::string slurp(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

dantes::capture_inspection inspect(const std::string& name, std::string_view first = {},
                                   std::string_view last = {}) {
  auto result = dantes::inspect_captures((data_dir / name).string(), first, last);
  EXPECT_TRUE(result.has_value());
  if (!result) throw std::runtime_error(result.error().message);
  return std::move(result.value());
}

std::size_t count(const dantes::kind_counts& c, const std::string& kind,
                  const std::string& product) {
  const auto k = c.find(kind);
  if (k == c.end()) return 0;
  const auto p = k->second.find(product);
  return p == k->second.end() ? 0 : p->second;
}

// ---- library ---------------------------------------------------------------------------------

TEST(capture_inspect, counts_kinds_per_product) {
  const auto r = inspect("full");
  ASSERT_EQ(r.files.size(), 2U);
  const auto& d1 = r.files[0];
  EXPECT_EQ(d1.day, "2026-12-01");
  EXPECT_EQ(d1.frames, 12U);
  EXPECT_EQ(d1.bad_frames, 0U);
  EXPECT_EQ(d1.bytes, fs::file_size(data_dir / "full" / "2026-12-01.jsonl"));
  EXPECT_EQ(count(d1.by_kind, "match", "BTC-USD"), 2U);
  EXPECT_EQ(count(d1.by_kind, "match", "ETH-USD"), 1U);
  EXPECT_EQ(count(d1.by_kind, "last_match", "BTC-USD"), 1U);
  EXPECT_EQ(count(d1.by_kind, "ticker", "BTC-USD"), 1U);
  EXPECT_EQ(count(d1.by_kind, "ticker", "ETH-USD"), 1U);
  EXPECT_EQ(count(d1.by_kind, "heartbeat", "BTC-USD"), 1U);
  EXPECT_EQ(count(d1.by_kind, "snapshot", "ETH-USD"), 1U);
  EXPECT_EQ(count(d1.by_kind, "l2update", "BTC-USD"), 1U);
  EXPECT_EQ(count(d1.by_kind, "l2update", "ETH-USD"), 1U);
  EXPECT_EQ(count(d1.by_kind, "subscriptions", ""), 1U);
  // The totals add the days up.
  EXPECT_EQ(r.total.frames, 16U);
  EXPECT_EQ(count(r.total.by_kind, "match", "BTC-USD"), 3U);
  EXPECT_EQ(count(r.total.by_kind, "heartbeat", "BTC-USD"), 2U);
  EXPECT_EQ(dantes::count_kind(r.total.by_kind, "l2update"), 3U);
  EXPECT_EQ(r.total.bytes, r.files[0].bytes + r.files[1].bytes);
}

TEST(capture_inspect, times_and_longest_gap) {
  const auto r = inspect("full");
  EXPECT_EQ(dantes::format_recv_time(dantes::testing::req(r.files[0].first_recv_ns)),
            "2026-12-01T00:00:00.000000000Z");
  EXPECT_EQ(dantes::format_recv_time(dantes::testing::req(r.files[0].last_recv_ns)),
            "2026-12-01T00:00:06.000000000Z");
  EXPECT_EQ(r.files[0].longest_gap_ns, 2'000'000'000);  // 4 s to 6 s
  EXPECT_EQ(r.files[1].longest_gap_ns, 2'000'000'000);  // gaps are not measured across files
  EXPECT_EQ(dantes::testing::req(r.total.first_recv_ns),
            dantes::testing::req(r.files[0].first_recv_ns));
  EXPECT_EQ(dantes::testing::req(r.total.last_recv_ns),
            dantes::testing::req(r.files[1].last_recv_ns));
  EXPECT_EQ(dantes::format_recv_time(1'796'083'200'123'456'789LL),
            "2026-12-01T00:00:00.123456789Z");
}

TEST(capture_inspect, a_complete_capture_has_no_warnings) {
  const auto r = inspect("full");
  EXPECT_TRUE(dantes::capture_warnings(r.total).empty());
  EXPECT_EQ(r.total.recv_out_of_order, 0U);
}

TEST(capture_inspect, bars_only_capture_warns_about_l2_and_ticker) {
  const auto r = inspect("bars_only");
  EXPECT_EQ(dantes::capture_warnings(r.total),
            (std::vector<std::string>{"no_l2_frames", "no_ticker_frames"}));
}

TEST(capture_inspect, messy_capture_triggers_each_remaining_warning) {
  const auto r = inspect("messy");
  const auto& f = r.files[0];
  EXPECT_EQ(f.frames, 7U);
  EXPECT_EQ(f.recv_out_of_order, 1U);  // 5 s then 3 s
  EXPECT_EQ(f.longest_gap_ns, 7'500'000'000);
  EXPECT_EQ(f.bad_frames, 1U);  // a ticker without its fields
  EXPECT_EQ(count(f.by_kind, "ticker", "BTC-USD"), 4U);
  EXPECT_EQ(count(f.by_kind, "error", ""), 1U);
  EXPECT_EQ(count(f.by_kind, "unknown", ""), 1U);
  EXPECT_EQ(
      dantes::capture_warnings(f),
      (std::vector<std::string>{"bad_frames", "error_frames", "gap_over_5s", "no_heartbeat_frames",
                                "no_l2_frames", "no_match_frames", "recv_not_monotonic"}));
}

TEST(capture_inspect, day_bounds_select_files) {
  const auto r = inspect("full", "2026-12-02", "2026-12-02");
  ASSERT_EQ(r.files.size(), 1U);
  EXPECT_EQ(r.files[0].day, "2026-12-02");
}

TEST(capture_inspect, malformed_line_and_missing_directory_are_errors) {
  const auto bad = dantes::inspect_captures((data_dir / "malformed").string(), {}, {});
  ASSERT_FALSE(bad.has_value());
  EXPECT_NE(bad.error().message.find("2026-12-01.jsonl"), std::string::npos);
  EXPECT_FALSE(dantes::inspect_captures((data_dir / "nope").string(), {}, {}).has_value());
  const temp_dir empty;
  EXPECT_FALSE(dantes::inspect_captures(empty.path().string(), {}, {}).has_value());
}

TEST(capture_inspect, json_has_sorted_keys_and_is_repeatable) {
  const auto a = inspect("messy");
  const auto b = inspect("messy");
  const std::string line = dantes::to_json_text(dantes::summary_json(a));
  EXPECT_EQ(line, dantes::to_json_text(dantes::summary_json(b)));
  EXPECT_LT(line.find("\"bad_frames\""), line.find("\"bytes\""));
  EXPECT_LT(line.find("\"bytes\""), line.find("\"type\""));
  const auto parsed = dantes::parse_json(line);
  ASSERT_TRUE(parsed.has_value());
  EXPECT_EQ(parsed.value().find("longest_gap_s")->as_number(), 7.5);
  EXPECT_EQ(parsed.value().find("warnings")->as_array().size(), 7U);
  EXPECT_EQ(parsed.value().find("products")->as_array().size(), 1U);
}

// ---- CLI -------------------------------------------------------------------------------------

struct outcome {
  int exit_code = -1;
  std::string out;
  std::string err;
};

outcome run_inspect(const fs::path& scratch, const std::vector<std::string>& args) {
  std::vector<std::string> storage{DANTES_BARS_EXE, "inspect"};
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

std::string dir_arg(const std::string& name) { return (data_dir / name).string(); }

TEST(capture_inspect, cli_prints_file_lines_then_summary_and_is_byte_identical) {
  const temp_dir tmp;
  const auto a = run_inspect(tmp.path(), {"--captures", dir_arg("full")});
  EXPECT_EQ(a.exit_code, 0) << a.err;
  std::istringstream in(a.out);
  std::vector<std::string> lines;
  for (std::string line; std::getline(in, line);) lines.push_back(line);
  ASSERT_EQ(lines.size(), 3U);
  EXPECT_EQ(dantes::parse_json(lines[0]).value().find("day")->as_string(), "2026-12-01");
  EXPECT_EQ(dantes::parse_json(lines[1]).value().find("type")->as_string(), "file");
  const auto summary = dantes::parse_json(lines[2]).value();
  EXPECT_EQ(summary.find("type")->as_string(), "summary");
  EXPECT_EQ(summary.find("files")->as_int(), 2);
  EXPECT_TRUE(summary.find("warnings")->as_array().empty());
  const auto b = run_inspect(tmp.path(), {"--captures", dir_arg("full")});
  EXPECT_EQ(a.out, b.out);
}

TEST(capture_inspect, cli_require_exit_codes) {
  const temp_dir tmp;
  const auto all = run_inspect(
      tmp.path(), {"--captures", dir_arg("full"), "--require", "match,ticker,l2,heartbeat"});
  EXPECT_EQ(all.exit_code, 0) << all.err;
  const auto missing = run_inspect(
      tmp.path(), {"--captures", dir_arg("bars_only"), "--require", "match,ticker,l2,heartbeat"});
  EXPECT_EQ(missing.exit_code, 1);
  EXPECT_NE(missing.err.find("l2"), std::string::npos);
  EXPECT_NE(missing.out.find("\"summary\""), std::string::npos);  // still printed
  const auto bars =
      run_inspect(tmp.path(), {"--captures", dir_arg("bars_only"), "--require", "match,heartbeat"});
  EXPECT_EQ(bars.exit_code, 0) << bars.err;
  // Without --require, warnings do not change the exit code.
  EXPECT_EQ(run_inspect(tmp.path(), {"--captures", dir_arg("messy")}).exit_code, 0);
}

TEST(capture_inspect, cli_exit_codes_for_bad_arguments_and_unreadable_captures) {
  const temp_dir tmp;
  EXPECT_EQ(run_inspect(tmp.path(), {}).exit_code, 2);
  EXPECT_EQ(run_inspect(tmp.path(), {"--captures", dir_arg("full"), "--bogus", "x"}).exit_code, 2);
  EXPECT_EQ(run_inspect(tmp.path(), {"--captures", dir_arg("full"), "--require", "match,l2update"})
                .exit_code,
            2);
  EXPECT_EQ(run_inspect(tmp.path(), {"--captures", dir_arg("full"), "--first-day", "yesterday"})
                .exit_code,
            2);
  const auto missing = run_inspect(tmp.path(), {"--captures", dir_arg("nope")});
  EXPECT_EQ(missing.exit_code, 3);
  EXPECT_FALSE(missing.err.empty());
  const auto bad = run_inspect(tmp.path(), {"--captures", dir_arg("malformed")});
  EXPECT_EQ(bad.exit_code, 3);
  EXPECT_NE(bad.err.find("2026-12-01.jsonl"), std::string::npos) << bad.err;
  EXPECT_NE(bad.err.find("malformed"), std::string::npos) << bad.err;
}

// Every `dantes-bars inspect ...` example in docs/capture.md must be accepted by the CLI (run here
// against the `full` capture, so --require passes too).
TEST(capture_inspect, doc_examples_match_the_cli) {
  std::istringstream doc(slurp(fs::path(DANTES_DOCS_DIR) / "capture.md"));
  const temp_dir tmp;
  int examples = 0;
  for (std::string line; std::getline(doc, line);) {
    if (!line.starts_with("dantes-bars inspect ")) continue;
    std::istringstream words(line.substr(std::string("dantes-bars inspect ").size()));
    std::vector<std::string> args;
    for (std::string w; words >> w;) {
      if (w == "|" || w == "#") break;  // a pipe or a trailing comment
      args.push_back(w);
    }
    for (std::size_t i = 0; i + 1 < args.size(); ++i) {
      if (args[i] == "--captures") args[i + 1] = dir_arg("full");
    }
    const auto result = run_inspect(tmp.path(), args);
    EXPECT_EQ(result.exit_code, 0) << line << "\n" << result.err;
    ++examples;
  }
  EXPECT_GE(examples, 3);
}

}  // namespace
