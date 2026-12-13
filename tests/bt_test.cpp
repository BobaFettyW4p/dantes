// End-to-end tests of the dantes-bt binary: real bar store, real manifest, real process.
#include <fcntl.h>
#include <gtest/gtest.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "dantes/bar_store.hpp"
#include "dantes/json.hpp"
#include "dantes/manifest.hpp"

extern char** environ;  // NOLINT

#include "test_support.hpp"

using namespace dantes;
using dantes::testing::temp_dir;

namespace {

namespace fs = std::filesystem;

constexpr std::int64_t sec_ns = 1'000'000'000;
constexpr std::int64_t jan1 = 1'704'067'200LL * sec_ns;  // 2024-01-01T00:00:00Z
constexpr int n_minutes = 600;

struct run_outcome {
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

// Runs dantes-bt with `args`; stderr goes to a file under `scratch`.
run_outcome run_bt(const fs::path& scratch, const std::vector<std::string>& args) {
  std::vector<std::string> storage{DANTES_BT_EXE};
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
  const int rc = ::posix_spawn(&pid, DANTES_BT_EXE, &actions, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  run_outcome out;
  if (rc != 0) {
    out.err = "spawn failed";
    return out;
  }
  int status = 0;
  ::waitpid(pid, &status, 0);
  out.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
  out.err = slurp(err_path);
  return out;
}

// A deterministic price path with trends, so sma_cross trades several times.
void write_bars(const fs::path& root, const std::string& product = "BTC-USD") {
  std::vector<Bar> bars;
  for (std::int64_t i = 0; i < n_minutes; ++i) {
    const auto t = static_cast<double>(i);
    const double price = 40'000.0 + 800.0 * std::sin(t / 40.0) + t;
    const auto close = static_cast<fixed>(std::llround(price * 100.0)) * 1'000'000;
    const fixed open = i == 0 ? close : bars.back().close;
    bars.push_back(Bar{jan1 + i * 60 * sec_ns, open, std::max(open, close) + 1'000'000,
                       std::min(open, close) - 1'000'000, close, 3 * kFixedOne});
  }
  const auto store = make_binary_bar_store(root);
  const auto w = store->write(BarKey{product, std::chrono::seconds(60)}, bars);
  ASSERT_TRUE(w.has_value()) << w.error().message;
}

std::string manifest_line(const std::string& run_id, const std::string& strategy,
                          const std::string& params, const fs::path& data_root,
                          const std::string& product = "BTC-USD") {
  return R"({"run_id":")" + run_id + R"(","strategy":")" + strategy + R"(","params":)" + params +
         R"(,"product":")" + product +
         R"(","bar":"1m","start":"2024-01-01T00:00:00Z","end":"2024-01-02T00:00:00Z",)"
         R"("fees_bps":60,"slippage_bps":5,"initial_cash":"10000","allow_short":false,)"
         R"("data_root":")" +
         data_root.string() + R"("})";
}

// ---- the documented schema, read from docs/result-schema.md ----

struct field {
  std::string key;
  std::string type;
};

std::string trim(const std::string& s) {
  const auto a = s.find_first_not_of(" \t`");
  if (a == std::string::npos) return "";
  return s.substr(a, s.find_last_not_of(" \t`") - a + 1);
}

// The (key, type) rows of the table under the heading line `heading`. Rows are recognised by a
// backticked first cell; the manifest table has a "Required" column after the type.
std::vector<field> documented_fields(const std::string& heading) {
  std::ifstream in(std::string(DANTES_DOCS_DIR) + "/result-schema.md");
  EXPECT_TRUE(in.good());
  std::vector<field> rows;
  std::string line;
  bool inside = false;
  while (std::getline(in, line)) {
    if (line.starts_with("#")) inside = line == heading;
    if (!inside || !line.starts_with("| `")) continue;
    std::vector<std::string> cells;
    std::stringstream ss(line.substr(1));
    std::string cell;
    while (std::getline(ss, cell, '|')) cells.push_back(trim(cell));
    if (cells.size() >= 2) rows.push_back({cells[0], cells[1]});
  }
  return rows;
}

bool has_type(const json& v, const std::string& type) {
  if (type == "integer") return v.is_int();
  if (type == "number") return v.is_number();
  if (type == "string") return v.is_string();
  if (type == "object") return v.is_object();
  if (type == "boolean") return v.is_bool();
  return false;
}

// Every documented key present with the documented type, and nothing undocumented.
void expect_matches_schema(const json& obj, const std::vector<field>& schema,
                           const std::string& what) {
  ASSERT_TRUE(obj.is_object()) << what;
  ASSERT_FALSE(schema.empty()) << "no documented fields for " << what;
  for (const field& f : schema) {
    const json* v = obj.find(f.key);
    ASSERT_NE(v, nullptr) << what << ": missing '" << f.key << "'";
    EXPECT_TRUE(has_type(*v, f.type)) << what << ": '" << f.key << "' is not " << f.type;
  }
  for (const auto& [key, v] : obj.as_object()) {
    bool documented = false;
    for (const field& f : schema) documented = documented || f.key == key;
    EXPECT_TRUE(documented) << what << ": undocumented key '" << key << "'";
  }
}

json read_result(const fs::path& results, std::size_t index) {
  const std::string text = slurp(results / (std::to_string(index) + ".json"));
  EXPECT_FALSE(text.empty()) << "no result for index " << index;
  EXPECT_EQ(text.back(), '\n');
  auto doc = parse_json(text);
  EXPECT_TRUE(doc.has_value()) << text;
  return doc ? doc.value() : json();
}

struct bt_env {
  temp_dir dir;
  fs::path data = dir.path() / "bars";
  fs::path manifest = dir.path() / "m.jsonl";
  fs::path results = dir.path() / "results";

  [[nodiscard]] std::vector<std::string> args(std::size_t index, bool csv = false) const {
    std::vector<std::string> a{"--manifest",          manifest.string(), "--index",
                               std::to_string(index), "--results",       results.string()};
    if (csv) a.emplace_back("--equity-csv");
    return a;
  }
  [[nodiscard]] run_outcome run(std::size_t index, bool csv = false) const {
    return run_bt(dir.path(), args(index, csv));
  }
  void write_manifest(const std::vector<std::string>& lines) const {
    std::string text;
    for (const auto& l : lines) text += l + "\n";
    spit(manifest, text);
  }
  [[nodiscard]] std::vector<std::string> leftovers() const {
    std::vector<std::string> tmp;
    if (!fs::exists(results)) return tmp;
    for (const auto& e : fs::directory_iterator(results)) {
      if (e.path().extension() == ".tmp") tmp.push_back(e.path().filename().string());
    }
    return tmp;
  }
};

void expect_error_result(const bt_env& env, std::size_t index, const std::string& needle,
                         const run_outcome& out) {
  EXPECT_EQ(out.exit_code, 1) << out.err;
  EXPECT_NE(out.err.find(needle), std::string::npos) << "stderr: " << out.err;
  const json doc = read_result(env.results, index);
  EXPECT_EQ(doc.find("status")->as_string(), "error");
  EXPECT_EQ(doc.find("index")->as_int(), static_cast<std::int64_t>(index));
  const json* error = doc.find("error");
  ASSERT_NE(error, nullptr);
  EXPECT_NE(error->as_string().find(needle), std::string::npos) << error->as_string();
  EXPECT_EQ(doc.find("metrics"), nullptr);
  EXPECT_TRUE(env.leftovers().empty());
}

}  // namespace

TEST(bt_e2e, three_runs_validate_against_documented_schema) {
  const bt_env env;
  write_bars(env.data);
  const std::vector<std::string> lines = {
      manifest_line("sweep-0000", "sma_cross", R"({"fast":5,"slow":20})", env.data),
      manifest_line("sweep-0001", "sma_cross", R"({"fast":10,"slow":50})", env.data),
      manifest_line("sweep-0002", "sma_cross", R"({"fast":3,"slow":9})", env.data)};
  env.write_manifest(lines);

  const auto ok_schema = documented_fields("### Result: ok");
  const auto metric_schema = documented_fields("### Metrics");
  const auto manifest_schema = documented_fields("## Manifest");
  ASSERT_EQ(ok_schema.size(), 8U);
  ASSERT_EQ(metric_schema.size(), 10U);

  std::vector<double> returns;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const auto out = env.run(i);
    ASSERT_EQ(out.exit_code, 0) << out.err;
    EXPECT_TRUE(env.leftovers().empty());

    const json doc = read_result(env.results, i);
    expect_matches_schema(doc, ok_schema, "result " + std::to_string(i));
    expect_matches_schema(*doc.find("metrics"), metric_schema, "metrics " + std::to_string(i));
    EXPECT_EQ(doc.find("schema_version")->as_int(), 1);
    EXPECT_EQ(doc.find("status")->as_string(), "ok");
    EXPECT_EQ(doc.find("index")->as_int(), static_cast<std::int64_t>(i));
    EXPECT_EQ(doc.find("run_id")->as_string(), "sweep-000" + std::to_string(i));
    EXPECT_EQ(doc.find("n_bars")->as_int(), n_minutes);
    EXPECT_FALSE(doc.find("dantes_version")->as_string().empty());

    // The manifest echo is the input line, and the documented manifest fields cover the input.
    EXPECT_EQ(to_json_text(*doc.find("manifest")), to_json_text(parse_json(lines[i]).value()));
    for (const auto& [key, value] : doc.find("manifest")->as_object()) {
      bool documented = false;
      for (const field& f : manifest_schema) documented = documented || f.key == key;
      EXPECT_TRUE(documented) << "manifest key '" << key << "' is not documented";
    }

    const json& metrics = *doc.find("metrics");
    for (const auto& [key, value] : metrics.as_object()) {
      if (value.is_double()) EXPECT_TRUE(std::isfinite(value.as_number())) << key;
    }
    EXPECT_GT(metrics.find("trades")->as_int(), 0) << "path should make sma_cross trade";
    returns.push_back(metrics.find("total_return")->as_number());
  }
  // Different parameters really ran different backtests.
  EXPECT_NE(returns[0], returns[1]);
  EXPECT_NE(returns[0], returns[2]);
}

TEST(bt_e2e, documented_error_schema) {
  const bt_env env;
  write_bars(env.data);
  env.write_manifest({manifest_line("x", "nope", "{}", env.data)});
  ASSERT_EQ(env.run(0).exit_code, 1);
  const json doc = read_result(env.results, 0);
  expect_matches_schema(doc, documented_fields("### Result: error"), "error result");
}

TEST(bt_e2e, runs_breakout_and_mean_reversion_from_manifest_lines) {
  const bt_env env;
  write_bars(env.data);
  env.write_manifest(
      {manifest_line("b", "breakout", R"({"lookback":30,"exit_lookback":10})", env.data),
       manifest_line("m", "mean_reversion",
                     R"({"window":30,"entry_z":1.5,"exit_z":0.25,"allow_short":0})", env.data),
       manifest_line("bad", "breakout", R"({"lookback":30})", env.data)});
  for (std::size_t i = 0; i < 2; ++i) {
    ASSERT_EQ(env.run(i).exit_code, 0) << i;
    const json doc = read_result(env.results, i);
    EXPECT_EQ(doc.find("status")->as_string(), "ok");
    EXPECT_GT(doc.find("metrics")->find("trades")->as_int(), 0) << i;
  }
  EXPECT_EQ(env.run(2).exit_code, 1);
}

TEST(bt_determinism, same_index_twice_is_byte_identical) {
  const bt_env env;
  write_bars(env.data);
  env.write_manifest({manifest_line("a", "sma_cross", R"({"fast":5,"slow":20})", env.data)});

  ASSERT_EQ(env.run(0, true).exit_code, 0);
  const std::string json_1 = slurp(env.results / "0.json");
  const std::string csv_1 = slurp(env.results / "0.equity.csv");
  ASSERT_FALSE(json_1.empty());
  fs::remove(env.results / "0.json");
  fs::remove(env.results / "0.equity.csv");

  ASSERT_EQ(env.run(0, true).exit_code, 0);
  EXPECT_EQ(slurp(env.results / "0.json"), json_1);
  EXPECT_EQ(slurp(env.results / "0.equity.csv"), csv_1);

  // A rerun over the existing file (a requeued task) also gives the same bytes.
  ASSERT_EQ(env.run(0, true).exit_code, 0);
  EXPECT_EQ(slurp(env.results / "0.json"), json_1);
}

TEST(bt_equity_csv, one_row_per_bar_and_only_on_request) {
  const bt_env env;
  write_bars(env.data);
  env.write_manifest({manifest_line("a", "sma_cross", R"({"fast":5,"slow":20})", env.data)});
  ASSERT_EQ(env.run(0).exit_code, 0);
  EXPECT_FALSE(fs::exists(env.results / "0.equity.csv"));

  ASSERT_EQ(env.run(0, true).exit_code, 0);
  const std::string csv = slurp(env.results / "0.equity.csv");
  EXPECT_EQ(csv.rfind("ts_open_ns,cash,position,equity\n", 0), 0U);
  EXPECT_EQ(std::count(csv.begin(), csv.end(), '\n'), n_minutes + 1);
  EXPECT_NE(csv.find("\n" + std::to_string(jan1) + ",10000,0,10000\n"), std::string::npos);
}

TEST(bt_errors, index_past_the_end) {
  const bt_env env;
  write_bars(env.data);
  env.write_manifest({manifest_line("a", "sma_cross", R"({"fast":5,"slow":20})", env.data)});
  const auto out = env.run(3);
  expect_error_result(env, 3, "index 3 out of range", out);
  EXPECT_NE(out.err.find("1 line(s)"), std::string::npos);
  const json doc = read_result(env.results, 3);
  EXPECT_EQ(doc.find("manifest"), nullptr);
}

TEST(bt_errors, bad_index_syntax_is_a_usage_error) {
  const bt_env env;
  env.write_manifest({"{}"});
  for (const char* bad : {"-1", "abc", "1.5", "", "99999999999999999999999"}) {
    const auto out = run_bt(env.dir.path(), {"--manifest", env.manifest.string(), "--index", bad,
                                             "--results", env.results.string()});
    EXPECT_EQ(out.exit_code, 2) << "index '" << bad << "'";
    EXPECT_NE(out.err.find("bad --index"), std::string::npos) << out.err;
  }
  EXPECT_FALSE(fs::exists(env.results));
}

TEST(bt_errors, usage_errors) {
  const bt_env env;
  EXPECT_EQ(run_bt(env.dir.path(), {}).exit_code, 2);
  EXPECT_EQ(run_bt(env.dir.path(), {"--bogus"}).exit_code, 2);
  EXPECT_EQ(run_bt(env.dir.path(), {"--manifest", "m", "--index"}).exit_code, 2);
  EXPECT_EQ(run_bt(env.dir.path(), {"--manifest", "m", "--index", "0"}).exit_code, 2);
  EXPECT_EQ(run_bt(env.dir.path(), {"--help"}).exit_code, 0);
}

TEST(bt_errors, malformed_line) {
  const bt_env env;
  write_bars(env.data);
  env.write_manifest({"{this is not json", R"({"run_id":"a","strategy":"sma_cross"})",
                      manifest_line("ok", "sma_cross", R"({"fast":5,"slow":20})", env.data)});
  expect_error_result(env, 0, "bad manifest line: invalid JSON", env.run(0));
  expect_error_result(env, 1, "missing field 'product'", env.run(1));
  EXPECT_EQ(env.run(2).exit_code, 0);  // the good line still runs
}

TEST(bt_errors, missing_manifest_file) {
  const bt_env env;
  expect_error_result(env, 0, "cannot open manifest", env.run(0));
}

TEST(bt_errors, unknown_strategy) {
  const bt_env env;
  write_bars(env.data);
  env.write_manifest({manifest_line("a", "moon_phase", "{}", env.data)});
  expect_error_result(env, 0, "unknown strategy: moon_phase", env.run(0));
  const json doc = read_result(env.results, 0);
  EXPECT_EQ(doc.find("run_id")->as_string(), "a");  // the line parsed, so run_id is known
  EXPECT_NE(doc.find("manifest"), nullptr);
}

TEST(bt_errors, invalid_strategy_parameters) {
  const bt_env env;
  write_bars(env.data);
  env.write_manifest(
      {manifest_line("a", "sma_cross", R"({"fast":5})", env.data),
       manifest_line("b", "sma_cross", R"({"fast":2.5,"slow":9})", env.data),
       manifest_line("c", "sma_cross", R"({"fast":5,"slow":20,"extra":1})", env.data)});
  expect_error_result(env, 0, "missing parameter 'slow'", env.run(0));
  expect_error_result(env, 1, "'fast' must be an integer", env.run(1));
  expect_error_result(env, 2, "unknown parameter 'extra'", env.run(2));
}

TEST(bt_errors, missing_data) {
  const bt_env env;
  write_bars(env.data);  // BTC-USD only
  env.write_manifest(
      {manifest_line("no-product", "sma_cross", R"({"fast":5,"slow":20})", env.data, "ETH-USD"),
       manifest_line("no-root", "sma_cross", R"({"fast":5,"slow":20})",
                     env.dir.path() / "absent")});
  auto out = env.run(0);
  expect_error_result(env, 0, "no bars for ETH-USD 1m", out);
  expect_error_result(env, 1, "no bars for BTC-USD 1m", env.run(1));
}

TEST(bt_errors, range_outside_the_stored_bars) {
  const bt_env env;
  write_bars(env.data);
  env.write_manifest({R"({"run_id":"late","strategy":"sma_cross","params":{"fast":5,"slow":20},)"
                      R"("product":"BTC-USD","bar":"1m","start":"2024-03-01T00:00:00Z",)"
                      R"("end":"2024-03-02T00:00:00Z","initial_cash":"10000","data_root":")" +
                      env.data.string() + R"("})"});
  expect_error_result(env, 0, "no bars for BTC-USD", env.run(0));
}

TEST(bt_errors, error_result_replaces_a_previous_ok_result) {
  const bt_env env;
  write_bars(env.data);
  env.write_manifest({manifest_line("a", "sma_cross", R"({"fast":5,"slow":20})", env.data)});
  ASSERT_EQ(env.run(0).exit_code, 0);
  fs::remove_all(env.data);
  expect_error_result(env, 0, "no bars", env.run(0));
}
