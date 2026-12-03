#pragma once

#include <memory>

#include "dantes/error.hpp"
#include "dantes/strategy.hpp"

// Factories for the registry in strategy.cpp. Add one per strategy.
namespace dantes {

[[nodiscard]] Result<std::unique_ptr<Strategy>> make_sma_cross(const Params& params);

}  // namespace dantes
