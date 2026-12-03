#include "dantes/data_source.hpp"

#include <string>
#include <utility>

namespace dantes {

BarSource::BarSource(std::unique_ptr<BarReader> reader, std::chrono::seconds bar)
    : reader_(std::move(reader)), bar_(bar) {}

Result<std::optional<BarEvent>> BarSource::next() {
  using result_t = Result<std::optional<BarEvent>>;
  if (done_) return result_t::ok(std::nullopt);
  while (offset_ >= chunk_.size()) {
    chunk_ = reader_->next_chunk();
    offset_ = 0;
    if (chunk_.empty()) {
      done_ = true;
      return result_t::ok(std::nullopt);
    }
  }
  const Bar& bar = chunk_[offset_++];
  if (last_ts_ && bar.ts_open_ns <= *last_ts_) {
    done_ = true;
    return result_t::fail(Error{ErrorCode::corrupt, "bars not strictly increasing at index " +
                                                        std::to_string(index_) + ": ts " +
                                                        std::to_string(bar.ts_open_ns) + " after " +
                                                        std::to_string(*last_ts_)});
  }
  last_ts_ = bar.ts_open_ns;
  return result_t::ok(BarEvent{bar, index_++});
}

}  // namespace dantes
