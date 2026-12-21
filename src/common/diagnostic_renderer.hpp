#pragma once

#include "common/diagnostic.hpp"
#include "common/source.hpp"

#include <ostream>
#include <string>
#include <string_view>
#include <vector>

namespace vela {

// Human-readable rendering, e.g.
//
//   error[T001]: type mismatch: expected Int, found String
//    --> examples/bad.vela:4:21
//     |
//   4 |     val x: Int = "hi"
//     |                    ^^^^
//     = note: ...
void render_diagnostic_text(std::ostream& out, const SourceManager& sources, const Diagnostic& diagnostic);
void render_diagnostics_text(std::ostream& out, const SourceManager& sources,
                             const std::vector<Diagnostic>& diagnostics);

// JSON Lines (one diagnostic per line) for streaming consumers.
std::string diagnostic_to_json(const SourceManager& sources, const Diagnostic& diagnostic);

// A single JSON document: {"ok": bool, "diagnostics": [ ... ]}.
std::string json_report(const SourceManager& sources, const std::vector<Diagnostic>& diagnostics);
std::string json_escape(std::string_view text);

} // namespace vela
