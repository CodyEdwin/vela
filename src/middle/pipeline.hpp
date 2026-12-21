#pragma once

#include "common/diagnostic.hpp"
#include "common/source.hpp"
#include "ir/bytecode.hpp"
#include "ir/hir.hpp"
#include "middle/packages.hpp"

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

// Resolves packages/imports across multiple parsed units, merges them, and runs
// sema plus bytecode compilation. The entry unit's package supplies `main`.
CompiledProgram compile_units(const SourceManager& sources, std::vector<CompilationUnit>& units,
                              std::size_t entry_unit, DiagnosticBag& diagnostics,
                              bool require_main = true);

} // namespace vela
