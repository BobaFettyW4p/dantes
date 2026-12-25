#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "dantes/error.hpp"
#include "dantes/fixed.hpp"

namespace dantes {

// One product of the Coinbase `GET /products` response. The increments are exact decimals.
struct product_info {
  std::string id;
  fixed quote_increment = 0;  // the price tick
  fixed base_increment = 0;   // the size step
};

// The products of one saved `/products` response, looked up by id.
class product_table {
 public:
  explicit product_table(std::vector<product_info> products);  // sorted by id; ids are unique

  [[nodiscard]] std::size_t size() const noexcept { return products_.size(); }
  [[nodiscard]] const std::vector<product_info>& products() const noexcept { return products_; }

  // nullptr if the product is not in the table.
  [[nodiscard]] const product_info* find(std::string_view id) const;

  // The price tick of `id` (its quote_increment) as a double, for cratchet::order_book.
  // Errors (ErrorCode::invalid_argument): the product is not in the table.
  [[nodiscard]] Result<double> tick_size(std::string_view id) const;

 private:
  std::vector<product_info> products_;
};

// Parses the raw `/products` response: an array of objects. Reads `id`, `quote_increment` and
// `base_increment` (decimal strings, exact through parse_fixed) and ignores every other field.
// Errors (ErrorCode::parse): not JSON, not an array of objects, a product without a string `id`
// or either increment, an increment that is not an exact positive decimal, or a duplicate id.
// The message names the offending product or index.
[[nodiscard]] Result<product_table> parse_products(std::string_view text);

// Reads and parses a file. ErrorCode::io if it cannot be read.
[[nodiscard]] Result<product_table> load_product_table(const std::string& path);

}  // namespace dantes
