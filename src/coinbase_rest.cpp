#include "dantes/coinbase_rest.hpp"

#include <simdjson.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <utility>

namespace dantes {
namespace {

Error make_error(ErrorCode code, std::string message) { return Error{code, std::move(message)}; }

// Days since 1970-01-01 to civil date (Howard Hinnant's algorithm).
void civil_from_days(std::int64_t z, std::int64_t& year, unsigned& month, unsigned& day) {
  z += 719468;
  const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const auto doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const std::int64_t y = static_cast<std::int64_t>(yoe) + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  day = doy - (153 * mp + 2) / 5 + 1;
  month = mp < 10 ? mp + 3 : mp - 9;
  year = y + (month <= 2 ? 1 : 0);
}

// Reads any JSON number (integer or float) as a double.
bool read_number(simdjson::ondemand::value v, double& out) {
  simdjson::ondemand::number num;
  if (v.get_number().get(num) != simdjson::SUCCESS) {
    return false;
  }
  switch (num.get_number_type()) {
    case simdjson::ondemand::number_type::floating_point_number:
      out = num.get_double();
      break;
    case simdjson::ondemand::number_type::signed_integer:
      out = static_cast<double>(num.get_int64());
      break;
    case simdjson::ondemand::number_type::unsigned_integer:
      out = static_cast<double>(num.get_uint64());
      break;
    default:
      return false;  // e.g. a big integer
  }
  return true;
}

}  // namespace

Result<candle_window_iterator> candle_window_iterator::create(std::int64_t start_ns,
                                                              std::int64_t end_ns) {
  constexpr std::int64_t ns_per_minute = candle_seconds * ns_per_second;
  if (start_ns % ns_per_minute != 0 || end_ns % ns_per_minute != 0) {
    return Result<candle_window_iterator>::fail(
        make_error(ErrorCode::invalid_argument, "start and end must be minute aligned"));
  }
  if (start_ns > end_ns) {
    return Result<candle_window_iterator>::fail(
        make_error(ErrorCode::invalid_argument, "start is after end"));
  }
  return Result<candle_window_iterator>::ok(
      candle_window_iterator(start_ns / ns_per_second, end_ns / ns_per_second));
}

std::optional<candle_window> candle_window_iterator::next() noexcept {
  if (next_s_ >= end_s_) {
    return std::nullopt;
  }
  const std::int64_t stop = std::min(end_s_, next_s_ + (max_candles_per_request * candle_seconds));
  const candle_window window{next_s_, stop};
  next_s_ = stop;
  return window;
}

std::string format_rfc3339_utc(std::int64_t seconds) {
  constexpr std::int64_t seconds_per_day = 86'400;
  std::int64_t days = seconds / seconds_per_day;
  std::int64_t rem = seconds % seconds_per_day;
  if (rem < 0) {
    rem += seconds_per_day;
    --days;
  }
  std::int64_t year = 0;
  unsigned month = 0;
  unsigned day = 0;
  civil_from_days(days, year, month, day);
  const auto pad = [](std::int64_t value, std::size_t width) {
    std::string text = std::to_string(value);
    return text.size() >= width ? text : std::string(width - text.size(), '0') + text;
  };
  std::string out = pad(year, 4);
  out += '-' + pad(month, 2) + '-' + pad(day, 2) + 'T';
  out += pad(rem / 3600, 2) + ':' + pad(rem % 3600 / 60, 2) + ':' + pad(rem % 60, 2) + 'Z';
  return out;
}

std::string build_candles_url(std::string_view base_url, std::string_view product,
                              const candle_window& window) {
  std::string url(base_url);
  url += "/products/";
  url += product;
  url += "/candles?granularity=60&start=";
  url += format_rfc3339_utc(window.start_s);
  url += "&end=";
  url += format_rfc3339_utc(window.end_s - candle_seconds);
  return url;
}

Result<std::vector<Bar>> parse_candles(std::string_view body) {
  using result_t = Result<std::vector<Bar>>;
  const auto fail = [](std::string message) {
    return result_t::fail(make_error(ErrorCode::parse, std::move(message)));
  };

  simdjson::padded_string json(body);
  simdjson::ondemand::parser parser;
  simdjson::ondemand::document doc;
  if (parser.iterate(json).get(doc) != simdjson::SUCCESS) {
    return fail("candles: response is not valid JSON");
  }
  simdjson::ondemand::array rows;
  if (doc.get_array().get(rows) != simdjson::SUCCESS) {
    return fail("candles: response is not a JSON array");
  }

  std::vector<Bar> newest_first;
  std::size_t row_index = 0;
  for (auto row_result : rows) {
    simdjson::ondemand::array row;
    if (row_result.get_array().get(row) != simdjson::SUCCESS) {
      return fail("candles: row " + std::to_string(row_index) + " is not an array");
    }
    // time, low, high, open, close, volume
    std::array<double, 6> v{};
    std::size_t n = 0;
    for (auto item : row) {
      if (n >= v.size() || item.error() != simdjson::SUCCESS ||
          !read_number(item.value_unsafe(), v.at(n))) {
        return fail("candles: row " + std::to_string(row_index) + " is not 6 numbers");
      }
      ++n;
    }
    if (n != v.size()) {
      return fail("candles: row " + std::to_string(row_index) + " is not 6 numbers");
    }
    // Times are whole seconds; doubles hold those exactly well past year 2200.
    const auto time_s = static_cast<std::int64_t>(v[0]);
    if (static_cast<double>(time_s) != v[0] || time_s < 0 || time_s % candle_seconds != 0) {
      return fail("candles: row " + std::to_string(row_index) + " has a bad time");
    }
    Bar bar{};
    bar.ts_open_ns = time_s * ns_per_second;
    const std::array<std::pair<fixed*, double>, 5> fields{{{&bar.low, v[1]},
                                                           {&bar.high, v[2]},
                                                           {&bar.open, v[3]},
                                                           {&bar.close, v[4]},
                                                           {&bar.volume, v[5]}}};
    for (const auto& [dst, value] : fields) {
      auto converted = fixed_from_double(value);
      if (!converted) {
        return fail("candles: row " + std::to_string(row_index) + ": " + converted.error().message);
      }
      *dst = converted.value();
    }
    if (!newest_first.empty() && bar.ts_open_ns >= newest_first.back().ts_open_ns) {
      return fail("candles: row " + std::to_string(row_index) +
                  " is not older than the previous row");
    }
    newest_first.push_back(bar);
    ++row_index;
  }
  std::reverse(newest_first.begin(), newest_first.end());
  return result_t::ok(std::move(newest_first));
}

}  // namespace dantes
