#include "dantes/strategy.hpp"

#include <array>
#include <string>

#include "strategies/strategies.hpp"

namespace dantes {

namespace {

struct entry {
  std::string_view name;
  Result<std::unique_ptr<Strategy>> (*factory)(const Params&);
};

constexpr std::array<entry, 1> registry{{
    {"sma_cross", &make_sma_cross},
}};

}  // namespace

Result<std::unique_ptr<Strategy>> make_strategy(std::string_view name, const Params& params) {
  for (const entry& e : registry) {
    if (e.name == name) return e.factory(params);
  }
  return Result<std::unique_ptr<Strategy>>::fail(
      Error{ErrorCode::invalid_argument, "unknown strategy: " + std::string(name)});
}

}  // namespace dantes
