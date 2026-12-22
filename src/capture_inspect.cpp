#include "dantes/capture_inspect.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <set>
#include <utility>
#include <variant>

#include "cratchet/capture.hpp"
#include "cratchet/coinbase/parser.hpp"
#include "dantes/coinbase_rest.hpp"

namespace dantes {

namespace {

constexpr std::int64_t ns_per_s = 1'000'000'000;
constexpr std::int64_t gap_warning_ns = 5 * ns_per_s;

struct kind_and_product {
  std::string_view kind;
  std::string_view product;
};

kind_and_product classify(const cratchet::coinbase::message& message) {
  namespace cb = cratchet::coinbase;
  struct visitor {
    kind_and_product operator()(const cb::ticker& m) const { return {"ticker", m.product_id}; }
    kind_and_product operator()(const cb::heartbeat& m) const {
      return {"heartbeat", m.product_id};
    }
    kind_and_product operator()(const cb::subscriptions&) const { return {"subscriptions", {}}; }
    kind_and_product operator()(const cb::error_message&) const { return {"error", {}}; }
    kind_and_product operator()(const cb::snapshot& m) const { return {"snapshot", m.product_id}; }
    kind_and_product operator()(const cb::l2update& m) const { return {"l2update", m.product_id}; }
    kind_and_product operator()(const cb::match& m) const {
      return {m.last_match ? "last_match" : "match", m.product_id};
    }
    kind_and_product operator()(const cb::unknown&) const { return {"unknown", {}}; }
  };
  return std::visit(visitor{}, message);
}

void merge_counts(kind_counts& into, const kind_counts& from) {
  for (const auto& [kind, products] : from) {
    for (const auto& [product, count] : products) {
      into[kind][product] += count;
    }
  }
}

capture_file_report read_file(const std::string& path, cratchet::coinbase::parser& parser) {
  capture_file_report report;
  report.day = std::filesystem::path(path).stem().string();
  report.bytes = std::filesystem::file_size(path);
  cratchet::capture_reader reader(path);
  std::optional<std::int64_t> previous;
  while (const auto frame = reader.next()) {
    ++report.frames;
    if (!report.first_recv_ns) {
      report.first_recv_ns = frame->recv_ns;
    }
    report.last_recv_ns = frame->recv_ns;
    if (previous) {
      if (frame->recv_ns < *previous) {
        ++report.recv_out_of_order;
      } else {
        report.longest_gap_ns = std::max(report.longest_gap_ns, frame->recv_ns - *previous);
      }
    }
    previous = frame->recv_ns;
    const auto parsed = parser.parse(frame->msg);
    if (!parsed) {
      ++report.bad_frames;
      continue;
    }
    const auto [kind, product] = classify(parsed.value());
    ++report.by_kind[std::string(kind)][std::string(product)];
  }
  return report;
}

json counts_json(const kind_counts& counts) {
  json::object kinds;
  for (const auto& [kind, products] : counts) {
    json::object by_product;
    for (const auto& [product, count] : products) {
      by_product[product] = count;
    }
    kinds[kind] = std::move(by_product);
  }
  return kinds;
}

json::object common_fields(const capture_file_report& r) {
  json::object o;
  o["bytes"] = static_cast<std::int64_t>(r.bytes);
  o["frames"] = r.frames;
  o["bad_frames"] = r.bad_frames;
  o["first_recv"] = r.first_recv_ns ? json(format_recv_time(*r.first_recv_ns)) : json();
  o["last_recv"] = r.last_recv_ns ? json(format_recv_time(*r.last_recv_ns)) : json();
  o["recv_out_of_order"] = r.recv_out_of_order;
  o["longest_gap_s"] = static_cast<double>(r.longest_gap_ns) / static_cast<double>(ns_per_s);
  o["frames_by_kind"] = counts_json(r.by_kind);
  return o;
}

}  // namespace

Result<capture_inspection> inspect_captures(const std::string& dir, std::string_view first_day,
                                            std::string_view last_day) {
  using result_t = Result<capture_inspection>;
  capture_inspection out;
  try {
    const std::vector<std::string> paths =
        cratchet::capture_files_in_range(dir, first_day, last_day);
    if (paths.empty()) {
      return result_t::fail(
          Error{ErrorCode::io, "no capture files (<YYYY-MM-DD>.jsonl) in " + dir});
    }
    cratchet::coinbase::parser parser;
    for (const auto& path : paths) {
      capture_file_report file = read_file(path, parser);
      capture_file_report& t = out.total;
      t.bytes += file.bytes;
      t.frames += file.frames;
      t.bad_frames += file.bad_frames;
      t.recv_out_of_order += file.recv_out_of_order;
      t.longest_gap_ns = std::max(t.longest_gap_ns, file.longest_gap_ns);
      if (file.first_recv_ns && !t.first_recv_ns) {
        t.first_recv_ns = file.first_recv_ns;
      }
      if (file.last_recv_ns) {
        t.last_recv_ns = file.last_recv_ns;
      }
      merge_counts(t.by_kind, file.by_kind);
      out.files.push_back(std::move(file));
    }
  } catch (const std::exception& e) {
    return result_t::fail(Error{ErrorCode::io, std::string("capture read failed: ") + e.what()});
  }
  return result_t::ok(std::move(out));
}

std::size_t count_kind(const kind_counts& counts, std::string_view kind) {
  const auto it = counts.find(kind);
  std::size_t total = 0;
  if (it != counts.end()) {
    for (const auto& entry : it->second) {
      total += entry.second;
    }
  }
  return total;
}

std::vector<std::string> capture_warnings(const capture_file_report& r) {
  std::vector<std::string> w;
  if (count_kind(r.by_kind, "match") == 0) w.emplace_back("no_match_frames");
  if (count_kind(r.by_kind, "l2update") == 0) w.emplace_back("no_l2_frames");
  if (count_kind(r.by_kind, "ticker") == 0) w.emplace_back("no_ticker_frames");
  if (count_kind(r.by_kind, "heartbeat") == 0) w.emplace_back("no_heartbeat_frames");
  if (r.recv_out_of_order > 0) w.emplace_back("recv_not_monotonic");
  if (r.longest_gap_ns > gap_warning_ns) w.emplace_back("gap_over_5s");
  if (r.bad_frames > 0) w.emplace_back("bad_frames");
  if (count_kind(r.by_kind, "error") > 0) w.emplace_back("error_frames");
  std::sort(w.begin(), w.end());
  return w;
}

std::string format_recv_time(std::int64_t ns) {
  std::int64_t seconds = ns / ns_per_s;
  std::int64_t frac = ns % ns_per_s;
  if (frac < 0) {
    frac += ns_per_s;
    --seconds;
  }
  std::string text = format_rfc3339_utc(seconds);  // ends in 'Z'
  text.pop_back();
  std::array<char, 16> digits{};
  std::snprintf(digits.data(), digits.size(), ".%09lldZ", static_cast<long long>(frac));
  return text + digits.data();
}

json file_report_json(const capture_file_report& report) {
  json::object o = common_fields(report);
  o["type"] = "file";
  o["day"] = report.day;
  return o;
}

json summary_json(const capture_inspection& inspection) {
  const capture_file_report& total = inspection.total;
  json::object o = common_fields(total);
  o["type"] = "summary";
  o["files"] = inspection.files.size();
  std::set<std::string> seen;
  for (const auto& [kind, products] : total.by_kind) {
    for (const auto& entry : products) {
      if (!entry.first.empty()) seen.insert(entry.first);
    }
  }
  json::array products;
  for (const auto& p : seen) products.emplace_back(p);
  o["products"] = std::move(products);
  json::array warnings;
  for (const auto& w : capture_warnings(total)) warnings.emplace_back(w);
  o["warnings"] = std::move(warnings);
  return o;
}

}  // namespace dantes
