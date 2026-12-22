#pragma once

#include "common/source.hpp"
#include "front/ast.hpp"

#include <string>

namespace vela {

// Serializes a parsed (pre-sema) Program as deterministic pretty-printed JSON.
// Names and types are unresolved syntax as written; each node carries spans
// with source file, byte offsets, and 1-based line/column positions.
std::string ast_to_json(const Program& program, const SourceManager& sources);

} // namespace vela
