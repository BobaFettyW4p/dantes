#include "dantes/result_writer.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>

#include "test_support.hpp"

using namespace dantes;
using namespace dantes::testing;

namespace {

namespace fs = std::filesystem;

std::string slurp(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

Manifest sample_manifest() {
  const auto m = parse_manifest_line(
      R"({"run_id":"r1","strategy":"sma_cross","params":{"fast":2,"slow":3},"product":"BTC-USD",)"
      R"("bar":"1m","start":"2024-01-01T00:00:00Z","end":"2024-01-02T00:00:00Z",)"
      R"("initial_cash":"1000","data_root":"/x"})");
  EXPECT_TRUE(m.has_value());
  return m.value();
}

RunResult sample_run() {
  RunResult r;
  r.equity_curve = {{1'000, fx(1000), 0, fx(1000)}, {2'000, fx(900), 1'000'000, 1'000'050'000'000}};
  r.metrics.total_return = 0.05;
  r.metrics.sharpe = 1.0 / 3.0;
  r.metrics.trades = 4;
  return r;
}

}  // namespace

TEST(result_json, doubles_use_fixed_percent_10g) {
  EXPECT_EQ(to_json_text(json(1.0 / 3.0)), "0.3333333333");
  EXPECT_EQ(to_json_text(json(60.0)), "60");
  EXPECT_EQ(to_json_text(json(1e-11)), "1e-11");
  EXPECT_EQ(to_json_text(json(123456789012.0)), "1.23456789e+11");
  EXPECT_EQ(to_json_text(json(-0.0)), "0");
  EXPECT_EQ(to_json_text(json(std::nan(""))), "null");
  EXPECT_EQ(to_json_text(json(std::numeric_limits<double>::infinity())), "null");
}

TEST(result_json, integers_print_exactly) {
  EXPECT_EQ(to_json_text(json(std::int64_t{9'007'199'254'740'993})), "9007199254740993");
  EXPECT_EQ(to_json_text(json(std::size_t{525600})), "525600");
  EXPECT_EQ(to_json_text(json(-7)), "-7");
}

TEST(result_json, keys_are_sorted_and_strings_escaped) {
  json::object o;
  o["b"] = 1;
  o["a"] = std::string("q\"\\\n\t\x01");
  o["c"] = json::array{json(true), json(), json(2.5)};
  EXPECT_EQ(to_json_text(json(o)), R"({"a":"q\"\\\n\t\u0001","b":1,"c":[true,null,2.5]})");
}

TEST(result_json, parse_round_trips_and_rejects_bad_input) {
  const std::string text = R"({"a":[1,2.5,"x",null,true],"b":{"c":-3}})";
  const auto doc = parse_json(text);
  ASSERT_TRUE(doc.has_value());
  EXPECT_EQ(to_json_text(doc.value()), text);
  EXPECT_TRUE(doc.value().find("a")->as_array()[0].is_int());
  EXPECT_TRUE(doc.value().find("a")->as_array()[1].is_double());
  EXPECT_EQ(doc.value().find("missing"), nullptr);
  EXPECT_FALSE(parse_json("{").has_value());
  EXPECT_FALSE(parse_json(R"({"a":1,"a":2})").has_value());
  EXPECT_FALSE(parse_json("123456789012345678901234567890").has_value());
  EXPECT_FALSE(parse_json(std::string(100, '[') + std::string(100, ']')).has_value());
}

TEST(result_writer_doc, ok_result_layout) {
  const Manifest m = sample_manifest();
  const json doc = make_ok_result(7, m, sample_run());
  const std::string text = to_json_text(doc);
  EXPECT_EQ(text.find("\"cagr\""), text.find("\"metrics\":{") + 11);  // sorted: cagr is first
  ASSERT_NE(doc.find("schema_version"), nullptr);
  EXPECT_EQ(doc.find("schema_version")->as_int(), 1);
  EXPECT_EQ(doc.find("index")->as_int(), 7);
  EXPECT_EQ(doc.find("status")->as_string(), "ok");
  EXPECT_EQ(doc.find("run_id")->as_string(), "r1");
  EXPECT_EQ(doc.find("n_bars")->as_int(), 2);
  EXPECT_EQ(doc.find("dantes_version")->as_string(), std::string(dantes_version()));
  EXPECT_EQ(to_json_text(*doc.find("manifest")), to_json_text(m.raw));
  const json& metrics = *doc.find("metrics");
  EXPECT_EQ(metrics.find("trades")->as_int(), 4);
  EXPECT_EQ(to_json_text(*metrics.find("sharpe")), "0.3333333333");
  // No timestamps or durations anywhere.
  for (const char* banned : {"time", "date", "duration", "elapsed", "wall"}) {
    EXPECT_EQ(text.find(banned), std::string::npos) << banned;
  }
}

TEST(result_writer_doc, error_result_with_and_without_manifest) {
  const Manifest m = sample_manifest();
  const json with_m = make_error_result(3, "boom", &m);
  EXPECT_EQ(with_m.find("status")->as_string(), "error");
  EXPECT_EQ(with_m.find("error")->as_string(), "boom");
  EXPECT_EQ(with_m.find("run_id")->as_string(), "r1");
  EXPECT_NE(with_m.find("manifest"), nullptr);
  EXPECT_EQ(with_m.find("metrics"), nullptr);

  const json bare = make_error_result(3, "boom", nullptr);
  EXPECT_EQ(to_json_text(bare), std::string("{\"dantes_version\":\"") +
                                    std::string(dantes_version()) +
                                    "\",\"error\":\"boom\",\"index\":3,\"schema_version\":1,"
                                    "\"status\":\"error\"}");
}

TEST(result_writer_csv, equity_rows) {
  EXPECT_EQ(make_equity_csv(sample_run()),
            "ts_open_ns,cash,position,equity\n1000,1000,0,1000\n2000,900,0.01,10000.5\n");
}

TEST(result_writer_file, writes_atomically_and_replaces) {
  const temp_dir dir;
  const fs::path out = dir.path() / "nested" / "results";
  ASSERT_TRUE(write_file_atomic(out, "5.json", "first\n").has_value());
  EXPECT_EQ(slurp(out / "5.json"), "first\n");
  ASSERT_TRUE(write_file_atomic(out, "5.json", "second\n").has_value());
  EXPECT_EQ(slurp(out / "5.json"), "second\n");
  EXPECT_FALSE(fs::exists(out / "5.json.tmp"));
}

TEST(result_writer_file, a_stale_tmp_file_is_overwritten) {
  const temp_dir dir;
  { std::ofstream(dir.path() / "2.json.tmp") << "half writ"; }
  ASSERT_TRUE(write_result(dir.path(), 2, json(json::object{{"k", json(1)}})).has_value());
  EXPECT_EQ(slurp(dir.path() / "2.json"), "{\"k\":1}\n");
  EXPECT_FALSE(fs::exists(dir.path() / "2.json.tmp"));
}

TEST(result_writer_file, reports_unwritable_directory) {
  const temp_dir dir;
  { std::ofstream(dir.path() / "file") << "x"; }
  const auto r = write_file_atomic(dir.path() / "file" / "sub", "0.json", "x");
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ErrorCode::io);
}
