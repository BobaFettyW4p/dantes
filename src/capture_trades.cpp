#include "dantes/capture_trades.hpp"

#include <exception>
#include <variant>
#include <vector>

#include "cratchet/capture.hpp"
#include "cratchet/coinbase/parser.hpp"
#include "dantes/fixed.hpp"

namespace dantes {

Result<capture_summary> read_capture_trades(const std::string& dir, std::string_view product,
                                            std::string_view first_day, std::string_view last_day,
                                            bar_builder& builder) {
  using result_t = Result<capture_summary>;
  capture_summary summary;
  try {
    std::vector<std::string> files = cratchet::capture_files_in_range(dir, first_day, last_day);
    if (files.empty()) {
      return result_t::fail(
          Error{ErrorCode::io, "no capture files (<YYYY-MM-DD>.jsonl) in " + dir});
    }
    summary.files = files.size();
    cratchet::capture_range_reader reader(std::move(files));
    cratchet::coinbase::parser parser;
    while (const auto frame = reader.next()) {
      if (summary.frames == 0) {
        summary.first_recv_ns = frame->recv_ns;
      }
      summary.last_recv_ns = frame->recv_ns;
      ++summary.frames;
      const auto parsed = parser.parse(frame->msg);
      if (!parsed) {
        ++summary.bad_frames;
        continue;
      }
      const auto* match = std::get_if<cratchet::coinbase::match>(&parsed.value());
      if (match == nullptr || match->last_match || match->product_id != product) {
        continue;
      }
      ++summary.matches;
      const auto price = fixed_from_double(match->price);
      const auto size = fixed_from_double(match->size);
      if (!price || !size) {
        ++summary.bad_frames;
        continue;
      }
      builder.add(trade{match->time_ns, match->trade_id, price.value(), size.value()});
    }
  } catch (const std::exception& e) {
    return result_t::fail(Error{ErrorCode::io, std::string("capture read failed: ") + e.what()});
  }
  return result_t::ok(summary);
}

}  // namespace dantes
