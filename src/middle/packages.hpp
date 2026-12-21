#pragma once

#include "common/diagnostic.hpp"
#include "common/source.hpp"
#include "front/ast.hpp"

#include <string>
#include <vector>

namespace vela {

// One parsed source file. The resolver rewrites package-qualified names in
// place and then merges all declarations into a single Program for sema.
struct CompilationUnit {
    FileId file = 0;
    Program program;
};

struct PackageResolveResult {
    Program program;
    std::string entry_main_name = "main";
};

// Resolves package declarations, imports, and top-level names across a set of
// compilation units, then merges the rewritten declarations into one Program.
// `entry_unit` names the unit whose package provides the program entry point.
PackageResolveResult resolve_packages(std::vector<CompilationUnit>& units, std::size_t entry_unit,
                                      const SourceManager& sources, DiagnosticBag& diagnostics);

} // namespace vela
