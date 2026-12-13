// dantes-backfill: fills a BarStore with 1-minute bars from Coinbase REST candles.
#include <curl/curl.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "cratchet/backoff.hpp"
#include "cratchet/timestamp.hpp"
#include "dantes/bar_store.hpp"
#include "dantes/coinbase_rest.hpp"

namespace {

using dantes::candle_seconds;
using dantes::ns_per_second;

constexpr std::string_view default_base_url = "https://api.exchange.coinbase.com";
constexpr int exit_failed = 1;
constexpr int exit_usage = 2;

struct options {
  std::vector<std::string> products;
  std::int64_t start_ns = 0;
  std::int64_t end_ns = 0;
  std::filesystem::path out;
  double rate = 3.0;  // requests per second
  int retries = 6;    // retries per window, after the first attempt
  bool force = false;
  bool dry_run = false;
  std::string base_url{default_base_url};
};

void usage(std::ostream& to) {
  to << "usage: dantes-backfill (--product P | --products P1,P2) --start T --end T --out DIR\n"
        "         [--rate REQ_PER_S] [--retries N] [--force] [--dry-run]\n"
        "  T is YYYY-MM-DD or RFC 3339 (UTC, minute aligned); the range is [start, end).\n"
        "  Resumes after the last stored bar unless --force is given.\n";
}

std::optional<std::int64_t> parse_time_ns(std::string_view text) {
  if (text.size() == 10) {
    return cratchet::parse_rfc3339_ns(std::string(text) + "T00:00:00Z");
  }
  return cratchet::parse_rfc3339_ns(text);
}

std::vector<std::string> split_commas(std::string_view text) {
  std::vector<std::string> out;
  std::size_t pos = 0;
  while (pos <= text.size()) {
    const std::size_t comma = std::min(text.find(',', pos), text.size());
    if (comma > pos) {
      out.emplace_back(text.substr(pos, comma - pos));
    }
    pos = comma + 1;
  }
  return out;
}

// Returns an error message, or nullopt on success. `help` is set for --help.
std::optional<std::string> parse_args(const std::vector<std::string>& args, options& opt,
                                      bool& help) {
  std::optional<std::int64_t> start;
  std::optional<std::int64_t> end;
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string& arg = args[i];
    const auto value = [&]() -> std::optional<std::string> {
      return i + 1 < args.size() ? std::optional<std::string>(args[++i]) : std::nullopt;
    };
    if (arg == "--help" || arg == "-h") {
      help = true;
      return std::nullopt;
    }
    if (arg == "--force") {
      opt.force = true;
    } else if (arg == "--dry-run") {
      opt.dry_run = true;
    } else if (arg == "--product" || arg == "--products" || arg == "--start" || arg == "--end" ||
               arg == "--out" || arg == "--rate" || arg == "--retries" || arg == "--base-url") {
      const auto v = value();
      if (!v) {
        return arg + " needs a value";
      }
      if (arg == "--product" || arg == "--products") {
        for (auto& p : split_commas(*v)) {
          opt.products.push_back(std::move(p));
        }
      } else if (arg == "--start" || arg == "--end") {
        const auto ns = parse_time_ns(*v);
        if (!ns) {
          return "bad time for " + arg + ": " + *v;
        }
        (arg == "--start" ? start : end) = ns;
      } else if (arg == "--out") {
        opt.out = *v;
      } else if (arg == "--base-url") {
        opt.base_url = *v;
      } else {
        char* tail = nullptr;
        const double number = std::strtod(v->c_str(), &tail);
        if (tail == v->c_str() || *tail != '\0' || !(number > 0.0) || number > 1000.0) {
          return "bad value for " + arg + ": " + *v;
        }
        if (arg == "--rate") {
          opt.rate = number;
        } else {
          opt.retries = static_cast<int>(number);
        }
      }
    } else {
      return "unknown argument: " + arg;
    }
  }
  if (opt.products.empty() || !start || !end || opt.out.empty()) {
    return "--product(s), --start, --end and --out are required";
  }
  opt.start_ns = *start;
  opt.end_ns = *end;
  return std::nullopt;
}

struct http_response {
  long status = 0;  // 0: transport failure
  std::string body;
  std::string error;
};

class curl_session {
 public:
  curl_session() : handle_(curl_easy_init()) {}
  curl_session(const curl_session&) = delete;
  curl_session& operator=(const curl_session&) = delete;
  curl_session(curl_session&&) = delete;
  curl_session& operator=(curl_session&&) = delete;
  ~curl_session() { curl_easy_cleanup(handle_); }

  [[nodiscard]] bool ok() const { return handle_ != nullptr; }

  http_response get(const std::string& url) {
    http_response response;
    curl_easy_setopt(handle_, CURLOPT_URL, url.c_str());
    curl_easy_setopt(handle_, CURLOPT_USERAGENT, "dantes-backfill/0.1");
    curl_easy_setopt(handle_, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(handle_, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(handle_, CURLOPT_WRITEFUNCTION, &curl_session::on_write);
    curl_easy_setopt(handle_, CURLOPT_WRITEDATA, &response.body);
    std::array<char, CURL_ERROR_SIZE> error_buffer{};
    curl_easy_setopt(handle_, CURLOPT_ERRORBUFFER, error_buffer.data());
    const CURLcode code = curl_easy_perform(handle_);
    if (code != CURLE_OK) {
      response.error =
          error_buffer.front() != '\0' ? error_buffer.data() : curl_easy_strerror(code);
      return response;
    }
    curl_easy_getinfo(handle_, CURLINFO_RESPONSE_CODE, &response.status);
    return response;
  }

 private:
  static std::size_t on_write(char* data, std::size_t size, std::size_t count, void* user) {
    static_cast<std::string*>(user)->append(data, size * count);
    return size * count;
  }
  CURL* handle_;
};

// Keeps the request rate at or below `rate` per second.
class pacer {
 public:
  explicit pacer(double rate)
      : interval_(std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(1.0 / rate))) {}
  void wait() {
    std::this_thread::sleep_until(next_);
    next_ = std::chrono::steady_clock::now() + interval_;
  }

 private:
  std::chrono::steady_clock::duration interval_;
  std::chrono::steady_clock::time_point next_ = std::chrono::steady_clock::now();
};

bool retryable(const http_response& r) {
  return r.status == 0 || r.status == 429 || r.status >= 500;
}

// Fetches and parses one window, retrying 429, 5xx and transport errors with backoff.
dantes::Result<std::vector<dantes::Bar>> fetch_window(curl_session& session, pacer& rate_limit,
                                                      const options& opt,
                                                      const std::string& product,
                                                      const dantes::candle_window& window) {
  using result_t = dantes::Result<std::vector<dantes::Bar>>;
  const std::string url = dantes::build_candles_url(opt.base_url, product, window);
  cratchet::backoff backoff(std::chrono::milliseconds(500), std::chrono::seconds(30));
  for (int attempt = 0;; ++attempt) {
    rate_limit.wait();
    const http_response r = session.get(url);
    std::string failure;
    if (r.status == 200) {
      auto bars = dantes::parse_candles(r.body);
      if (bars) {
        return bars;
      }
      return result_t::fail(bars.error());  // a malformed body will not fix itself
    }
    failure = r.status == 0 ? "transport error: " + r.error : "HTTP " + std::to_string(r.status);
    if (!retryable(r) || attempt >= opt.retries) {
      failure += " for ";
      failure += url;
      return result_t::fail(dantes::Error{dantes::ErrorCode::io, std::move(failure)});
    }
    const auto delay = backoff.next();
    std::cerr << "  " << failure << "; retry " << attempt + 1 << '/' << opt.retries << " in "
              << delay.count() << " ms\n";
    std::this_thread::sleep_for(delay);
  }
}

// ts_open_ns of the last stored bar in [start_ns, end_ns), if any.
dantes::Result<std::optional<std::int64_t>> last_stored(dantes::BarStore& store,
                                                        const dantes::BarKey& key,
                                                        std::int64_t start_ns,
                                                        std::int64_t end_ns) {
  using result_t = dantes::Result<std::optional<std::int64_t>>;
  auto reader = store.read(key, start_ns, end_ns);
  if (!reader) {
    return result_t::fail(reader.error());
  }
  std::optional<std::int64_t> last;
  for (auto chunk = reader.value()->next_chunk(); !chunk.empty();
       chunk = reader.value()->next_chunk()) {
    last = chunk.back().ts_open_ns;
  }
  return result_t::ok(last);
}

int backfill_product(const options& opt, dantes::BarStore& store, curl_session& session,
                     pacer& rate_limit, const std::string& product) {
  const dantes::BarKey key{product, std::chrono::seconds(candle_seconds)};
  std::int64_t from_ns = opt.start_ns;
  if (!opt.force && !opt.dry_run) {
    auto last = last_stored(store, key, opt.start_ns, opt.end_ns);
    if (!last) {
      std::cerr << product << ": cannot read the store: " << last.error().message << '\n';
      return exit_failed;
    }
    if (const auto stored_ns = last.value()) {
      from_ns = *stored_ns + candle_seconds * ns_per_second;
      std::cout << product << ": resuming after "
                << dantes::format_rfc3339_utc(*stored_ns / ns_per_second) << '\n';
    }
  }
  from_ns = std::min(from_ns, opt.end_ns);
  auto windows = dantes::candle_window_iterator::create(from_ns, opt.end_ns);
  if (!windows) {
    std::cerr << product << ": " << windows.error().message << '\n';
    return exit_failed;
  }
  const std::int64_t total_s = (opt.end_ns - from_ns) / ns_per_second;
  std::int64_t done_s = 0;
  std::size_t stored = 0;
  while (const auto window = windows.value().next()) {
    if (opt.dry_run) {
      std::cout << dantes::build_candles_url(opt.base_url, product, *window) << '\n';
      continue;
    }
    auto bars = fetch_window(session, rate_limit, opt, product, *window);
    if (!bars) {
      std::cerr << product << ": window " << dantes::format_rfc3339_utc(window->start_s)
                << " failed: " << bars.error().message << '\n';
      return exit_failed;
    }
    // Keep only bars inside the window, whatever the server returned.
    std::erase_if(bars.value(), [&](const dantes::Bar& b) {
      return b.ts_open_ns < window->start_s * ns_per_second ||
             b.ts_open_ns >= window->end_s * ns_per_second;
    });
    if (auto written = store.write(key, bars.value()); !written) {
      std::cerr << product << ": store write failed: " << written.error().message << '\n';
      return exit_failed;
    }
    stored += bars.value().size();
    done_s += window->end_s - window->start_s;
    std::cout << product << ": " << dantes::format_rfc3339_utc(window->end_s) << ' '
              << 100 * done_s / total_s << "% (" << stored << " bars)\n"
              << std::flush;
  }
  if (!opt.dry_run) {
    std::cout << product << ": done, " << stored << " bars written\n";
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  const std::vector<std::string> args(argv + 1, argv + argc);
  options opt;
  bool help = false;
  if (const auto err = parse_args(args, opt, help)) {
    std::cerr << "dantes-backfill: " << *err << '\n';
    usage(std::cerr);
    return exit_usage;
  }
  if (help) {
    usage(std::cout);
    return 0;
  }
  if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
    std::cerr << "dantes-backfill: curl initialisation failed\n";
    return exit_failed;
  }
  int rc = 0;
  {
    const auto store = dantes::make_binary_bar_store(opt.out);
    curl_session session;
    pacer rate_limit(opt.rate);
    if (!session.ok()) {
      std::cerr << "dantes-backfill: curl initialisation failed\n";
      rc = exit_failed;
    }
    for (const auto& product : opt.products) {
      if (rc != 0) {
        break;
      }
      rc = backfill_product(opt, *store, session, rate_limit, product);
    }
  }
  curl_global_cleanup();
  return rc;
}
