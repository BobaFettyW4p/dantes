#include "dantes/manifest.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "test_support.hpp"

using namespace dantes;
using dantes::testing::temp_dir;

namespace {

namespace fs = std::filesystem;

const std::string good_line =
    R"({"run_id":"sweep42-0007","strategy":"sma_cross","params":{"fast":10,"slow":50},)"
    R"("product":"BTC-USD","bar":"1m","start":"2024-01-01T00:00:00Z","end":"2025-01-01T00:00:00Z",)"
    R"("fees_bps":60,"slippage_bps":5,"initial_cash":"10000","allow_short":false,)"
    R"("data_root":"/data/bars"})";

// The good line with one top-level member replaced (or, with an empty `value`, removed).
std::string with(const std::string& key, const std::string& value) {
  auto doc = parse_json(good_line);
  EXPECT_TRUE(doc.has_value());
  auto obj = doc.value().as_object();
  obj.erase(key);
  std::string text = to_json_text(json(obj));
  if (!value.empty()) {
    text.pop_back();  // the closing brace
    text += ",\"" + key + "\":" + value + "}";
  }
  return text;
}

void expect_rejected(const std::string& line, const std::string& needle) {
  const auto m = parse_manifest_line(line);
  ASSERT_FALSE(m.has_value()) << line;
  EXPECT_NE(m.error().message.find(needle), std::string::npos)
      << "message: " << m.error().message << "\nexpected to contain: " << needle;
}

}  // namespace

TEST(manifest_parse, accepts_the_documented_example) {
  const auto m = parse_manifest_line(good_line);
  ASSERT_TRUE(m.has_value()) << m.error().message;
  EXPECT_EQ(m.value().run_id, "sweep42-0007");
  EXPECT_EQ(m.value().strategy, "sma_cross");
  EXPECT_EQ(m.value().params, (Params{{"fast", 10}, {"slow", 50}}));
  EXPECT_EQ(m.value().product, "BTC-USD");
  EXPECT_EQ(m.value().bar.count(), 60);
  EXPECT_EQ(m.value().start_ns, 1'704'067'200LL * 1'000'000'000);
  EXPECT_EQ(m.value().end_ns, 1'735'689'600LL * 1'000'000'000);
  EXPECT_EQ(m.value().costs.fees_bps, 60.0);
  EXPECT_EQ(m.value().costs.slippage_bps, 5.0);
  EXPECT_FALSE(m.value().costs.allow_short);
  EXPECT_EQ(m.value().initial_cash, 10'000 * kFixedOne);
  EXPECT_EQ(m.value().data_root, fs::path("/data/bars"));
  EXPECT_EQ(to_json_text(m.value().raw), to_json_text(parse_json(good_line).value()));
}

TEST(manifest_parse, optional_fields_have_defaults) {
  std::string line = with("fees_bps", "");
  line = to_json_text([&] {
    auto o = parse_json(line).value().as_object();
    o.erase("slippage_bps");
    o.erase("allow_short");
    return json(o);
  }());
  const auto m = parse_manifest_line(line);
  ASSERT_TRUE(m.has_value()) << m.error().message;
  EXPECT_EQ(m.value().costs.fees_bps, 0.0);
  EXPECT_EQ(m.value().costs.slippage_bps, 0.0);
  EXPECT_FALSE(m.value().costs.allow_short);
}

TEST(manifest_parse, allow_short_and_decimal_cash) {
  const auto m = parse_manifest_line(with("allow_short", "true"));
  ASSERT_TRUE(m.has_value());
  EXPECT_TRUE(m.value().costs.allow_short);
  const auto c = parse_manifest_line(with("initial_cash", "\"2500.5\""));
  ASSERT_TRUE(c.has_value());
  EXPECT_EQ(c.value().initial_cash, 250'050'000'000);
}

TEST(manifest_parse, rejects_malformed_json) {
  expect_rejected("", "invalid JSON");
  expect_rejected("{not json", "invalid JSON");
  expect_rejected(good_line + " trailing", "invalid JSON");
  expect_rejected("[1,2]", "must be a JSON object");
  expect_rejected(R"({"run_id":"a","run_id":"b"})", "duplicate key");
}

TEST(manifest_parse, rejects_missing_and_unknown_fields) {
  for (const char* key : {"run_id", "strategy", "params", "product", "bar", "start", "end",
                          "initial_cash", "data_root"}) {
    expect_rejected(with(key, ""), std::string("missing field '") + key + "'");
  }
  expect_rejected(with("fees_bp", "5"), "unknown field 'fees_bp'");
}

TEST(manifest_parse, rejects_wrong_types_and_values) {
  expect_rejected(with("run_id", "7"), "'run_id' must be a string");
  expect_rejected(with("run_id", "\"\""), "'run_id' must not be empty");
  expect_rejected(with("params", "[1]"), "'params' must be an object");
  expect_rejected(with("params", R"({"fast":"10"})"), "param 'fast' must be a finite number");
  expect_rejected(with("bar", "\"1x\""), "unit must be");
  expect_rejected(with("bar", "\"7m\""), "divide one day");
  expect_rejected(with("start", "\"2024-01-01\""), "bad timestamp");
  expect_rejected(with("end", "\"2024-01-01T00:00:00Z\""), "'start' must be before 'end'");
  expect_rejected(with("fees_bps", "-1"), "'fees_bps' must be in [0, 10000)");
  expect_rejected(with("slippage_bps", "\"5\""), "'slippage_bps' must be a number");
  expect_rejected(with("allow_short", "1"), "'allow_short' must be a boolean");
  expect_rejected(with("initial_cash", "10000"), "'initial_cash' must be a string");
  expect_rejected(with("initial_cash", "\"0\""), "'initial_cash' must be positive");
  expect_rejected(with("initial_cash", "\"-5\""), "'initial_cash' must be positive");
  expect_rejected(with("initial_cash", "\"1e3\""), "initial_cash");
}

TEST(manifest_parse, bar_sizes) {
  EXPECT_EQ(parse_bar_size("30s").value().count(), 30);
  EXPECT_EQ(parse_bar_size("1m").value().count(), 60);
  EXPECT_EQ(parse_bar_size("15m").value().count(), 900);
  EXPECT_EQ(parse_bar_size("1h").value().count(), 3600);
  EXPECT_EQ(parse_bar_size("1d").value().count(), 86'400);
  for (const char* bad : {"", "m", "1", "0m", "-1m", "1.5h", "2d", "1M", "99999999999m"}) {
    EXPECT_FALSE(parse_bar_size(bad).has_value()) << bad;
  }
}

TEST(manifest_parse, timestamps) {
  EXPECT_EQ(parse_utc_timestamp("1970-01-01T00:00:00Z").value(), 0);
  EXPECT_EQ(parse_utc_timestamp("2024-01-01T00:00:00Z").value(), 1'704'067'200LL * 1'000'000'000);
  EXPECT_EQ(parse_utc_timestamp("2024-02-29T23:59:59Z").value(), 1'709'251'199LL * 1'000'000'000);
  for (const char* bad : {"", "2024-01-01T00:00:00", "2024-01-01 00:00:00Z", "2023-02-29T00:00:00Z",
                          "2024-13-01T00:00:00Z", "2024-01-01T24:00:00Z", "2024-01-01T00:60:00Z",
                          "2024-01-01T00:00:00.5Z", "2024-01-01T00:00:00+00:00",
                          "2024-1-1T00:00:00Z", "2024-01-01T0a:00:00Z"}) {
    EXPECT_FALSE(parse_utc_timestamp(bad).has_value()) << bad;
  }
}

TEST(manifest_lines, reads_by_index) {
  const temp_dir dir;
  const fs::path file = dir.path() / "m.jsonl";
  {
    std::ofstream out(file, std::ios::binary);
    out << "zero\r\none\n\nthree\n";
  }
  EXPECT_EQ(read_manifest_line(file, 0).value(), "zero");
  EXPECT_EQ(read_manifest_line(file, 1).value(), "one");
  EXPECT_EQ(read_manifest_line(file, 2).value(), "");
  EXPECT_EQ(read_manifest_line(file, 3).value(), "three");
  const auto past = read_manifest_line(file, 4);  // the final newline is not a line
  ASSERT_FALSE(past.has_value());
  EXPECT_EQ(past.error().code, ErrorCode::out_of_range);
  EXPECT_NE(past.error().message.find("index 4 out of range"), std::string::npos);
  EXPECT_NE(past.error().message.find("4 line(s)"), std::string::npos);
}

TEST(manifest_lines, missing_file_is_an_io_error) {
  const temp_dir dir;
  const auto r = read_manifest_line(dir.path() / "nope.jsonl", 0);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ErrorCode::io);
}

TEST(manifest_lines, last_line_without_newline) {
  const temp_dir dir;
  const fs::path file = dir.path() / "m.jsonl";
  {
    std::ofstream out(file, std::ios::binary);
    out << "a\nb";
  }
  EXPECT_EQ(read_manifest_line(file, 1).value(), "b");
  EXPECT_FALSE(read_manifest_line(file, 2).has_value());
}
