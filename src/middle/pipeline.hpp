#pragma once

#include "common/diagnostic.hpp"
#include "common/source.hpp"
#include "ir/bytecode.hpp"
#include "ir/hir.hpp"

#include <optional>

namespace vela {

struct CompiledProgram {
    std::optional<HirProgram> hir;
    std::optional<BytecodeProgram> bytecode;

    bool ok() const { return bytecode.has_value(); }
};

// Runs the full front end and bytecode compiler for one source file. On
// failure, diagnostics are populated in `diagnostics` and `ok()` is false.
CompiledProgram compile_program(const SourceManager& sources, FileId file,
                                DiagnosticBag& diagnostics, bool require_main = true);

} // namespace vela
