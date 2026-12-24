#include "dantes/product_table.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <utility>

#include "dantes/json.hpp"

namespace dantes {

namespace {

using result_t = Result<product_table>;

Error parse_failure(std::string message) { return Error{ErrorCode::parse, std::move(message)}; }

// The increment `key` of `entry` as an exact, positive fixed value.
Result<fixed> read_increment(const json& entry, std::string_view key, const std::string& where) {
  using inc_t = Result<fixed>;
  const json* field = entry.find(key);
  if (field == nullptr || !field->is_string()) {
    return inc_t::fail(parse_failure(where + ": missing " + std::string(key)));
  }
  const auto value = parse_fixed(field->as_string());
  if (!value || value.value() <= 0) {
    return inc_t::fail(parse_failure(where + ": " + std::string(key) + " '" + field->as_string() +
                                     "' is not an exact positive decimal"));
  }
  return inc_t::ok(value.value());
}

}  // namespace

product_table::product_table(std::vector<product_info> products) : products_(std::move(products)) {
  std::sort(products_.begin(), products_.end(),
            [](const product_info& a, const product_info& b) { return a.id < b.id; });
}

const product_info* product_table::find(std::string_view id) const {
  const auto it = std::lower_bound(
      products_.begin(), products_.end(), id,
      [](const product_info& p, std::string_view key) { return std::string_view(p.id) < key; });
  return it != products_.end() && it->id == id ? &*it : nullptr;
}

Result<double> product_table::tick_size(std::string_view id) const {
  const product_info* product = find(id);
  if (product == nullptr) {
    return Result<double>::fail(
        Error{ErrorCode::invalid_argument, "unknown product: " + std::string(id)});
  }
  return Result<double>::ok(static_cast<double>(product->quote_increment) /
                            static_cast<double>(kFixedOne));
}

Result<product_table> parse_products(std::string_view text) {
  const auto doc = parse_json(text);
  if (!doc) {
    return result_t::fail(parse_failure("products: " + doc.error().message));
  }
  if (!doc.value().is_array()) {
    return result_t::fail(parse_failure("products: expected a JSON array"));
  }
  std::vector<product_info> products;
  std::size_t index = 0;
  for (const json& entry : doc.value().as_array()) {
    const std::string at = "products[" + std::to_string(index++) + "]";
    if (!entry.is_object()) {
      return result_t::fail(parse_failure(at + ": not an object"));
    }
    const json* id = entry.find("id");
    if (id == nullptr || !id->is_string() || id->as_string().empty()) {
      return result_t::fail(parse_failure(at + ": missing id"));
    }
    const std::string where = at + " (" + id->as_string() + ")";
    const auto quote = read_increment(entry, "quote_increment", where);
    if (!quote) {
      return result_t::fail(quote.error());
    }
    const auto base = read_increment(entry, "base_increment", where);
    if (!base) {
      return result_t::fail(base.error());
    }
    products.push_back(product_info{id->as_string(), quote.value(), base.value()});
  }
  std::sort(products.begin(), products.end(),
            [](const product_info& a, const product_info& b) { return a.id < b.id; });
  const auto dup =
      std::adjacent_find(products.begin(), products.end(),
                         [](const product_info& a, const product_info& b) { return a.id == b.id; });
  if (dup != products.end()) {
    return result_t::fail(parse_failure("products: duplicate id " + dup->id));
  }
  return result_t::ok(product_table(std::move(products)));
}

Result<product_table> load_product_table(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return result_t::fail(Error{ErrorCode::io, "cannot read " + path});
  }
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (in.bad()) {
    return result_t::fail(Error{ErrorCode::io, "cannot read " + path});
  }
  auto table = parse_products(text);
  if (!table) {
    return result_t::fail(Error{table.error().code, path + ": " + table.error().message});
  }
  return table;
}

}  // namespace dantes
