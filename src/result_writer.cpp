#include "dantes/result_writer.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <system_error>
#include <utility>

#ifndef DANTES_GIT_SHA
#define DANTES_GIT_SHA "unknown"
#endif

namespace dantes {

namespace fs = std::filesystem;

std::string_view dantes_version() { return DANTES_GIT_SHA; }

namespace {

json::object result_base(std::size_t index, std::string_view status, const Manifest* manifest) {
  json::object doc;
  doc["schema_version"] = kResultSchemaVersion;
  doc["index"] = index;
  doc["dantes_version"] = std::string(dantes_version());
  doc["status"] = std::string(status);
  if (manifest != nullptr) {
    doc["run_id"] = manifest->run_id;
    doc["manifest"] = manifest->raw;
  }
  return doc;
}

Error io_error(const std::string& what, const fs::path& path, int err) {
  return Error{ErrorCode::io, what + " " + path.string() + ": " +
                                  std::error_code(err, std::generic_category()).message()};
}

}  // namespace

json make_ok_result(std::size_t index, const Manifest& manifest, const RunResult& run) {
  json::object doc = result_base(index, "ok", &manifest);
  const Metrics& m = run.metrics;
  json::object metrics;
  metrics["total_return"] = m.total_return;
  metrics["cagr"] = m.cagr;
  metrics["volatility"] = m.volatility;
  metrics["sharpe"] = m.sharpe;
  metrics["max_drawdown"] = m.max_drawdown;
  metrics["max_drawdown_bars"] = m.max_drawdown_bars;
  metrics["trades"] = m.trades;
  metrics["win_rate"] = m.win_rate;
  metrics["exposure"] = m.exposure;
  metrics["turnover"] = m.turnover;
  doc["metrics"] = std::move(metrics);
  doc["n_bars"] = run.equity_curve.size();
  return {std::move(doc)};
}

json make_error_result(std::size_t index, std::string_view message, const Manifest* manifest) {
  json::object doc = result_base(index, "error", manifest);
  doc["error"] = std::string(message);
  return {std::move(doc)};
}

std::string make_equity_csv(const RunResult& run) {
  std::string out = "ts_open_ns,cash,position,equity\n";
  for (const EquityPoint& e : run.equity_curve) {
    out += std::to_string(e.ts_open_ns) + "," + format_fixed(e.cash) + "," +
           format_fixed(e.position) + "," + format_fixed(e.equity) + "\n";
  }
  return out;
}

Result<void> write_file_atomic(const fs::path& dir, const std::string& name,
                               std::string_view contents) {
  using result_t = Result<void>;
  std::error_code ec;
  fs::create_directories(dir, ec);
  if (ec) {
    return result_t::fail(io_error("cannot create directory", dir, ec.value()));
  }
  const fs::path final_path = dir / name;
  const fs::path tmp = dir / (name + ".tmp");
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
  const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  if (fd < 0) return result_t::fail(io_error("cannot create", tmp, errno));

  int err = 0;
  std::size_t done = 0;
  while (done < contents.size()) {
    const ssize_t n = ::write(fd, contents.data() + done, contents.size() - done);
    if (n < 0) {
      if (errno == EINTR) continue;
      err = errno;
      break;
    }
    done += static_cast<std::size_t>(n);
  }
  if (err == 0 && ::fsync(fd) != 0) err = errno;
  if (::close(fd) != 0 && err == 0) err = errno;
  if (err == 0 && ::rename(tmp.c_str(), final_path.c_str()) != 0) err = errno;
  if (err != 0) {
    ::unlink(tmp.c_str());
    return result_t::fail(io_error("cannot write", final_path, err));
  }
  return result_t::ok({});
}

Result<void> write_result(const fs::path& dir, std::size_t index, const json& doc) {
  return write_file_atomic(dir, std::to_string(index) + ".json", to_json_text(doc) + "\n");
}

}  // namespace dantes
