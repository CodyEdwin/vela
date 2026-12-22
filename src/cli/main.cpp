#include "cli/repl.hpp"
#include "common/diagnostic.hpp"
#include "common/diagnostic_renderer.hpp"
#include "common/source.hpp"
#include "common/version.hpp"
#include "format/archive.hpp"
#include "format/bytecode_codec.hpp"
#include "format/manifest.hpp"
#include "front/ast_json.hpp"
#include "front/lexer.hpp"
#include "front/parser.hpp"
#include "middle/pipeline.hpp"
#include "middle/project.hpp"
#include "vm/vm.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;

void print_usage(std::ostream& out) {
    out << "vela " << vela::kVelaVersion << " — the Vela programming language toolchain\n"
        << "\n"
        << "Usage:\n"
        << "  vela <command> [options]\n"
        << "\n"
        << "Commands:\n"
        << "  run <file.vela|file.vpk>    Compile and run a program or run a package\n"
        << "  check <file.vela|file.vpk>  Type-check/validate without running\n"
        << "  test <file.vela|file.vpk>   Compile and run top-level test blocks\n"
        << "  repl                        Start an interactive REPL (or read scripted input)\n"
        << "  ast <file.vela>             Parse a source file and print its AST as JSON\n"
        << "  build [file.vela|dir]       Compile and package into a .vpk archive\n"
        << "  list <file.vpk>             List the entries in a .vpk archive\n"
        << "  version                     Print the version\n"
        << "  help                        Show this help\n"
        << "\n"
        << "Options:\n"
        << "  --json              Emit machine-readable JSON diagnostics\n"
        << "  -cp, --classpath <paths>  Add source roots/archives (separated by ':')\n"
        << "  -o, --output <file> Output path for 'build'\n"
        << "  --library           Build a library package (no entry point)\n"
        << "  -h, --help          Show this help\n"
        << "  -V, --version       Print the version\n"
        << "\n"
        << "Exit codes: 0 success, 1 compile or runtime error, 2 usage or I/O error.\n";
}

vela::Diagnostic runtime_to_diagnostic(const vela::RuntimeError& error,
                                       const vela::SourceManager& sources) {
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

std::optional<std::string> read_text_file(const fs::path& path, std::string& error) {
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

bool has_suffix(const std::string& value, const std::string& suffix) {
    return value.size() >= suffix.size() &&
           value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string package_directory(const std::string& package) {
    std::string out;
    for (char ch : package) {
        out.push_back(ch == '.' ? '/' : ch);
    }
    return out;
}

void emit_diagnostics(std::ostream& out, const vela::SourceManager& sources,
                      const vela::DiagnosticBag& diagnostics, bool json) {
    if (json) {
        out << vela::json_report(sources, diagnostics.all());
    } else {
        vela::render_diagnostics_text(out, sources, diagnostics.all());
    }
}

int run_bytecode(const vela::BytecodeProgram& program, const vela::SourceManager& sources,
                 bool json) {
    vela::Vm vm(program, std::cout);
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

bool load_vpk(const std::string& path, vela::SourceManager& sources, vela::CompiledArtifact& out,
              std::string& error) {
    std::optional<vela::Archive> archive = vela::Archive::read_file(path, error);
    if (!archive) {
        return false;
    }
    const vela::ArchiveEntry* manifest_entry = archive->find("META-INF/MANIFEST.MF");
    if (manifest_entry == nullptr) {
        error = "missing META-INF/MANIFEST.MF";
        return false;
    }
    std::string manifest_error;
    if (!vela::parse_manifest(manifest_entry->data, manifest_error)) {
        error = "invalid manifest: " + manifest_error;
        return false;
    }
    const vela::ArchiveEntry* bytecode_entry = archive->find("META-INF/vela/program.velc");
    if (bytecode_entry == nullptr) {
        error = "missing META-INF/vela/program.velc";
        return false;
    }
    std::optional<vela::CompiledArtifact> decoded =
        vela::decode_artifact(bytecode_entry->data, error);
    if (!decoded) {
        return false;
    }
    for (const vela::SourceSnapshot& snapshot : decoded->sources) {
        (void)sources.add(snapshot.name, snapshot.text);
    }
    for (const vela::FunctionBytecode& function : decoded->program.functions) {
        if (function.file >= decoded->sources.size()) {
            error = "invalid bytecode: source file index out of range";
            return false;
        }
    }
    out = std::move(*decoded);
    return true;
}

int command_build(const std::vector<std::string>& args,
                  const std::vector<std::string>& classpath_entries,
                  const std::optional<std::string>& output_option, bool library_flag,
                  bool json) {
    fs::path input = args.size() > 1 ? fs::path(args[1]) : fs::path(".");
    fs::path project_dir;
    fs::path entry_path;
    std::vector<std::string> entries = classpath_entries;
    vela::ProjectManifest project_manifest;
    bool has_manifest = false;
    std::error_code ec;
    const bool input_is_directory = fs::is_directory(input, ec);
    if (input_is_directory) {
        project_dir = input;
        const fs::path manifest_path = project_dir / "vela.toml";
        if (!fs::is_regular_file(manifest_path, ec)) {
            std::cerr << "vela: no vela.toml found in '" << input.string() << "'\n";
            return 2;
        }
        std::string read_error;
        std::optional<std::string> text = read_text_file(manifest_path, read_error);
        if (!text) {
            std::cerr << "vela: cannot read '" << manifest_path.string() << "': " << read_error
                      << "\n";
            return 2;
        }
        std::string parse_error;
        std::optional<vela::ProjectManifest> parsed =
            vela::parse_project_manifest(*text, parse_error);
        if (!parsed) {
            std::cerr << "vela: invalid project manifest '" << manifest_path.string()
                      << "': " << parse_error << "\n";
            return 2;
        }
        project_manifest = std::move(*parsed);
        has_manifest = true;
        if (!project_manifest.main_source.empty()) {
            entry_path = project_dir / project_manifest.main_source;
        }
        if (!project_manifest.source_root.empty()) {
            entries.insert(entries.begin(), (project_dir / project_manifest.source_root).string());
        }
    } else if (fs::is_regular_file(input, ec)) {
        if (has_suffix(input.string(), ".vpk")) {
            return usage_error("'build' expects a .vela source file or project directory");
        }
        entry_path = input;
        project_dir = input.parent_path();
    } else if (!library_flag) {
        entry_path = input;
        project_dir = input.parent_path();
    }

    fs::path output_path;
    if (output_option) {
        output_path = *output_option;
    } else if (has_manifest && !project_manifest.output.empty()) {
        output_path = project_dir / project_manifest.output;
    } else if (has_manifest || input_is_directory) {
        std::string base = "app";
        if (has_manifest && !project_manifest.package_name.empty()) {
            const std::size_t dot = project_manifest.package_name.rfind('.');
            base = dot == std::string::npos ? project_manifest.package_name
                                            : project_manifest.package_name.substr(dot + 1);
        } else if (!input.filename().empty() && input.filename() != ".") {
            base = input.filename().string();
        }
        output_path = (project_dir.empty() ? fs::path(".") : project_dir) / (base + ".vpk");
    } else {
        output_path = fs::path(entry_path.stem().string() + ".vpk");
    }
    output_path = output_path.lexically_normal();

    vela::SourceManager sources;
    vela::DiagnosticBag diagnostics;
    vela::ProjectOptions options;
    const bool build_library = library_flag || (has_manifest && project_manifest.library);
    if (build_library && entry_path.empty()) {
        if (entries.empty()) {
            entries.push_back(project_dir.empty() ? "." : project_dir.string());
        }
        options.library_scan = true;
    }
    options.entry_path = entry_path.string();
    options.classpath = entries;
    options.require_main = !build_library;
    vela::ProjectResult project = vela::compile_project(sources, options, diagnostics);
    if (project.io_error) {
        if (project.io_message.rfind("cannot read ", 0) == 0) {
            std::cerr << "vela: " << project.io_message << "\n";
        } else {
            std::cerr << "vela: cannot read '" << entry_path.string() << "': "
                      << project.io_message << "\n";
        }
        return 2;
    }
    if (!project.compiled.ok() || diagnostics.has_errors()) {
        emit_diagnostics(std::cerr, sources, diagnostics, json);
        return 1;
    }

    vela::CompiledArtifact artifact;
    artifact.program = *project.compiled.bytecode;
    for (std::size_t id = 0; id < sources.size(); ++id) {
        const vela::SourceFile& file = sources.get(static_cast<vela::FileId>(id));
        artifact.sources.push_back(vela::SourceSnapshot{file.name, file.text});
    }
    std::string encode_error;
    std::string encoded;
    if (!vela::encode_artifact(artifact, encoded, encode_error)) {
        std::cerr << "vela: failed to encode bytecode: " << encode_error << "\n";
        return 1;
    }

    vela::ArchiveManifest manifest;
    manifest.vela_version = vela::kVelaVersion;
    manifest.package_name =
        has_manifest && !project_manifest.package_name.empty() ? project_manifest.package_name
                                                               : project.entry_package;
    manifest.package_version =
        has_manifest && !project_manifest.package_version.empty() ? project_manifest.package_version
                                                                  : "0.0.0";
    manifest.main_function = build_library ? std::string{} : project.entry_main_name;

    vela::Archive archive;
    archive.add("META-INF/MANIFEST.MF", vela::serialize_manifest(manifest));
    archive.add("META-INF/vela/program.velc", std::move(encoded));
    std::unordered_set<std::string> used_names;
    for (const vela::LoadedSourceInfo& info : project.loaded_sources) {
        if (!sources.has(info.file)) {
            continue;
        }
        std::string base = info.file_name.empty()
                               ? ("Source" + std::to_string(info.file) + ".vela")
                               : info.file_name;
        if (base.find("..") != std::string::npos) {
            base = fs::path(base).filename().string();
        }
        const std::string directory =
            info.package.empty() ? "" : package_directory(info.package) + "/";
        std::string name = "sources/" + directory + base;
        if (used_names.count(name) != 0) {
            const fs::path base_path(base);
            name = "sources/" + directory + base_path.stem().string() + "_" +
                   std::to_string(info.file) + base_path.extension().string();
        }
        used_names.insert(name);
        archive.add(name, sources.get(info.file).text);
    }

    std::string write_error;
    if (!archive.write_file(output_path.string(), write_error)) {
        std::cerr << "vela: cannot write '" << output_path.string() << "': " << write_error
                  << "\n";
        return 2;
    }
    std::cout << "built " << output_path.string() << "\n";
    return 0;
}

std::string json_quote(const std::string& value) {
    std::string out = "\"";
    const char* hex = "0123456789abcdef";
    for (const unsigned char ch : value) {
        switch (ch) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (ch < 0x20) {
                    out += "\\u00";
                    out.push_back(hex[(ch >> 4) & 0xF]);
                    out.push_back(hex[ch & 0xF]);
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out += "\"";
    return out;
}

int command_ast(const std::string& path, bool json) {
    if (has_suffix(path, ".vpk")) {
        std::cerr << "vela: 'ast' expects a .vela source file, not a .vpk archive\n";
        return 2;
    }
    std::error_code ec;
    if (fs::is_directory(path, ec)) {
        std::cerr << "vela: cannot read '" << path << "': is a directory\n";
        return 2;
    }
    std::string read_error;
    std::optional<std::string> text = read_text_file(path, read_error);
    if (!text) {
        std::cerr << "vela: cannot read '" << path << "': " << read_error << "\n";
        return 2;
    }
    vela::SourceManager sources;
    const vela::FileId file = sources.add(path, *text);
    vela::DiagnosticBag diagnostics;
    vela::Lexer lexer(file, sources.get(file).text, diagnostics);
    std::vector<vela::Token> tokens = lexer.tokenize();
    vela::Program program;
    if (!diagnostics.has_errors()) {
        vela::Parser parser(tokens, diagnostics);
        program = parser.parse_program();
    }
    if (diagnostics.has_errors()) {
        emit_diagnostics(std::cerr, sources, diagnostics, json);
        return 1;
    }
    std::cout << vela::ast_to_json(program, sources) << "\n";
    return 0;
}

int command_test(const std::string& path,
                 const std::vector<std::string>& classpath_entries, bool json) {
    vela::SourceManager sources;
    vela::CompiledArtifact artifact;
    vela::ProjectResult project_result;
    const vela::BytecodeProgram* program = nullptr;

    if (has_suffix(path, ".vpk")) {
        std::string load_error;
        if (!load_vpk(path, sources, artifact, load_error)) {
            std::cerr << "vela: cannot load '" << path << "': " << load_error << "\n";
            return 2;
        }
        program = &artifact.program;
    } else {
        vela::DiagnosticBag diagnostics;
        vela::ProjectOptions options;
        options.entry_path = path;
        options.classpath = classpath_entries;
        options.require_main = false;
        project_result = vela::compile_project(sources, options, diagnostics);
        if (project_result.io_error) {
            std::cerr << "vela: cannot read '" << path << "': " << project_result.io_message
                      << "\n";
            return 2;
        }
        if (!project_result.compiled.ok() || diagnostics.has_errors()) {
            emit_diagnostics(std::cerr, sources, diagnostics, json);
            return 1;
        }
        program = &*project_result.compiled.bytecode;
    }

    struct Outcome {
        std::string name;
        bool passed = true;
        std::string output;
        std::string error_code;
        std::string error_message;
        std::optional<vela::Diagnostic> diagnostic;
    };
    std::vector<Outcome> outcomes;
    outcomes.reserve(program->tests.size());
    int passed = 0;
    int failed = 0;

    for (const vela::TestInfo& test : program->tests) {
        Outcome outcome;
        outcome.name = test.name;
        if (test.function_index < 0 ||
            static_cast<std::size_t>(test.function_index) >= program->functions.size()) {
            outcome.passed = false;
            outcome.error_code = "R091";
            outcome.error_message = "invalid test function index";
            vela::Diagnostic diagnostic;
            diagnostic.code = outcome.error_code;
            diagnostic.severity = vela::Severity::Error;
            diagnostic.message = outcome.error_message;
            outcome.diagnostic = diagnostic;
            ++failed;
            outcomes.push_back(std::move(outcome));
            continue;
        }
        vela::BytecodeProgram single = *program;
        single.main_index = test.function_index;
        std::ostringstream captured;
        vela::Vm vm(single, captured);
        std::expected<void, vela::RuntimeError> result = vm.run();
        outcome.output = captured.str();
        if (!result) {
            outcome.passed = false;
            outcome.error_code = result.error().code;
            outcome.error_message = result.error().message;
            outcome.diagnostic = runtime_to_diagnostic(result.error(), sources);
            ++failed;
        } else {
            ++passed;
        }
        outcomes.push_back(std::move(outcome));
    }

    if (json) {
        std::cout << "{\"ok\":" << (failed == 0 ? "true" : "false")
                  << ",\"passed\":" << passed << ",\"failed\":" << failed
                  << ",\"tests\":[";
        for (std::size_t i = 0; i < outcomes.size(); ++i) {
            if (i != 0) {
                std::cout << ",";
            }
            const Outcome& outcome = outcomes[i];
            std::cout << "{\"name\":" << json_quote(outcome.name) << ",\"status\":"
                      << (outcome.passed ? "\"pass\"" : "\"fail\"");
            if (!outcome.passed) {
                std::cout << ",\"error\":{\"code\":" << json_quote(outcome.error_code)
                          << ",\"message\":" << json_quote(outcome.error_message) << "}";
            }
            std::cout << "}";
        }
        std::cout << "]}\n";
        return failed == 0 ? 0 : 1;
    }

    if (outcomes.empty()) {
        std::cout << "no tests found\n";
        return 0;
    }
    for (const Outcome& outcome : outcomes) {
        std::cout << (outcome.passed ? "ok " : "FAIL ") << outcome.name << "\n";
        if (!outcome.passed) {
            if (!outcome.output.empty()) {
                std::cerr << outcome.output;
            }
            if (outcome.diagnostic) {
                vela::render_diagnostics_text(std::cerr, sources,
                                              std::vector<vela::Diagnostic>{*outcome.diagnostic});
            }
        }
    }
    const std::size_t total = outcomes.size();
    std::cout << total << (total == 1 ? " test, " : " tests, ") << passed << " passed, "
              << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}

int command_list(const std::vector<std::string>& args) {
    const std::string& path = args[1];
    std::string error;
    std::optional<vela::Archive> archive = vela::Archive::read_file(path, error);
    if (!archive) {
        std::cerr << "vela: cannot read '" << path << "': " << error << "\n";
        return 2;
    }
    for (const vela::ArchiveEntry& entry : archive->entries()) {
        std::cout << entry.name << "\n";
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    bool json = false;
    bool library_flag = false;
    bool missing_option_value = false;
    std::string missing_option_name;
    std::vector<std::string> classpath_entries;
    std::optional<std::string> output_option;
    std::vector<std::string> args;

    const auto add_classpath_entries = [&](const std::string& value) {
#ifdef _WIN32
        constexpr char separator = ';';
#else
        constexpr char separator = ':';
#endif
        std::size_t start = 0;
        while (start <= value.size()) {
            const std::size_t end = value.find(separator, start);
            const std::string entry =
                end == std::string::npos ? value.substr(start) : value.substr(start, end - start);
            if (!entry.empty()) {
                classpath_entries.push_back(entry);
            }
            if (end == std::string::npos) {
                break;
            }
            start = end + 1;
        }
    };

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--json") {
            json = true;
        } else if (arg == "--library") {
            library_flag = true;
        } else if (arg == "-cp" || arg == "--classpath") {
            if (i + 1 >= argc) {
                missing_option_value = true;
                missing_option_name = arg;
                break;
            }
            add_classpath_entries(argv[++i]);
        } else if (arg.rfind("--classpath=", 0) == 0) {
            add_classpath_entries(arg.substr(std::string("--classpath=").size()));
        } else if (arg == "-o" || arg == "--output") {
            if (i + 1 >= argc) {
                missing_option_value = true;
                missing_option_name = arg;
                break;
            }
            output_option = argv[++i];
        } else if (arg.rfind("--output=", 0) == 0) {
            output_option = arg.substr(std::string("--output=").size());
        } else {
            args.push_back(arg);
        }
    }
    if (missing_option_value) {
        return usage_error("'" + missing_option_name + "' expects an argument");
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

    if (command == "repl") {
        if (args.size() != 1) {
            return usage_error("'repl' does not accept arguments");
        }
        if (json) {
            return usage_error("'repl' does not support '--json'");
        }
        if (library_flag || output_option.has_value()) {
            return usage_error("'repl' does not accept '--library' or '-o/--output'");
        }
        return vela::run_repl(classpath_entries);
    }
    if (command == "build") {
        if (args.size() > 2) {
            return usage_error("'build' expects at most one source file or project directory");
        }
        return command_build(args, classpath_entries, output_option, library_flag, json);
    }
    if (command == "list") {
        if (args.size() != 2) {
            return usage_error("'list' expects exactly one .vpk archive");
        }
        return command_list(args);
    }
    if (command == "test") {
        if (args.size() != 2) {
            return usage_error("'test' expects exactly one source file or .vpk archive");
        }
        return command_test(args[1], classpath_entries, json);
    }
    if (command == "ast") {
        if (args.size() != 2) {
            return usage_error("'ast' expects exactly one .vela source file");
        }
        return command_ast(args[1], json);
    }
    if (command != "run" && command != "check") {
        return usage_error("unknown command '" + command + "'");
    }
    if (args.size() != 2) {
        return usage_error("'" + command + "' expects exactly one source file or .vpk archive");
    }

    const std::string& path = args[1];
    if (has_suffix(path, ".vpk")) {
        vela::SourceManager sources;
        vela::CompiledArtifact artifact;
        std::string load_error;
        if (!load_vpk(path, sources, artifact, load_error)) {
            std::cerr << "vela: cannot load '" << path << "': " << load_error << "\n";
            return 2;
        }
        if (command == "check") {
            if (json) {
                std::cout << vela::json_report(sources, {});
            }
            return 0;
        }
        return run_bytecode(artifact.program, sources, json);
    }

    vela::SourceManager sources;
    vela::DiagnosticBag diagnostics;
    vela::ProjectOptions options;
    options.entry_path = path;
    options.classpath = classpath_entries;
    options.require_main = true;
    vela::ProjectResult project = vela::compile_project(sources, options, diagnostics);
    if (project.io_error) {
        std::cerr << "vela: cannot read '" << path << "': " << project.io_message << "\n";
        return 2;
    }
    vela::CompiledProgram& compiled = project.compiled;

    if (command == "check") {
        emit_diagnostics(std::cout, sources, diagnostics, json);
        return diagnostics.has_errors() ? 1 : 0;
    }

    // command == "run": diagnostics go to stderr so stdout stays the program's output.
    if (!compiled.ok()) {
        emit_diagnostics(std::cerr, sources, diagnostics, json);
        return 1;
    }
    return run_bytecode(*compiled.bytecode, sources, json);
}
