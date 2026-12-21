#pragma once

#include "common/diagnostic.hpp"
#include "common/source.hpp"
#include "middle/pipeline.hpp"
#include "vm/vm.hpp"

#include <sstream>
#include <string>
#include <vector>

namespace vela_test {

inline bool has_diagnostic(const vela::DiagnosticBag& bag, const std::string& code) {
    for (const vela::Diagnostic& diagnostic : bag.all()) {
        if (diagnostic.code == code) {
            return true;
        }
    }
    return false;
}

inline std::vector<std::string> diagnostic_codes(const vela::DiagnosticBag& bag) {
    std::vector<std::string> codes;
    for (const vela::Diagnostic& diagnostic : bag.all()) {
        codes.push_back(diagnostic.code);
    }
    return codes;
}

inline std::size_t count_code(const vela::DiagnosticBag& bag, const std::string& code) {
    std::size_t count = 0;
    for (const vela::Diagnostic& diagnostic : bag.all()) {
        if (diagnostic.code == code) {
            ++count;
        }
    }
    return count;
}

inline std::size_t count_code(const std::vector<vela::Diagnostic>& diagnostics, const std::string& code) {
    std::size_t count = 0;
    for (const vela::Diagnostic& diagnostic : diagnostics) {
        if (diagnostic.code == code) {
            ++count;
        }
    }
    return count;
}

inline bool any_message_contains(const vela::DiagnosticBag& bag, const std::string& text) {
    for (const vela::Diagnostic& diagnostic : bag.all()) {
        if (diagnostic.message.find(text) != std::string::npos) {
            return true;
        }
    }
    return false;
}

struct RunResult {
    bool compiled = false;
    bool runtime_error = false;
    std::string output;
    std::string error_code;
    std::string error_message;
    std::vector<std::string> trace_functions;
    std::vector<vela::Diagnostic> diagnostics;
};

inline vela::DiagnosticBag analyze_source(const std::string& source, bool require_main = true) {
    vela::SourceManager sources;
    const vela::FileId file = sources.add("test.vela", source);
    vela::DiagnosticBag bag;
    (void)vela::compile_program(sources, file, bag, require_main);
    return bag;
}

inline RunResult run_source(const std::string& source, bool require_main = true) {
    vela::SourceManager sources;
    const vela::FileId file = sources.add("test.vela", source);
    vela::DiagnosticBag bag;
    vela::CompiledProgram compiled = vela::compile_program(sources, file, bag, require_main);

    RunResult result;
    result.compiled = compiled.ok();
    result.diagnostics = bag.all();
    if (!compiled.ok()) {
        return result;
    }

    std::ostringstream output;
    vela::Vm vm(*compiled.bytecode, output);
    auto run = vm.run();
    result.output = output.str();
    if (!run) {
        result.runtime_error = true;
        result.error_code = run.error().code;
        result.error_message = run.error().message;
        for (const vela::TraceFrame& frame : run.error().trace) {
            result.trace_functions.push_back(frame.function);
        }
    }
    return result;
}

} // namespace vela_test
