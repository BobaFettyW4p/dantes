#include "dantes/json.hpp"

#include <simdjson.h>

#include <array>
#include <charconv>
#include <cmath>
#include <utility>

namespace dantes {

const json* json::find(std::string_view key) const {
  if (!is_object()) return nullptr;
  const auto& obj = as_object();
  const auto it = obj.find(key);
  return it == obj.end() ? nullptr : &it->second;
}

namespace {

constexpr int max_depth = 32;

Result<json> convert(simdjson::dom::element el, int depth) {
  using result_t = Result<json>;
  if (depth > max_depth) {
    return result_t::fail(Error{ErrorCode::parse, "JSON nested too deeply"});
  }
  switch (el.type()) {
    case simdjson::dom::element_type::OBJECT: {
      json::object obj;
      simdjson::dom::object src;
      if (el.get(src) != simdjson::SUCCESS) {
        return result_t::fail(Error{ErrorCode::parse, "invalid JSON object"});
      }
      for (auto field : src) {
        auto child = convert(field.value, depth + 1);
        if (!child) return child;
        std::string key(field.key);
        if (!obj.emplace(key, std::move(child.value())).second) {
          return result_t::fail(Error{ErrorCode::parse, "duplicate key '" + key + "'"});
        }
      }
      return result_t::ok(json(std::move(obj)));
    }
    case simdjson::dom::element_type::ARRAY: {
      json::array arr;
      simdjson::dom::array src;
      if (el.get(src) != simdjson::SUCCESS) {
        return result_t::fail(Error{ErrorCode::parse, "invalid JSON array"});
      }
      for (auto item : src) {
        auto child = convert(item, depth + 1);
        if (!child) return child;
        arr.push_back(std::move(child.value()));
      }
      return result_t::ok(json(std::move(arr)));
    }
    case simdjson::dom::element_type::STRING: {
      std::string_view sv;
      if (el.get(sv) != simdjson::SUCCESS) {
        return result_t::fail(Error{ErrorCode::parse, "invalid JSON string"});
      }
      return result_t::ok(json(std::string(sv)));
    }
    case simdjson::dom::element_type::INT64: {
      std::int64_t v = 0;
      if (el.get(v) != simdjson::SUCCESS) {
        return result_t::fail(Error{ErrorCode::parse, "invalid JSON integer"});
      }
      return result_t::ok(json(v));
    }
    case simdjson::dom::element_type::UINT64: {  // above INT64_MAX: kept as a double
      std::uint64_t v = 0;
      if (el.get(v) != simdjson::SUCCESS) {
        return result_t::fail(Error{ErrorCode::parse, "invalid JSON integer"});
      }
      return result_t::ok(json(static_cast<double>(v)));
    }
    case simdjson::dom::element_type::BIGINT:
      return result_t::fail(Error{ErrorCode::parse, "integer too large"});
    case simdjson::dom::element_type::DOUBLE: {
      double v = 0;
      if (el.get(v) != simdjson::SUCCESS) {
        return result_t::fail(Error{ErrorCode::parse, "invalid JSON number"});
      }
      return result_t::ok(json(v));
    }
    case simdjson::dom::element_type::BOOL: {
      bool v = false;
      if (el.get(v) != simdjson::SUCCESS) {
        return result_t::fail(Error{ErrorCode::parse, "invalid JSON boolean"});
      }
      return result_t::ok(json(v));
    }
    case simdjson::dom::element_type::NULL_VALUE:
      return result_t::ok(json());
  }
  return result_t::fail(Error{ErrorCode::parse, "unsupported JSON value"});
}

void append_string(std::string& out, const std::string& s) {
  out.push_back('"');
  for (const char ch : s) {
    const auto c = static_cast<unsigned char>(ch);
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (c < 0x20) {
          static constexpr std::string_view hex = "0123456789abcdef";
          out += "\\u00";
          out.push_back(hex[c >> 4]);
          out.push_back(hex[c & 0xF]);
        } else {
          out.push_back(ch);
        }
    }
  }
  out.push_back('"');
}

void append_double(std::string& out, double v) {
  if (!std::isfinite(v)) {
    out += "null";
    return;
  }
  std::array<char, 40> buf{};
  // chars_format::general with precision 10 is printf's "%.10g". -0 would print as "-0"; both
  // zeros print as "0".
  const auto res = std::to_chars(buf.data(), buf.data() + buf.size(), v == 0.0 ? 0.0 : v,
                                 std::chars_format::general, 10);
  out.append(buf.data(), res.ptr);
}

void append_value(std::string& out, const json& v) {
  if (v.is_null()) {
    out += "null";
  } else if (v.is_bool()) {
    out += v.as_bool() ? "true" : "false";
  } else if (v.is_int()) {
    out += std::to_string(v.as_int());
  } else if (v.is_double()) {
    append_double(out, v.as_number());
  } else if (v.is_string()) {
    append_string(out, v.as_string());
  } else if (v.is_array()) {
    out.push_back('[');
    bool first = true;
    for (const json& item : v.as_array()) {
      if (!first) out.push_back(',');
      first = false;
      append_value(out, item);
    }
    out.push_back(']');
  } else {
    out.push_back('{');
    bool first = true;
    for (const auto& [key, item] : v.as_object()) {
      if (!first) out.push_back(',');
      first = false;
      append_string(out, key);
      out.push_back(':');
      append_value(out, item);
    }
    out.push_back('}');
  }
}

}  // namespace

Result<json> parse_json(std::string_view text) {
  simdjson::dom::parser parser;
  simdjson::padded_string padded(text);
  simdjson::dom::element root;
  if (const auto err = parser.parse(padded).get(root); err != simdjson::SUCCESS) {
    return Result<json>::fail(
        Error{ErrorCode::parse, std::string("invalid JSON: ") + simdjson::error_message(err)});
  }
  return convert(root, 0);
}

std::string to_json_text(const json& value) {
  std::string out;
  append_value(out, value);
  return out;
}

}  // namespace dantes
