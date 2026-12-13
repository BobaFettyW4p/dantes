// dantes-bt: run one backtest, the manifest line selected by --index, and write one result file.
// Formats and exit codes: docs/result-schema.md.
#include <charconv>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "dantes/bar_store.hpp"
#include "dantes/data_source.hpp"
#include "dantes/engine.hpp"
#include "dantes/manifest.hpp"
#include "dantes/result_writer.hpp"
#include "dantes/strategy.hpp"

namespace {

using namespace dantes;

constexpr int exit_ok = 0;
constexpr int exit_failed = 1;  // the task failed; an error result was written if possible
constexpr int exit_usage = 2;   // bad command line; nothing was written

constexpr std::string_view usage =
    "usage: dantes-bt --manifest <file.jsonl> --index <n> --results <dir> [--equity-csv]\n"
    "  Runs manifest line <n> (0-based) and writes <dir>/<n>.json (and <dir>/<n>.equity.csv\n"
    "  with --equity-csv). Exit codes: 0 ok, 1 run failed (error result written), 2 usage.\n";

struct cli_args {
  std::filesystem::path manifest;
  std::size_t index = 0;
  std::filesystem::path results;
  bool equity_csv = false;
};

// Returns an error message, or nullopt on success. `--help` is handled by the caller.
std::optional<std::string> parse_args(int argc, char** argv, cli_args& args) {
  bool have_manifest = false;
  bool have_index = false;
  bool have_results = false;
  for (int i = 1; i < argc; ++i) {
    const std::string_view flag = argv[i];
    if (flag == "--equity-csv") {
      args.equity_csv = true;
      continue;
    }
    if (flag != "--manifest" && flag != "--index" && flag != "--results") {
      return "unknown argument '" + std::string(flag) + "'";
    }
    if (i + 1 >= argc) return "missing value for " + std::string(flag);
    const std::string_view value = argv[++i];
    if (flag == "--manifest") {
      args.manifest = value;
      have_manifest = true;
    } else if (flag == "--results") {
      args.results = value;
      have_results = true;
    } else {
      const auto* end = value.data() + value.size();
      const auto [ptr, ec] = std::from_chars(value.data(), end, args.index);
      if (value.empty() || ec != std::errc{} || ptr != end) {
        return "bad --index '" + std::string(value) + "' (expected a non-negative integer)";
      }
      have_index = true;
    }
  }
  if (!have_manifest) return "missing --manifest";
  if (!have_index) return "missing --index";
  if (!have_results) return "missing --results";
  return std::nullopt;
}

// Reports a failed task on stderr and in an error result, and returns the exit code.
int fail(const cli_args& args, std::string_view message, const Manifest* manifest) {
  std::cerr << "dantes-bt: index " << args.index << ": " << message << '\n';
  const json doc = make_error_result(args.index, message, manifest);
  if (auto written = write_result(args.results, args.index, doc); !written) {
    std::cerr << "dantes-bt: also could not write the error result: " << written.error().message
              << '\n';
  }
  return exit_failed;
}

Result<RunResult> run_backtest(const Manifest& m) {
  using result_t = Result<RunResult>;
  auto strategy = make_strategy(m.strategy, m.params);
  if (!strategy) return result_t::fail(std::move(strategy.error()));

  const auto store = make_binary_bar_store(m.data_root);
  auto reader = store->read(BarKey{m.product, m.bar}, m.start_ns, m.end_ns);
  if (!reader) return result_t::fail(std::move(reader.error()));

  BarSource source(std::move(reader.value()), m.bar);
  auto run = engine::run(source, *strategy.value(), m.costs, m.initial_cash);
  if (!run) return run;
  if (run.value().equity_curve.empty()) {
    return result_t::fail(Error{
        ErrorCode::io, "no bars for " + m.product + " " + m.raw.find("bar")->as_string() + " in [" +
                           m.raw.find("start")->as_string() + ", " +
                           m.raw.find("end")->as_string() + ") under " + m.data_root.string()});
  }
  return run;
}

int run_task(const cli_args& args) {
  auto line = read_manifest_line(args.manifest, args.index);
  if (!line) return fail(args, line.error().message, nullptr);

  auto manifest = parse_manifest_line(line.value());
  if (!manifest) {
    return fail(args, "bad manifest line: " + manifest.error().message, nullptr);
  }

  auto run = run_backtest(manifest.value());
  if (!run) return fail(args, run.error().message, &manifest.value());

  // The equity curve goes first: a result file implies that its CSV is complete.
  if (args.equity_csv) {
    if (auto csv = write_file_atomic(args.results, std::to_string(args.index) + ".equity.csv",
                                     make_equity_csv(run.value()));
        !csv) {
      return fail(args, csv.error().message, &manifest.value());
    }
  }
  if (auto written = write_result(args.results, args.index,
                                  make_ok_result(args.index, manifest.value(), run.value()));
      !written) {
    std::cerr << "dantes-bt: index " << args.index << ": " << written.error().message << '\n';
    return exit_failed;
  }
  return exit_ok;
}

}  // namespace

int main(int argc, char** argv) {
  for (int i = 1; i < argc; ++i) {
    if (std::string_view(argv[i]) == "--help" || std::string_view(argv[i]) == "-h") {
      std::cout << usage;
      return exit_ok;
    }
  }
  cli_args args;
  if (const auto err = parse_args(argc, argv, args)) {
    std::cerr << "dantes-bt: " << *err << '\n' << usage;
    return exit_usage;
  }
  try {
    return run_task(args);
  } catch (const std::exception& e) {
    return fail(args, std::string("unexpected error: ") + e.what(), nullptr);
  }
}
