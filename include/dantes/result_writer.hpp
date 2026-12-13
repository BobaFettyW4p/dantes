#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

#include "dantes/engine.hpp"
#include "dantes/error.hpp"
#include "dantes/json.hpp"
#include "dantes/manifest.hpp"

namespace dantes {

// NOLINTNEXTLINE(readability-identifier-naming)  // contract name, as kFixedOne
inline constexpr int kResultSchemaVersion = 1;

// The git commit the binary was built from ("unknown" if it was built outside a checkout).
[[nodiscard]] std::string_view dantes_version();

// Result documents, laid out as in docs/result-schema.md. They hold no timestamps or durations.
[[nodiscard]] json make_ok_result(std::size_t index, const Manifest& manifest,
                                  const RunResult& run);
// `manifest` is null when the line could not be parsed.
[[nodiscard]] json make_error_result(std::size_t index, std::string_view message,
                                     const Manifest* manifest);

// Header `ts_open_ns,cash,position,equity`, one row per bar, exact decimals.
[[nodiscard]] std::string make_equity_csv(const RunResult& run);

// Writes `<dir>/<name>.tmp`, fsyncs it, then renames it to `<dir>/<name>`, so a reader (or a
// requeued task) never sees a half-written file. Creates `dir` if needed.
[[nodiscard]] Result<void> write_file_atomic(const std::filesystem::path& dir,
                                             const std::string& name, std::string_view contents);

// `<dir>/<index>.json`: the document as one line of text plus a newline.
[[nodiscard]] Result<void> write_result(const std::filesystem::path& dir, std::size_t index,
                                        const json& doc);

}  // namespace dantes
