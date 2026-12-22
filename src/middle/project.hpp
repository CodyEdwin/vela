#pragma once

#include "common/diagnostic.hpp"
#include "common/source.hpp"
#include "middle/pipeline.hpp"

#include <string>
#include <vector>

namespace vela {

struct ProjectOptions {
    std::string entry_path;           // path to the entry .vela source file
    std::string entry_display_name;   // optional display name for the entry source (REPL)
    std::vector<std::string> classpath; // directories or .vpk archives
    bool require_main = true;
    bool library_scan = false; // compile every .vela file under source roots (no entry file)
};

struct LoadedSourceInfo {
    FileId file = 0;
    std::string package;
    std::string file_name;
};

struct ProjectResult {
    CompiledProgram compiled;
    std::vector<LoadedSourceInfo> loaded_sources;
    std::string entry_package;
    std::string entry_main_name = "main";
    bool io_error = false;
    std::string io_message; // populated when io_error is true
};

// Loads an entry source file plus all same-package siblings and transitively
// imported packages from the classpath/package roots, resolves packages and
// imports, and compiles the whole program.
ProjectResult compile_project(SourceManager& sources, const ProjectOptions& options,
                              DiagnosticBag& diagnostics);

} // namespace vela
