// dantes-bars: builds 1-minute bars from Cratchet captures, and diffs two bar stores.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cratchet/timestamp.hpp"
#include "dantes/bar_builder.hpp"
#include "dantes/bar_diff.hpp"
#include "dantes/bar_store.hpp"
#include "dantes/capture_inspect.hpp"
#include "dantes/capture_trades.hpp"
#include "dantes/coinbase_rest.hpp"
#include "dantes/fixed.hpp"
#include "dantes/json.hpp"

namespace {

using dantes::ns_per_second;

constexpr int exit_ok = 0;
constexpr int exit_failed = 1;  // build: error; diff: mismatches over tolerance
constexpr int exit_usage = 2;
constexpr int exit_error = 3;  // diff: could not read a store

void usage(std::ostream& to) {
  to << "usage: dantes-bars build --captures DIR --product P --out ROOT\n"
        "                         [--first-day YYYY-MM-DD] [--last-day YYYY-MM-DD]\n"
        "       dantes-bars diff --a ROOT --b ROOT --product P --start T --end T\n"
        "                        [--volume-tol-ppm N] [--gaps FILE]\n"
        "  build: 1m bars from the `match` frames of the daily capture files in DIR, written to "
        "the\n"
        "         bar store at ROOT (use a root separate from the REST bars). Only bars that the\n"
        "         capture saw completely are written. Prints one JSON line per gap in the trade "
        "ids\n"
        "         (dropped frames), then a JSON summary line with the complete range to pass to\n"
        "         diff. Exit 0, 1 on error, 2 on bad arguments.\n"
        "  diff:  compares the bars of [start, end) in two stores: OHLC exactly, volume within\n"
        "         N ppm (default 1000 = 0.1%). Prints one JSON line per mismatch, then a summary\n"
        "         line. Exit 0 within tolerance, 1 over it, 2 on bad arguments, 3 on a read "
        "error.\n"
        "  inspect: one pass over the capture files in DIR. Prints one `file` JSON line per file\n"
        "         and a `summary` line (counts by kind and product, `warnings`). With --require\n"
        "         (comma list of match, ticker, l2, heartbeat) exit 1 if any is absent. Exit 0\n"
        "         otherwise, 2 on bad arguments, 3 on an unreadable or malformed capture.\n"
        "  T is YYYY-MM-DD or RFC 3339 (UTC, minute aligned).\n";
}

std::optional<std::int64_t> parse_time_ns(std::string_view text) {
  if (text.size() == 10) {
    return cratchet::parse_rfc3339_ns(std::string(text) + "T00:00:00Z");
  }
  return cratchet::parse_rfc3339_ns(text);
}

std::string iso(std::int64_t ns) { return dantes::format_rfc3339_utc(ns / ns_per_second); }

// "--name value" pairs only. Returns an error message or nullopt.
std::optional<std::string> parse_pairs(const std::vector<std::string>& args,
                                       const std::vector<std::string>& allowed,
                                       std::vector<std::pair<std::string, std::string>>& out) {
  for (std::size_t i = 0; i < args.size(); i += 2) {
    if (std::find(allowed.begin(), allowed.end(), args[i]) == allowed.end()) {
      return "unknown argument: " + args[i];
    }
    if (i + 1 >= args.size() || args[i + 1].starts_with("--")) {
      return args[i] + " needs a value";
    }
    out.emplace_back(args[i], args[i + 1]);
  }
  return std::nullopt;
}

std::string get(const std::vector<std::pair<std::string, std::string>>& kv, std::string_view name) {
  std::string value;
  for (const auto& [k, v] : kv) {
    if (k == name) {
      value = v;  // the last occurrence wins
    }
  }
  return value;
}

void print_line(const dantes::json& value) { std::cout << dantes::to_json_text(value) << '\n'; }

// ---- build ------------------------------------------------------------------------------

int run_build(const std::vector<std::string>& args) {
  std::vector<std::pair<std::string, std::string>> kv;
  if (const auto err = parse_pairs(
          args, {"--captures", "--product", "--out", "--first-day", "--last-day"}, kv)) {
    std::cerr << "dantes-bars build: " << *err << '\n';
    usage(std::cerr);
    return exit_usage;
  }
  const std::string captures = get(kv, "--captures");
  const std::string product = get(kv, "--product");
  const std::string out_root = get(kv, "--out");
  if (captures.empty() || product.empty() || out_root.empty()) {
    std::cerr << "dantes-bars build: --captures, --product and --out are required\n";
    usage(std::cerr);
    return exit_usage;
  }
  const std::chrono::seconds bar(dantes::candle_seconds);
  dantes::bar_builder builder(bar);
  const auto summary = dantes::read_capture_trades(captures, product, get(kv, "--first-day"),
                                                   get(kv, "--last-day"), builder);
  if (!summary) {
    std::cerr << "dantes-bars build: " << summary.error().message << '\n';
    return exit_failed;
  }
  const dantes::capture_summary& cap = summary.value();
  if (cap.frames == 0) {
    std::cerr << "dantes-bars build: the capture files hold no frames\n";
    return exit_failed;
  }
  const auto range = dantes::capture_complete_range(cap.first_recv_ns, cap.last_recv_ns, bar);
  std::vector<dantes::Bar> bars = builder.bars();
  std::size_t partial = 0;
  if (range) {
    const std::size_t before = bars.size();
    std::erase_if(bars, [&](const dantes::Bar& b) {
      return b.ts_open_ns < range->start_ns || b.ts_open_ns >= range->end_ns;
    });
    partial = before - bars.size();
  } else {
    partial = bars.size();
    bars.clear();
  }
  if (!bars.empty()) {
    const auto store = dantes::make_binary_bar_store(out_root);
    if (auto written = store->write(dantes::BarKey{product, bar}, bars); !written) {
      std::cerr << "dantes-bars build: store write failed: " << written.error().message << '\n';
      return exit_failed;
    }
  }
  const std::int64_t bar_ns = dantes::candle_seconds * ns_per_second;
  const std::vector<dantes::trade_gap> gaps = builder.gaps();
  std::int64_t trades_missing = 0;
  for (const dantes::trade_gap& gap : gaps) {
    trades_missing += gap.missing();
    dantes::json::object g;
    g["type"] = "gap";
    g["product"] = product;
    g["first_missing_id"] = gap.first_missing_id;
    g["last_missing_id"] = gap.last_missing_id;
    g["missing"] = gap.missing();
    g["after"] = iso(gap.prev_time_ns);
    g["before"] = iso(gap.next_time_ns);
    // The minutes whose bars the missing trades could have changed.
    const std::int64_t lo = std::min(gap.prev_time_ns, gap.next_time_ns);
    const std::int64_t hi = std::max(gap.prev_time_ns, gap.next_time_ns);
    g["affected_start"] = iso(lo / bar_ns * bar_ns);
    g["affected_end"] = iso(hi / bar_ns * bar_ns + bar_ns);
    print_line(g);
  }
  dantes::json::object line;
  line["type"] = "build";
  line["product"] = product;
  line["bar_s"] = dantes::candle_seconds;
  line["files"] = cap.files;
  line["frames"] = cap.frames;
  line["bad_frames"] = cap.bad_frames;
  line["matches"] = cap.matches;
  line["trades"] = builder.stats().trades;
  line["duplicates"] = builder.stats().duplicates;
  line["trade_gaps"] = gaps.size();
  line["trades_missing"] = trades_missing;
  line["bars_written"] = bars.size();
  line["bars_partial_skipped"] = partial;
  line["capture_first_recv"] = iso(cap.first_recv_ns);
  line["capture_last_recv"] = iso(cap.last_recv_ns);
  if (range) {
    line["complete_start"] = iso(range->start_ns);
    line["complete_end"] = iso(range->end_ns);
  } else {
    line["complete_start"] = dantes::json();
    line["complete_end"] = dantes::json();
  }
  print_line(line);
  if (!range) {
    std::cerr << "dantes-bars build: the capture is too short to contain a complete minute\n";
    return exit_failed;
  }
  return exit_ok;
}

// ---- diff -------------------------------------------------------------------------------

dantes::json bar_json(const std::optional<dantes::Bar>& bar) {
  if (!bar) {
    return {};
  }
  dantes::json::object o;
  o["open"] = dantes::format_fixed(bar->open);
  o["high"] = dantes::format_fixed(bar->high);
  o["low"] = dantes::format_fixed(bar->low);
  o["close"] = dantes::format_fixed(bar->close);
  o["volume"] = dantes::format_fixed(bar->volume);
  return o;
}

dantes::json mismatch_json(const dantes::bar_mismatch& m) {
  dantes::json::object o;
  o["type"] = "mismatch";
  o["ts"] = iso(m.ts_open_ns);
  switch (m.kind) {
    case dantes::diff_kind::missing_a:
      o["kind"] = "missing_a";
      break;
    case dantes::diff_kind::missing_b:
      o["kind"] = "missing_b";
      break;
    case dantes::diff_kind::differs:
      o["kind"] = "differs";
      break;
  }
  dantes::json::array fields;
  if (m.open) fields.emplace_back("open");
  if (m.high) fields.emplace_back("high");
  if (m.low) fields.emplace_back("low");
  if (m.close) fields.emplace_back("close");
  if (m.volume) fields.emplace_back("volume");
  o["fields"] = std::move(fields);
  o["explained"] = m.explained;
  o["a"] = bar_json(m.a);
  o["b"] = bar_json(m.b);
  return o;
}

// The affected spans of the `gap` lines in a file (other lines, such as build's summary, are
// ignored).
dantes::Result<std::vector<dantes::time_span>> read_gap_spans(const std::string& path) {
  using result_t = dantes::Result<std::vector<dantes::time_span>>;
  std::ifstream in(path);
  if (!in) {
    return result_t::fail(dantes::Error{dantes::ErrorCode::io, "cannot read " + path});
  }
  std::vector<dantes::time_span> spans;
  std::string line;
  for (std::size_t number = 1; std::getline(in, line); ++number) {
    if (line.empty()) {
      continue;
    }
    const auto parsed = dantes::parse_json(line);
    if (!parsed || !parsed.value().is_object()) {
      return result_t::fail(dantes::Error{
          dantes::ErrorCode::parse, path + ":" + std::to_string(number) + ": not a JSON object"});
    }
    const dantes::json* type = parsed.value().find("type");
    if (type == nullptr || !type->is_string() || type->as_string() != "gap") {
      continue;
    }
    const dantes::json* start = parsed.value().find("affected_start");
    const dantes::json* end = parsed.value().find("affected_end");
    const auto start_ns =
        start != nullptr && start->is_string() ? parse_time_ns(start->as_string()) : std::nullopt;
    const auto end_ns =
        end != nullptr && end->is_string() ? parse_time_ns(end->as_string()) : std::nullopt;
    if (!start_ns || !end_ns) {
      return result_t::fail(dantes::Error{
          dantes::ErrorCode::parse,
          path + ":" + std::to_string(number) + ": gap line without affected_start/affected_end"});
    }
    spans.push_back({*start_ns, *end_ns});
  }
  return result_t::ok(std::move(spans));
}

dantes::Result<std::vector<dantes::Bar>> read_all(const std::string& root,
                                                  const dantes::BarKey& key, std::int64_t start_ns,
                                                  std::int64_t end_ns) {
  using result_t = dantes::Result<std::vector<dantes::Bar>>;
  if (!std::filesystem::exists(root)) {
    return result_t::fail(
        dantes::Error{dantes::ErrorCode::io, "bar store root does not exist: " + root});
  }
  const auto store = dantes::make_binary_bar_store(root);
  auto reader = store->read(key, start_ns, end_ns);
  if (!reader) {
    return result_t::fail(reader.error());
  }
  std::vector<dantes::Bar> bars;
  for (auto chunk = reader.value()->next_chunk(); !chunk.empty();
       chunk = reader.value()->next_chunk()) {
    bars.insert(bars.end(), chunk.begin(), chunk.end());
  }
  return result_t::ok(std::move(bars));
}

int run_diff(const std::vector<std::string>& args) {
  std::vector<std::pair<std::string, std::string>> kv;
  if (const auto err = parse_pairs(
          args, {"--a", "--b", "--product", "--start", "--end", "--volume-tol-ppm", "--gaps"},
          kv)) {
    std::cerr << "dantes-bars diff: " << *err << '\n';
    usage(std::cerr);
    return exit_usage;
  }
  const std::string root_a = get(kv, "--a");
  const std::string root_b = get(kv, "--b");
  const std::string product = get(kv, "--product");
  const auto start = parse_time_ns(get(kv, "--start"));
  const auto end = parse_time_ns(get(kv, "--end"));
  if (root_a.empty() || root_b.empty() || product.empty() || !start || !end) {
    std::cerr << "dantes-bars diff: --a, --b, --product and valid --start and --end are required\n";
    usage(std::cerr);
    return exit_usage;
  }
  const std::int64_t bar_ns = dantes::candle_seconds * ns_per_second;
  if (*start % bar_ns != 0 || *end % bar_ns != 0 || *start >= *end) {
    std::cerr << "dantes-bars diff: --start and --end must be minute aligned with start < end\n";
    return exit_usage;
  }
  std::int64_t tol_ppm = 1000;
  if (const std::string text = get(kv, "--volume-tol-ppm"); !text.empty()) {
    char* tail = nullptr;
    const long long parsed = std::strtoll(text.c_str(), &tail, 10);
    if (tail == text.c_str() || *tail != '\0' || parsed < 0 || parsed > 1'000'000) {
      std::cerr << "dantes-bars diff: bad --volume-tol-ppm: " << text << '\n';
      return exit_usage;
    }
    tol_ppm = parsed;
  }
  const dantes::BarKey key{product, std::chrono::seconds(dantes::candle_seconds)};
  const auto bars_a = read_all(root_a, key, *start, *end);
  if (!bars_a) {
    std::cerr << "dantes-bars diff: A: " << bars_a.error().message << '\n';
    return exit_error;
  }
  const auto bars_b = read_all(root_b, key, *start, *end);
  if (!bars_b) {
    std::cerr << "dantes-bars diff: B: " << bars_b.error().message << '\n';
    return exit_error;
  }
  if (bars_a.value().empty() && bars_b.value().empty()) {
    std::cerr << "dantes-bars diff: neither store has bars for " << product << " in the window;"
              << " nothing was compared\n";
    return exit_error;
  }
  std::vector<dantes::bar_mismatch> mismatches;
  dantes::diff_summary s = dantes::diff_bars(bars_a.value(), bars_b.value(), tol_ppm, mismatches);
  if (const std::string gaps_path = get(kv, "--gaps"); !gaps_path.empty()) {
    const auto spans = read_gap_spans(gaps_path);
    if (!spans) {
      std::cerr << "dantes-bars diff: " << spans.error().message << '\n';
      return exit_error;
    }
    dantes::mark_explained(mismatches, spans.value(), s);
  }
  for (const auto& m : mismatches) {
    print_line(mismatch_json(m));
  }
  dantes::json::object line;
  line["type"] = "summary";
  line["product"] = product;
  line["start"] = iso(*start);
  line["end"] = iso(*end);
  line["bars_a"] = s.bars_a;
  line["bars_b"] = s.bars_b;
  line["matched"] = s.matched;
  line["missing_a"] = s.missing_a;
  line["missing_b"] = s.missing_b;
  line["differs"] = s.differs;
  line["explained"] = s.explained;
  line["unexplained"] = s.missing_a + s.missing_b + s.differs - s.explained;
  line["volume_tol_ppm"] = tol_ppm;
  line["ok"] = s.ok();
  print_line(line);
  return s.ok() ? exit_ok : exit_failed;
}

// ---- inspect ----------------------------------------------------------------------------

bool is_day(std::string_view text) {
  if (text.size() != 10 || text[4] != '-' || text[7] != '-') {
    return false;
  }
  return std::all_of(text.begin(), text.end(),
                     [](char c) { return c == '-' || (c >= '0' && c <= '9'); });
}

// "match" -> kind name in the counts; "l2" -> "l2update".
std::optional<std::string> required_kind(std::string_view name) {
  if (name == "match" || name == "ticker" || name == "heartbeat") {
    return std::string(name);
  }
  if (name == "l2") {
    return "l2update";
  }
  return std::nullopt;
}

int run_inspect(const std::vector<std::string>& args) {
  std::vector<std::pair<std::string, std::string>> kv;
  if (const auto err =
          parse_pairs(args, {"--captures", "--first-day", "--last-day", "--require"}, kv)) {
    std::cerr << "dantes-bars inspect: " << *err << '\n';
    usage(std::cerr);
    return exit_usage;
  }
  const std::string captures = get(kv, "--captures");
  const std::string first_day = get(kv, "--first-day");
  const std::string last_day = get(kv, "--last-day");
  if (captures.empty()) {
    std::cerr << "dantes-bars inspect: --captures is required\n";
    usage(std::cerr);
    return exit_usage;
  }
  for (const std::string* day : {&first_day, &last_day}) {
    if (!day->empty() && !is_day(*day)) {
      std::cerr << "dantes-bars inspect: days are YYYY-MM-DD, got " << *day << '\n';
      return exit_usage;
    }
  }
  std::vector<std::pair<std::string, std::string>> required;  // (name given, kind)
  if (const std::string list = get(kv, "--require"); !list.empty()) {
    std::size_t pos = 0;
    while (pos <= list.size()) {
      const std::size_t comma = std::min(list.find(',', pos), list.size());
      const std::string name = list.substr(pos, comma - pos);
      const auto kind = required_kind(name);
      if (!kind) {
        std::cerr << "dantes-bars inspect: --require takes match, ticker, l2, heartbeat; got '"
                  << name << "'\n";
        return exit_usage;
      }
      required.emplace_back(name, *kind);
      pos = comma + 1;
    }
  }
  const auto inspection = dantes::inspect_captures(captures, first_day, last_day);
  if (!inspection) {
    std::cerr << "dantes-bars inspect: " << inspection.error().message << '\n';
    return exit_error;
  }
  for (const auto& file : inspection.value().files) {
    print_line(dantes::file_report_json(file));
  }
  print_line(dantes::summary_json(inspection.value()));
  int code = exit_ok;
  for (const auto& [name, kind] : required) {
    if (dantes::count_kind(inspection.value().total.by_kind, kind) == 0) {
      std::cerr << "dantes-bars inspect: required kind absent: " << name << '\n';
      code = exit_failed;
    }
  }
  return code;
}

int run(const std::vector<std::string>& args) {
  if (args.empty() || args[0] == "--help" || args[0] == "-h") {
    usage(args.empty() ? std::cerr : std::cout);
    return args.empty() ? exit_usage : exit_ok;
  }
  const std::vector<std::string> rest(args.begin() + 1, args.end());
  if (args[0] == "build") {
    return run_build(rest);
  }
  if (args[0] == "diff") {
    return run_diff(rest);
  }
  if (args[0] == "inspect") {
    return run_inspect(rest);
  }
  std::cerr << "dantes-bars: unknown subcommand: " << args[0] << '\n';
  usage(std::cerr);
  return exit_usage;
}

}  // namespace

int main(int argc, char** argv) {
  try {
    return run(std::vector<std::string>(argv + 1, argv + argc));
  } catch (const std::exception& e) {
    std::cerr << "dantes-bars: " << e.what() << '\n';
    return exit_error;
  }
}
