#include "dantes/manifest.hpp"

#include <array>
#include <cmath>
#include <fstream>
#include <string>
#include <utility>

namespace dantes {

namespace {

template <typename T>
Result<T> bad(std::string message) {
  return Result<T>::fail(Error{ErrorCode::invalid_argument, std::move(message)});
}

bool all_digits(std::string_view s) {
  return !s.empty() && s.find_first_not_of("0123456789") == std::string_view::npos;
}

// Fixed-width digit field of a timestamp, or -1.
int digits(std::string_view s, std::size_t pos, std::size_t len) {
  const std::string_view part = s.substr(pos, len);
  if (part.size() != len || !all_digits(part)) return -1;
  int v = 0;
  for (const char c : part) v = v * 10 + (c - '0');
  return v;
}

const json* require(const json::object& obj, const char* key) {
  const auto it = obj.find(key);
  return it == obj.end() ? nullptr : &it->second;
}

Result<std::string> string_field(const json::object& obj, const char* key, bool non_empty) {
  const json* v = require(obj, key);
  if (v == nullptr) return bad<std::string>(std::string("missing field '") + key + "'");
  if (!v->is_string()) return bad<std::string>(std::string("field '") + key + "' must be a string");
  if (non_empty && v->as_string().empty()) {
    return bad<std::string>(std::string("field '") + key + "' must not be empty");
  }
  return Result<std::string>::ok(v->as_string());
}

// Optional number in [0, 10000), 0 if absent.
Result<double> bps_field(const json::object& obj, const char* key) {
  const json* v = require(obj, key);
  if (v == nullptr) return Result<double>::ok(0.0);
  if (!v->is_number()) return bad<double>(std::string("field '") + key + "' must be a number");
  const double x = v->as_number();
  if (!std::isfinite(x) || x < 0.0 || x >= 10'000.0) {
    return bad<double>(std::string("field '") + key + "' must be in [0, 10000)");
  }
  return Result<double>::ok(x);
}

}  // namespace

Result<std::chrono::seconds> parse_bar_size(std::string_view text) {
  using result_t = Result<std::chrono::seconds>;
  if (text.size() < 2 || !all_digits(text.substr(0, text.size() - 1)) || text.size() > 9) {
    return bad<std::chrono::seconds>("bad bar size '" + std::string(text) +
                                     "' (expected e.g. 1m, 5m, 1h, 1d)");
  }
  std::int64_t n = std::stoll(std::string(text.substr(0, text.size() - 1)));
  switch (text.back()) {
    case 's':
      break;
    case 'm':
      n *= 60;
      break;
    case 'h':
      n *= 3600;
      break;
    case 'd':
      n *= 86'400;
      break;
    default:
      return bad<std::chrono::seconds>("bad bar size '" + std::string(text) +
                                       "' (unit must be s, m, h or d)");
  }
  if (n <= 0 || 86'400 % n != 0) {
    return bad<std::chrono::seconds>("bar size '" + std::string(text) +
                                     "' must be positive and divide one day");
  }
  return result_t::ok(std::chrono::seconds(n));
}

Result<std::int64_t> parse_utc_timestamp(std::string_view text) {
  using namespace std::chrono;
  const auto fail = [&] {
    return bad<std::int64_t>("bad timestamp '" + std::string(text) +
                             "' (expected YYYY-MM-DDTHH:MM:SSZ, UTC)");
  };
  if (text.size() != 20 || text[4] != '-' || text[7] != '-' || text[10] != 'T' || text[13] != ':' ||
      text[16] != ':' || text[19] != 'Z') {
    return fail();
  }
  const int y = digits(text, 0, 4);
  const int mo = digits(text, 5, 2);
  const int d = digits(text, 8, 2);
  const int h = digits(text, 11, 2);
  const int mi = digits(text, 14, 2);
  const int s = digits(text, 17, 2);
  if (y < 0 || mo < 0 || d < 0 || h < 0 || mi < 0 || s < 0 || h > 23 || mi > 59 || s > 59) {
    return fail();
  }
  const year_month_day ymd{year{y}, month{static_cast<unsigned>(mo)},
                           day{static_cast<unsigned>(d)}};
  if (!ymd.ok()) return fail();
  const std::int64_t days = sys_days{ymd}.time_since_epoch().count();
  const std::int64_t secs = days * 86'400 + std::int64_t{h} * 3600 + std::int64_t{mi} * 60 + s;
  return Result<std::int64_t>::ok(secs * 1'000'000'000);
}

Result<Manifest> parse_manifest_line(std::string_view line) {
  using result_t = Result<Manifest>;
  const auto fail = [](const Error& e) { return result_t::fail(Error{e.code, e.message}); };

  auto parsed = parse_json(line);
  if (!parsed) return fail(parsed.error());
  if (!parsed.value().is_object()) return bad<Manifest>("manifest line must be a JSON object");
  const json::object& obj = parsed.value().as_object();

  static constexpr std::array<std::string_view, 12> known{
      "run_id", "strategy", "params",       "product",      "bar",         "start",
      "end",    "fees_bps", "slippage_bps", "initial_cash", "allow_short", "data_root"};
  for (const auto& [key, value] : obj) {
    bool ok = false;
    for (const auto k : known) ok = ok || k == key;
    if (!ok) return bad<Manifest>("unknown field '" + key + "'");
  }

  Manifest m;
  auto run_id = string_field(obj, "run_id", true);
  if (!run_id) return fail(run_id.error());
  m.run_id = std::move(run_id.value());
  auto strategy = string_field(obj, "strategy", true);
  if (!strategy) return fail(strategy.error());
  m.strategy = std::move(strategy.value());
  auto product = string_field(obj, "product", true);
  if (!product) return fail(product.error());
  m.product = std::move(product.value());
  auto data_root = string_field(obj, "data_root", true);
  if (!data_root) return fail(data_root.error());
  m.data_root = std::move(data_root.value());

  const json* params = require(obj, "params");
  if (params == nullptr) return bad<Manifest>("missing field 'params'");
  if (!params->is_object()) return bad<Manifest>("field 'params' must be an object");
  for (const auto& [key, value] : params->as_object()) {
    if (!value.is_number() || !std::isfinite(value.as_number())) {
      return bad<Manifest>("param '" + key + "' must be a finite number");
    }
    m.params.emplace(key, value.as_number());
  }

  auto bar_text = string_field(obj, "bar", true);
  if (!bar_text) return fail(bar_text.error());
  auto bar = parse_bar_size(bar_text.value());
  if (!bar) return fail(bar.error());
  m.bar = bar.value();

  auto start_text = string_field(obj, "start", true);
  if (!start_text) return fail(start_text.error());
  auto start = parse_utc_timestamp(start_text.value());
  if (!start) return fail(start.error());
  auto end_text = string_field(obj, "end", true);
  if (!end_text) return fail(end_text.error());
  auto end = parse_utc_timestamp(end_text.value());
  if (!end) return fail(end.error());
  if (start.value() >= end.value()) return bad<Manifest>("'start' must be before 'end'");
  m.start_ns = start.value();
  m.end_ns = end.value();

  auto fees = bps_field(obj, "fees_bps");
  if (!fees) return fail(fees.error());
  m.costs.fees_bps = fees.value();
  auto slip = bps_field(obj, "slippage_bps");
  if (!slip) return fail(slip.error());
  m.costs.slippage_bps = slip.value();

  if (const json* shorts = require(obj, "allow_short")) {
    if (!shorts->is_bool()) return bad<Manifest>("field 'allow_short' must be a boolean");
    m.costs.allow_short = shorts->as_bool();
  }

  auto cash_text = string_field(obj, "initial_cash", true);
  if (!cash_text) return fail(cash_text.error());
  auto cash = parse_fixed(cash_text.value());
  if (!cash) return bad<Manifest>("field 'initial_cash': " + cash.error().message);
  if (cash.value() <= 0) return bad<Manifest>("field 'initial_cash' must be positive");
  m.initial_cash = cash.value();

  m.raw = std::move(parsed.value());
  return result_t::ok(std::move(m));
}

Result<std::string> read_manifest_line(const std::filesystem::path& path, std::size_t index) {
  using result_t = Result<std::string>;
  std::ifstream in(path);
  if (!in) {
    return result_t::fail(Error{ErrorCode::io, "cannot open manifest " + path.string()});
  }
  std::string line;
  std::size_t n = 0;
  while (std::getline(in, line)) {
    if (n == index) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      return result_t::ok(std::move(line));
    }
    ++n;
  }
  if (in.bad()) {
    return result_t::fail(Error{ErrorCode::io, "error reading manifest " + path.string()});
  }
  return result_t::fail(
      Error{ErrorCode::out_of_range, "index " + std::to_string(index) + " out of range: manifest " +
                                         path.string() + " has " + std::to_string(n) + " line(s)"});
}

}  // namespace dantes
