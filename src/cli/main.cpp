#include "common/diagnostic.hpp"
#include "common/diagnostic_renderer.hpp"
#include "common/source.hpp"
#include "common/version.hpp"
#include "middle/pipeline.hpp"
#include "vm/vm.hpp"

#include <cerrno>
#include <cstring>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

void print_usage(std::ostream& out) {
    out << "vela " << vela::kVelaVersion << " — the Vela programming language toolchain\n"
        << "\n"
        << "Usage:\n"
        << "  vela <command> [options]\n"
        << "\n"
        << "Commands:\n"
        << "  run <file.vela>     Compile and run a program\n"
        << "  check <file.vela>   Type-check a program without running it\n"
        << "  version             Print the version\n"
        << "  help                Show this help\n"
        << "\n"
        << "Options:\n"
        << "  --json              Emit machine-readable JSON diagnostics\n"
        << "  -h, --help          Show this help\n"
        << "  -V, --version       Print the version\n"
        << "\n"
        << "Exit codes: 0 success, 1 compile or runtime error, 2 usage or I/O error.\n";
}

std::optional<std::string> read_file(const std::string& path, std::string& error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = std::strerror(errno);
        return std::nullopt;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    if (input.bad()) {
        error = std::strerror(errno);
        return std::nullopt;
    }
    return buffer.str();
}

vela::Diagnostic runtime_to_diagnostic(const vela::RuntimeError& error, const vela::SourceManager& sources) {
    vela::Diagnostic diagnostic;
    diagnostic.code = error.code;
    diagnostic.severity = vela::Severity::Error;
    diagnostic.message = error.message;

    if (!error.trace.empty()) {
        const vela::TraceFrame& innermost = error.trace.front();
        diagnostic.span = vela::Span::make(innermost.file, innermost.offset, innermost.offset + 1);
        for (std::size_t i = 1; i < error.trace.size(); ++i) {
            const vela::TraceFrame& frame = error.trace[i];
            std::string note = "at " + frame.function;
            if (sources.has(frame.file)) {
                const vela::SourceFile& file = sources.get(frame.file);
                const vela::LineCol where = file.line_col(frame.offset);
                note += " (" + file.name + ":" + std::to_string(where.line) + ":" +
                        std::to_string(where.column) + ")";
            }
            diagnostic.notes.push_back(std::move(note));
        }
    }
    return diagnostic;
}

int usage_error(const std::string& message) {
    std::cerr << "vela: " << message << "\n"
              << "Run 'vela help' for usage.\n";
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    bool json = false;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--json") {
            json = true;
        } else {
            args.push_back(arg);
        }
    }

    if (args.empty()) {
        print_usage(std::cout);
        return 0;
    }

    const std::string& command = args[0];
    if (command == "help" || command == "--help" || command == "-h") {
        print_usage(std::cout);
        return 0;
    }
    if (command == "version" || command == "--version" || command == "-V") {
        std::cout << "vela " << vela::kVelaVersion << " (" << vela::kVelaVersionTag << ")\n";
        return 0;
    }
    if (command != "run" && command != "check") {
        return usage_error("unknown command '" + command + "'");
    }
    if (args.size() != 2) {
        return usage_error("'" + command + "' expects exactly one source file");
    }

    const std::string& path = args[1];
    std::string read_error;
    std::optional<std::string> text = read_file(path, read_error);
    if (!text) {
        std::cerr << "vela: cannot read '" << path << "': " << read_error << "\n";
        return 2;
    }

    vela::SourceManager sources;
    const vela::FileId file_id = sources.add(path, std::move(*text));
    vela::DiagnosticBag diagnostics;
    vela::CompiledProgram compiled = vela::compile_program(sources, file_id, diagnostics, true);

    if (command == "check") {
        if (json) {
            std::cout << vela::json_report(sources, diagnostics.all());
        } else {
            vela::render_diagnostics_text(std::cout, sources, diagnostics.all());
        }
        return diagnostics.has_errors() ? 1 : 0;
    }

    // command == "run": diagnostics go to stderr so stdout stays the program's output.
    if (!compiled.ok()) {
        if (json) {
            std::cerr << vela::json_report(sources, diagnostics.all());
        } else {
            vela::render_diagnostics_text(std::cerr, sources, diagnostics.all());
        }
        return 1;
    }

    vela::Vm vm(*compiled.bytecode, std::cout);
    std::expected<void, vela::RuntimeError> result = vm.run();
    if (!result) {
        const std::vector<vela::Diagnostic> runtime_diagnostics{
            runtime_to_diagnostic(result.error(), sources)};
        if (json) {
            std::cerr << vela::json_report(sources, runtime_diagnostics);
        } else {
            vela::render_diagnostics_text(std::cerr, sources, runtime_diagnostics);
        }
        return 1;
    }
    return 0;
}
