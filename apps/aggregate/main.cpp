// dantes-aggregate: collect <results>/<n>.json into one summary.csv and report missing or failed
// tasks. Column contract and exit codes: docs/result-schema.md.
#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "dantes/json.hpp"

namespace {

using namespace dantes;
namespace fs = std::filesystem;

constexpr int exit_ok = 0;
constexpr int exit_incomplete = 1;  // CSV written, but something is missing, failed or unexpected
constexpr int exit_usage = 2;       // bad command line, or the results could not be read/written

constexpr std::string_view usage =
    "usage: dantes-aggregate --results <dir> --expect <N> [--out <summary.csv>]\n"
    "  Collects <dir>/<n>.json for n in 0..N-1 into one CSV (default <dir>/summary.csv).\n"
    "  Missing indices go to stderr and to missing.txt next to the CSV.\n"
    "  Exit codes: 0 complete and all ok, 1 CSV written but tasks missing/failed/unexpected,\n"
    "  2 usage or I/O error.\n";

struct cli_args {
  fs::path results;
  std::size_t expect = 0;
  fs::path out;
};

std::optional<std::string> parse_args(int argc, char** argv, cli_args& args) {
  bool have_results = false;
  bool have_expect = false;
  for (int i = 1; i < argc; ++i) {
    const std::string_view flag = argv[i];
    if (flag != "--results" && flag != "--expect" && flag != "--out") {
      return "unknown argument '" + std::string(flag) + "'";
    }
    if (i + 1 >= argc) return "missing value for " + std::string(flag);
    const std::string_view value = argv[++i];
    if (flag == "--results") {
      args.results = value;
      have_results = true;
    } else if (flag == "--out") {
      args.out = value;
    } else {
      std::size_t n = 0;
      const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), n);
      if (ec != std::errc{} || ptr != value.data() + value.size() || value.empty()) {
        return "--expect must be a non-negative integer";
      }
      args.expect = n;
      have_expect = true;
    }
  }
  if (!have_results) return "missing --results";
  if (!have_expect) return "missing --expect";
  if (args.out.empty()) args.out = args.results / "summary.csv";
  return std::nullopt;
}

struct task_row {
  std::size_t index = 0;
  bool ok = false;
  std::string note;  // why the row is not ok (stderr only)
  std::string run_id;
  std::string strategy;
  std::map<std::string, std::string> params;   // name -> formatted
  std::map<std::string, std::string> metrics;  // name -> formatted
  std::map<std::string, std::string> fields;   // product, bar, start, end, fees_bps, ...
  std::string status;
};

std::string cell_text(const json& v) {
  if (v.is_null()) return "";
  if (v.is_string()) return v.as_string();
  return to_json_text(v);  // numbers (fixed formatting) and booleans
}

const json* find_member(const json& obj, std::string_view key) { return obj.find(key); }

task_row make_row(std::size_t index, const json& doc) {
  task_row row;
  row.index = index;
  if (!doc.is_object()) {
    row.status = "error";
    row.note = "result is not a JSON object";
    return row;
  }
  if (const json* v = find_member(doc, "run_id"); v != nullptr && v->is_string()) {
    row.run_id = v->as_string();
  }
  if (const json* m = find_member(doc, "manifest"); m != nullptr && m->is_object()) {
    if (const json* v = m->find("strategy"); v != nullptr) row.strategy = cell_text(*v);
    if (const json* p = m->find("params"); p != nullptr && p->is_object()) {
      for (const auto& [k, v] : p->as_object()) row.params[k] = cell_text(v);
    }
    for (const char* key : {"product", "bar", "start", "end", "fees_bps", "slippage_bps"}) {
      if (const json* v = m->find(key); v != nullptr) row.fields[key] = cell_text(*v);
    }
  }
  const json* idx = find_member(doc, "index");
  const json* st = find_member(doc, "status");
  if (st == nullptr || !st->is_string()) {
    row.status = "error";
    row.note = "result has no status";
  } else if (idx == nullptr || !idx->is_int() ||
             idx->as_int() != static_cast<std::int64_t>(index)) {
    row.status = "error";
    row.note = "result index does not match the file name";
  } else if (st->as_string() == "ok") {
    row.status = "ok";
    row.ok = true;
    if (const json* m = find_member(doc, "metrics"); m != nullptr && m->is_object()) {
      for (const auto& [k, v] : m->as_object()) row.metrics[k] = cell_text(v);
    }
  } else {
    row.status = "error";
    const json* e = find_member(doc, "error");
    row.note = (e != nullptr && e->is_string()) ? e->as_string() : "task failed";
  }
  return row;
}

std::string csv_escape(const std::string& s) {
  if (s.find_first_of(",\"\r\n") == std::string::npos) return s;
  std::string out = "\"";
  for (const char c : s) {
    if (c == '"') out += '"';
    out += c;
  }
  out += '"';
  return out;
}

void append_line(std::string& out, const std::vector<std::string>& cells) {
  for (std::size_t i = 0; i < cells.size(); ++i) {
    if (i != 0) out += ',';
    out += csv_escape(cells[i]);
  }
  out += '\n';
}

// Writes via <path>.tmp and rename, so readers never see a partial file.
bool write_file(const fs::path& path, const std::string& text) {
  fs::path tmp = path;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out << text;
    out.flush();
    if (!out) return false;
  }
  std::error_code ec;
  fs::rename(tmp, path, ec);
  return !ec;
}

std::optional<std::size_t> index_from_name(const fs::path& p) {
  if (p.extension() != ".json") return std::nullopt;
  const std::string stem = p.stem().string();
  std::size_t n = 0;
  const auto [ptr, ec] = std::from_chars(stem.data(), stem.data() + stem.size(), n);
  if (stem.empty() || ec != std::errc{} || ptr != stem.data() + stem.size()) return std::nullopt;
  // Only the canonical spelling ("7", not "07"), so one index cannot have two files.
  if (std::to_string(n) != stem) return std::nullopt;
  return n;
}

int run(const cli_args& args) {
  std::error_code ec;
  if (!fs::is_directory(args.results, ec)) {
    std::cerr << "dantes-aggregate: not a directory: " << args.results.string() << "\n";
    return exit_usage;
  }

  std::map<std::size_t, task_row> rows;  // sorted by index
  for (fs::directory_iterator it(args.results, ec), end; !ec && it != end; it.increment(ec)) {
    if (!it->is_regular_file()) continue;
    const auto index = index_from_name(it->path());
    if (!index) continue;
    std::ifstream in(it->path(), std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (!in && !in.eof()) {
      task_row row;
      row.index = *index;
      row.status = "error";
      row.note = "cannot read file";
      rows.emplace(*index, std::move(row));
      continue;
    }
    auto parsed = parse_json(text);
    if (!parsed) {
      task_row row;
      row.index = *index;
      row.status = "error";
      row.note = "invalid JSON: " + parsed.error().message;
      rows.emplace(*index, std::move(row));
      continue;
    }
    rows.emplace(*index, make_row(*index, parsed.value()));
  }
  if (ec) {
    std::cerr << "dantes-aggregate: cannot list " << args.results.string() << ": " << ec.message()
              << "\n";
    return exit_usage;
  }

  std::set<std::string> param_keys;
  std::set<std::string> metric_keys;
  for (const auto& [i, row] : rows) {
    for (const auto& [k, v] : row.params) param_keys.insert(k);
    for (const auto& [k, v] : row.metrics) metric_keys.insert(k);
  }

  std::string csv;
  std::vector<std::string> header{"index", "run_id", "strategy"};
  for (const auto& k : param_keys) header.push_back("params." + k);
  for (const char* k : {"product", "bar", "start", "end", "fees_bps", "slippage_bps", "status"}) {
    header.emplace_back(k);
  }
  for (const auto& k : metric_keys) header.push_back(k);
  append_line(csv, header);

  const auto lookup = [](const std::map<std::string, std::string>& m, const std::string& k) {
    const auto it = m.find(k);
    return it == m.end() ? std::string() : it->second;
  };
  for (const auto& [i, row] : rows) {
    std::vector<std::string> cells{std::to_string(i), row.run_id, row.strategy};
    for (const auto& k : param_keys) cells.push_back(lookup(row.params, k));
    for (const char* k : {"product", "bar", "start", "end", "fees_bps", "slippage_bps"}) {
      cells.push_back(lookup(row.fields, k));
    }
    cells.push_back(row.status);
    for (const auto& k : metric_keys) cells.push_back(lookup(row.metrics, k));
    append_line(csv, cells);
  }

  std::vector<std::size_t> missing;
  for (std::size_t i = 0; i < args.expect; ++i) {
    if (!rows.contains(i)) missing.push_back(i);
  }
  std::string missing_text;
  for (const std::size_t i : missing) missing_text += std::to_string(i) + "\n";

  const fs::path out_dir = args.out.has_parent_path() ? args.out.parent_path() : fs::path(".");
  fs::create_directories(out_dir, ec);
  const fs::path missing_path = out_dir / "missing.txt";
  if (!write_file(args.out, csv)) {
    std::cerr << "dantes-aggregate: cannot write " << args.out.string() << "\n";
    return exit_usage;
  }
  if (missing.empty()) {
    fs::remove(missing_path, ec);  // a stale list from an earlier, incomplete run
  } else if (!write_file(missing_path, missing_text)) {
    std::cerr << "dantes-aggregate: cannot write " << missing_path.string() << "\n";
    return exit_usage;
  }

  std::size_t n_error = 0;
  std::size_t n_unexpected = 0;
  for (const auto& [i, row] : rows) {
    if (i >= args.expect) {
      ++n_unexpected;
      std::cerr << "dantes-aggregate: unexpected result index " << i << " (expected < "
                << args.expect << ")\n";
    }
    if (!row.ok) {
      ++n_error;
      std::cerr << "dantes-aggregate: task " << i << " failed: " << row.note << "\n";
    }
  }
  if (!missing.empty()) {
    std::cerr << "dantes-aggregate: " << missing.size() << " missing:";
    for (const std::size_t i : missing) std::cerr << ' ' << i;
    std::cerr << "\n";
  }
  std::cerr << "dantes-aggregate: " << rows.size() << " results, " << missing.size() << " missing, "
            << n_error << " failed, " << n_unexpected << " unexpected\n";
  return (missing.empty() && n_error == 0 && n_unexpected == 0) ? exit_ok : exit_incomplete;
}

}  // namespace

int main(int argc, char** argv) {
  for (int i = 1; i < argc; ++i) {
    if (std::string_view(argv[i]) == "--help") {
      std::cout << usage;
      return exit_ok;
    }
  }
  cli_args args;
  if (const auto err = parse_args(argc, argv, args)) {
    std::cerr << "dantes-aggregate: " << *err << "\n" << usage;
    return exit_usage;
  }
  try {
    return run(args);
  } catch (const std::exception& e) {
    std::cerr << "dantes-aggregate: " << e.what() << "\n";
    return exit_usage;
  }
}
