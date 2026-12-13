// End-to-end tests of the dantes-aggregate binary on hand-written result files.
#include <fcntl.h>
#include <gtest/gtest.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "test_support.hpp"

extern char** environ;  // NOLINT

using dantes::testing::temp_dir;

namespace {

namespace fs = std::filesystem;

struct outcome {
  int exit_code = -1;
  std::string err;
};

std::string slurp(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

void spit(const fs::path& p, const std::string& text) {
  std::ofstream out(p, std::ios::binary);
  out << text;
}

outcome run_aggregate(const fs::path& scratch, const std::vector<std::string>& args) {
  std::vector<std::string> storage{DANTES_AGGREGATE_EXE};
  storage.insert(storage.end(), args.begin(), args.end());
  std::vector<char*> argv;
  argv.reserve(storage.size() + 1);
  for (auto& s : storage) argv.push_back(s.data());
  argv.push_back(nullptr);

  const std::string err_path = (scratch / "stderr.txt").string();
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, err_path.c_str(),
                                   O_WRONLY | O_CREAT | O_TRUNC, 0644);
  posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
  pid_t pid = 0;
  const int rc = ::posix_spawn(&pid, DANTES_AGGREGATE_EXE, &actions, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  outcome out;
  if (rc != 0) return out;
  int status = 0;
  ::waitpid(pid, &status, 0);
  out.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
  out.err = slurp(err_path);
  return out;
}

// A result file as dantes-bt writes it (sorted keys, compact).
std::string ok_result(int index, const std::string& strategy, const std::string& params,
                      const std::string& metrics) {
  return R"({"dantes_version":"abc","index":)" + std::to_string(index) +
         R"(,"manifest":{"bar":"1m","data_root":"/data","end":"2025-01-01T00:00:00Z","fees_bps":60,)"
         R"("initial_cash":"10000","params":)" +
         params + R"(,"product":"BTC-USD","run_id":"r)" + std::to_string(index) +
         R"(","slippage_bps":5,"start":"2024-01-01T00:00:00Z","strategy":")" + strategy +
         R"("},"metrics":)" + metrics + R"(,"n_bars":10,"run_id":"r)" + std::to_string(index) +
         R"(","schema_version":1,"status":"ok"})" + "\n";
}

constexpr const char* sma_metrics = R"({"sharpe":1.5,"total_return":0.25,"trades":4})";

}  // namespace

TEST(Aggregate, FullSet) {
  temp_dir dir;
  const auto res = dir.path() / "res";
  fs::create_directories(res);
  for (int i = 2; i >= 0; --i) {
    spit(res / (std::to_string(i) + ".json"),
         ok_result(i, "sma_cross", R"({"fast":10,"slow":50})", sma_metrics));
  }
  spit(res / "0.equity.csv", "ignored");
  const auto r = run_aggregate(dir.path(), {"--results", res.string(), "--expect", "3"});
  EXPECT_EQ(r.exit_code, 0) << r.err;
  EXPECT_FALSE(fs::exists(res / "missing.txt"));
  const std::string csv = slurp(res / "summary.csv");
  const std::string header =
      "index,run_id,strategy,params.fast,params.slow,product,bar,start,end,fees_bps,"
      "slippage_bps,status,sharpe,total_return,trades\n";
  const std::string row =
      "BTC-USD,1m,2024-01-01T00:00:00Z,2025-01-01T00:00:00Z,60,5,ok,1.5,0.25,4\n";
  EXPECT_EQ(csv, header + "0,r0,sma_cross,10,50," + row + "1,r1,sma_cross,10,50," + row +
                     "2,r2,sma_cross,10,50," + row);
}

TEST(Aggregate, MissingIndexWritesListAndStillWritesCsv) {
  temp_dir dir;
  const auto res = dir.path() / "res";
  fs::create_directories(res);
  spit(res / "0.json", ok_result(0, "sma_cross", R"({"fast":1})", sma_metrics));
  spit(res / "3.json", ok_result(3, "sma_cross", R"({"fast":1})", sma_metrics));
  const auto out = dir.path() / "out" / "s.csv";
  const auto r = run_aggregate(dir.path(),
                               {"--results", res.string(), "--expect", "5", "--out", out.string()});
  EXPECT_EQ(r.exit_code, 1);
  EXPECT_NE(r.err.find("3 missing: 1 2 4"), std::string::npos) << r.err;
  EXPECT_EQ(slurp(out.parent_path() / "missing.txt"), "1\n2\n4\n");
  const std::string csv = slurp(out);
  EXPECT_NE(csv.find("\n0,r0,"), std::string::npos);
  EXPECT_NE(csv.find("\n3,r3,"), std::string::npos);

  // A later complete run removes the stale list.
  for (int i : {1, 2, 4}) {
    spit(res / (std::to_string(i) + ".json"),
         ok_result(i, "sma_cross", R"({"fast":1})", sma_metrics));
  }
  const auto r2 = run_aggregate(
      dir.path(), {"--results", res.string(), "--expect", "5", "--out", out.string()});
  EXPECT_EQ(r2.exit_code, 0) << r2.err;
  EXPECT_FALSE(fs::exists(out.parent_path() / "missing.txt"));
}

TEST(Aggregate, ErrorResultMakesExitNonzero) {
  temp_dir dir;
  const auto res = dir.path() / "res";
  fs::create_directories(res);
  spit(res / "0.json", ok_result(0, "sma_cross", R"({"fast":1})", sma_metrics));
  spit(
      res / "1.json",
      R"({"dantes_version":"abc","error":"no bars, in range","index":1,"schema_version":1,"status":"error"})"
      "\n");
  spit(res / "2.json", "{not json");
  const auto r = run_aggregate(dir.path(), {"--results", res.string(), "--expect", "3"});
  EXPECT_EQ(r.exit_code, 1);
  EXPECT_NE(r.err.find("task 1 failed: no bars, in range"), std::string::npos) << r.err;
  EXPECT_NE(r.err.find("task 2 failed: invalid JSON"), std::string::npos) << r.err;
  const std::string csv = slurp(res / "summary.csv");
  EXPECT_NE(csv.find("\n1,,,,,,,,,,error,,,\n"), std::string::npos) << csv;
  EXPECT_NE(csv.find("\n2,,,,,,,,,,error,,,\n"), std::string::npos) << csv;
  EXPECT_FALSE(fs::exists(res / "missing.txt"));
}

TEST(Aggregate, HeterogeneousParamKeysAreUnionedAndSorted) {
  temp_dir dir;
  const auto res = dir.path() / "res";
  fs::create_directories(res);
  spit(res / "0.json", ok_result(0, "sma_cross", R"({"slow":50,"fast":10})", sma_metrics));
  spit(res / "1.json",
       ok_result(1, "breakout", R"({"lookback":20})", R"({"sharpe":0.5,"zeta":2})"));
  const auto r = run_aggregate(dir.path(), {"--results", res.string(), "--expect", "2"});
  EXPECT_EQ(r.exit_code, 0) << r.err;
  const std::string csv = slurp(res / "summary.csv");
  EXPECT_EQ(csv.substr(0, csv.find('\n')),
            "index,run_id,strategy,params.fast,params.lookback,params.slow,product,bar,start,end,"
            "fees_bps,slippage_bps,status,sharpe,total_return,trades,zeta");
  EXPECT_NE(csv.find("\n0,r0,sma_cross,10,,50,BTC-USD,"), std::string::npos) << csv;
  EXPECT_NE(csv.find(",ok,1.5,0.25,4,\n"), std::string::npos) << csv;
  EXPECT_NE(csv.find("\n1,r1,breakout,,20,,BTC-USD,"), std::string::npos) << csv;
  EXPECT_NE(csv.find(",ok,0.5,,,2\n"), std::string::npos) << csv;
}

TEST(Aggregate, OutputIsByteIdenticalAcrossRuns) {
  temp_dir dir;
  const auto res = dir.path() / "res";
  fs::create_directories(res);
  for (int i = 0; i < 12; ++i) {
    if (i == 5) continue;
    spit(res / (std::to_string(i) + ".json"),
         ok_result(i, i % 2 ? "breakout" : "sma_cross",
                   i % 2 ? R"({"lookback":20})" : R"({"fast":3})", sma_metrics));
  }
  const auto a = dir.path() / "a.csv";
  const auto b = dir.path() / "sub" / "b.csv";
  EXPECT_EQ(
      run_aggregate(dir.path(), {"--results", res.string(), "--expect", "12", "--out", a.string()})
          .exit_code,
      1);
  EXPECT_EQ(
      run_aggregate(dir.path(), {"--results", res.string(), "--expect", "12", "--out", b.string()})
          .exit_code,
      1);
  EXPECT_FALSE(slurp(a).empty());
  EXPECT_EQ(slurp(a), slurp(b));
}

TEST(Aggregate, UnexpectedIndexAndUsageErrors) {
  temp_dir dir;
  const auto res = dir.path() / "res";
  fs::create_directories(res);
  spit(res / "0.json", ok_result(0, "sma_cross", R"({"fast":1})", sma_metrics));
  spit(res / "7.json", ok_result(7, "sma_cross", R"({"fast":1})", sma_metrics));
  const auto r = run_aggregate(dir.path(), {"--results", res.string(), "--expect", "1"});
  EXPECT_EQ(r.exit_code, 1);
  EXPECT_NE(r.err.find("unexpected result index 7"), std::string::npos) << r.err;

  EXPECT_EQ(run_aggregate(dir.path(), {"--results", res.string()}).exit_code, 2);
  EXPECT_EQ(run_aggregate(dir.path(), {"--results", res.string(), "--expect", "x"}).exit_code, 2);
  EXPECT_EQ(
      run_aggregate(dir.path(), {"--results", (res / "nope").string(), "--expect", "1"}).exit_code,
      2);
}
