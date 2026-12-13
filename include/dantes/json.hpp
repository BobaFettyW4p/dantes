#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "dantes/error.hpp"

namespace dantes {

// A small JSON value for manifests and results. Objects are ordered maps, so serialization
// always has sorted keys. Integers and doubles are kept apart: integers print exactly, doubles
// print with a fixed "%.10g".
class json {
 public:
  using array = std::vector<json>;
  using object = std::map<std::string, json, std::less<>>;
  using null_t = std::monostate;

  json() = default;
  json(bool v) : v_(v) {}                                    // NOLINT(google-explicit-constructor)
  json(int v) : v_(std::int64_t{v}) {}                       // NOLINT(google-explicit-constructor)
  json(std::int64_t v) : v_(v) {}                            // NOLINT(google-explicit-constructor)
  json(std::size_t v) : v_(static_cast<std::int64_t>(v)) {}  // NOLINT
  json(double v) : v_(v) {}                                  // NOLINT(google-explicit-constructor)
  json(std::string v) : v_(std::move(v)) {}                  // NOLINT(google-explicit-constructor)
  json(const char* v) : v_(std::string(v)) {}                // NOLINT(google-explicit-constructor)
  json(array v) : v_(std::move(v)) {}                        // NOLINT(google-explicit-constructor)
  json(object v) : v_(std::move(v)) {}                       // NOLINT(google-explicit-constructor)

  [[nodiscard]] bool is_null() const { return std::holds_alternative<null_t>(v_); }
  [[nodiscard]] bool is_bool() const { return std::holds_alternative<bool>(v_); }
  [[nodiscard]] bool is_int() const { return std::holds_alternative<std::int64_t>(v_); }
  [[nodiscard]] bool is_double() const { return std::holds_alternative<double>(v_); }
  [[nodiscard]] bool is_number() const { return is_int() || is_double(); }
  [[nodiscard]] bool is_string() const { return std::holds_alternative<std::string>(v_); }
  [[nodiscard]] bool is_array() const { return std::holds_alternative<array>(v_); }
  [[nodiscard]] bool is_object() const { return std::holds_alternative<object>(v_); }

  // Accessors; the caller checks the type first (std::bad_variant_access otherwise).
  [[nodiscard]] bool as_bool() const { return std::get<bool>(v_); }
  [[nodiscard]] std::int64_t as_int() const { return std::get<std::int64_t>(v_); }
  // Any number, as a double.
  [[nodiscard]] double as_number() const {
    return is_int() ? static_cast<double>(as_int()) : std::get<double>(v_);
  }
  [[nodiscard]] const std::string& as_string() const { return std::get<std::string>(v_); }
  [[nodiscard]] const array& as_array() const { return std::get<array>(v_); }
  [[nodiscard]] const object& as_object() const { return std::get<object>(v_); }
  [[nodiscard]] object& as_object() { return std::get<object>(v_); }

  // Member lookup on an object; nullptr if this is not an object or the key is absent.
  [[nodiscard]] const json* find(std::string_view key) const;

 private:
  std::variant<null_t, bool, std::int64_t, double, std::string, array, object> v_;
};

// Parses exactly one JSON document (no trailing content). Duplicate keys are an error.
// Errors are ErrorCode::parse.
[[nodiscard]] Result<json> parse_json(std::string_view text);

// Compact text, sorted keys, doubles as "%.10g" (-0 prints as 0, NaN and infinity as null),
// no trailing newline. Locale independent.
[[nodiscard]] std::string to_json_text(const json& value);

}  // namespace dantes
