#include "dantes/product_table.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "test_support.hpp"

namespace {

using dantes::ErrorCode;
using dantes::testing::temp_dir;

const std::string fixture = std::string(DANTES_TEST_DATA_DIR) + "/products/products.json";

TEST(product_table, loads_the_recorded_fixture) {
  const auto table = dantes::load_product_table(fixture);
  ASSERT_TRUE(table.has_value()) << table.error().message;
  EXPECT_EQ(table.value().size(), 3U);
  const auto* btc = table.value().find("BTC-USD");
  ASSERT_NE(btc, nullptr);
  EXPECT_EQ(btc->quote_increment, 1'000'000);  // 0.01
  EXPECT_EQ(btc->base_increment, 1);           // 0.00000001
  EXPECT_DOUBLE_EQ(table.value().tick_size("BTC-USD").value(), 0.01);
  EXPECT_DOUBLE_EQ(table.value().tick_size("SHIB-USD").value(), 0.00000001);
  EXPECT_EQ(table.value().find("SHIB-USD")->base_increment, dantes::kFixedOne);
}

TEST(product_table, ignores_extra_fields_and_key_order) {
  const auto table = dantes::parse_products(
      R"([{"extra":[1,{"x":null}],"base_increment":"0.001","id":"A-B","quote_increment":"0.5"}])");
  ASSERT_TRUE(table.has_value()) << table.error().message;
  EXPECT_DOUBLE_EQ(table.value().tick_size("A-B").value(), 0.5);
}

TEST(product_table, an_empty_array_is_a_valid_empty_table) {
  const auto table = dantes::parse_products("[]");
  ASSERT_TRUE(table.has_value());
  EXPECT_EQ(table.value().size(), 0U);
}

TEST(product_table, unknown_product) {
  const auto table =
      dantes::parse_products(R"([{"id":"A-B","quote_increment":"0.5","base_increment":"1"}])");
  ASSERT_TRUE(table.has_value());
  EXPECT_EQ(table.value().find("C-D"), nullptr);
  const auto tick = table.value().tick_size("C-D");
  ASSERT_FALSE(tick.has_value());
  EXPECT_EQ(tick.error().code, ErrorCode::invalid_argument);
  EXPECT_NE(tick.error().message.find("C-D"), std::string::npos);
}

TEST(product_table, missing_quote_increment_names_the_product) {
  const auto table = dantes::parse_products(
      R"([{"id":"A-B","quote_increment":"0.5","base_increment":"1"},{"id":"C-D","base_increment":"1"}])");
  ASSERT_FALSE(table.has_value());
  EXPECT_EQ(table.error().code, ErrorCode::parse);
  EXPECT_NE(table.error().message.find("C-D"), std::string::npos);
  EXPECT_NE(table.error().message.find("quote_increment"), std::string::npos);
}

TEST(product_table, missing_base_increment_or_id) {
  EXPECT_FALSE(dantes::parse_products(R"([{"id":"A-B","quote_increment":"0.5"}])").has_value());
  EXPECT_FALSE(
      dantes::parse_products(R"([{"quote_increment":"0.5","base_increment":"1"}])").has_value());
}

TEST(product_table, rejects_inexact_or_non_positive_increments) {
  for (const char* bad : {"\"0\"", "\"-0.01\"", "\"abc\"", "\"0.000000001\"", "0.01", "null"}) {
    const std::string text =
        std::string(R"([{"id":"A-B","base_increment":"1","quote_increment":)") + bad + "}]";
    EXPECT_FALSE(dantes::parse_products(text).has_value()) << bad;
  }
}

TEST(product_table, duplicate_ids) {
  const auto table = dantes::parse_products(
      R"([{"id":"A-B","quote_increment":"0.5","base_increment":"1"},{"id":"A-B","quote_increment":"0.1","base_increment":"1"}])");
  ASSERT_FALSE(table.has_value());
  EXPECT_NE(table.error().message.find("duplicate"), std::string::npos);
}

TEST(product_table, malformed_documents) {
  for (const char* bad : {"", "{", "not json", R"({"id":"A-B"})", R"("x")", "[1]", "[[]]",
                          R"([{"id":"A-B","quote_increment":"0.5","base_increment":"1"}] x)"}) {
    const auto table = dantes::parse_products(bad);
    ASSERT_FALSE(table.has_value()) << bad;
    EXPECT_EQ(table.error().code, ErrorCode::parse) << bad;
  }
}

TEST(product_table, load_errors_name_the_file) {
  const temp_dir tmp;
  const auto missing = dantes::load_product_table((tmp.path() / "nope.json").string());
  ASSERT_FALSE(missing.has_value());
  EXPECT_EQ(missing.error().code, ErrorCode::io);
  const auto bad_path = tmp.path() / "bad.json";
  std::ofstream(bad_path) << "{";
  const auto bad = dantes::load_product_table(bad_path.string());
  ASSERT_FALSE(bad.has_value());
  EXPECT_NE(bad.error().message.find("bad.json"), std::string::npos);
}

}  // namespace
