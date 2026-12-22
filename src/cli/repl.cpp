#include "cli/repl.hpp"

#include "common/diagnostic.hpp"
#include "common/diagnostic_renderer.hpp"
#include "common/source.hpp"
#include "common/version.hpp"
#include "front/lexer.hpp"
#include "front/parser.hpp"
#include "middle/project.hpp"
#include "vm/vm.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <io.h>
#include <process.h>
#else
#include <unistd.h>
#endif

namespace vela {

namespace {

namespace fs = std::filesystem;

struct InputProbe {
    bool parse_ok = false;
    bool has_package = false;
    bool has_imports = false;
    bool has_declarations = false;
    bool has_main = false;
};

std::string trim_left(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() &&
           (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r' ||
            text[begin] == '\n')) {
        ++begin;
    }
    return std::string(text.substr(begin));
}

std::string trim(std::string_view text) {
    std::string out = trim_left(text);
    while (!out.empty() && (out.back() == ' ' || out.back() == '\t' || out.back() == '\r' ||
                            out.back() == '\n')) {
        out.pop_back();
    }
    return out;
}

bool starts_with(const std::string& text, std::string_view prefix) {
    return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
}

bool is_word_boundary(const std::string& text, std::size_t pos) {
    return pos >= text.size() || !(std::isalnum(static_cast<unsigned char>(text[pos])) ||
                                   text[pos] == '_');
}

bool starts_with_keyword(const std::string& text, std::string_view keyword) {
    return starts_with(text, keyword) && is_word_boundary(text, keyword.size());
}

InputProbe probe_input(const std::string& text) {
    InputProbe probe;
    SourceManager sources;
    DiagnosticBag bag;
    const FileId file = sources.add("<repl-input>", text);
    Lexer lexer(file, sources.get(file).text, bag);
    std::vector<Token> tokens = lexer.tokenize();
    if (bag.has_errors()) {
        return probe;
    }
    Parser parser(tokens, bag);
    Program program = parser.parse_program();
    probe.parse_ok = !bag.has_errors();
    if (!probe.parse_ok) {
        return probe;
    }
    probe.has_package = program.package.has_value();
    probe.has_imports = !program.imports.empty();
    probe.has_declarations = !program.functions.empty() || !program.classes.empty() ||
                             !program.interfaces.empty() || !program.enums.empty() ||
                             !program.records.empty() || !program.tests.empty();
    for (const FunctionDecl& fn : program.functions) {
        if (fn.name == "main") {
            probe.has_main = true;
        }
    }
    return probe;
}

bool looks_like_function_header(const std::string& text) {
    // Recognise `ReturnType name(...)` / `name<T>(...)` headers that are only
    // missing their opening brace, so the body can arrive on the next line.
    // Return types may be generic, nullable, or package-qualified.
    std::size_t i = 0;
    const auto skip_ws = [&]() {
        while (i < text.size() &&
               (text[i] == ' ' || text[i] == '\t' || text[i] == '\n' || text[i] == '\r')) {
            ++i;
        }
    };
    const auto skip_ident = [&]() -> bool {
        skip_ws();
        const std::size_t start = i;
        while (i < text.size() &&
               (std::isalnum(static_cast<unsigned char>(text[i])) || text[i] == '_')) {
            ++i;
        }
        return i > start;
    };
    const auto skip_type_args = [&]() {
        skip_ws();
        if (i >= text.size() || text[i] != '<') {
            return;
        }
        int depth = 0;
        while (i < text.size()) {
            if (text[i] == '<') {
                ++depth;
            } else if (text[i] == '>') {
                --depth;
                if (depth == 0) {
                    ++i;
                    break;
                }
            }
            ++i;
        }
    };
    const auto skip_type = [&]() -> bool {
        if (!skip_ident()) {
            return false;
        }
        while (true) {
            skip_type_args();
            skip_ws();
            if (i < text.size() && text[i] == '.') {
                ++i;
                if (!skip_ident()) {
                    return false;
                }
                continue;
            }
            break;
        }
        skip_ws();
        if (i < text.size() && text[i] == '?') {
            ++i;
        }
        return true;
    };
    if (text.empty() || text.back() != ')') {
        return false;
    }
    if (!skip_type()) {
        return false;
    }
    if (!skip_ident()) {
        return false;
    }
    skip_type_args();
    skip_ws();
    return i < text.size() && text[i] == '(';
}

enum class StringScan { Closed, Unterminated, Newline };

StringScan scan_string_literal(std::string_view text, std::size_t& i) {
    ++i; // opening quote
    while (i < text.size()) {
        const char ch = text[i];
        if (ch == '\n') {
            return StringScan::Newline;
        }
        if (ch == '\\') {
            i += 2;
            if (i > text.size()) {
                return StringScan::Unterminated;
            }
            if (text[i - 1] == '\n') {
                return StringScan::Newline;
            }
            continue;
        }
        if (ch == '"') {
            ++i;
            return StringScan::Closed;
        }
        if (ch == '{') {
            if (i + 1 < text.size() && text[i + 1] == '{') {
                i += 2;
                continue;
            }
            ++i;
            int depth = 1;
            while (i < text.size()) {
                const char inner = text[i];
                if (inner == '\n') {
                    return StringScan::Newline;
                }
                if (inner == '"') {
                    const StringScan nested = scan_string_literal(text, i);
                    if (nested != StringScan::Closed) {
                        return nested;
                    }
                    continue;
                }
                if (inner == '/' && i + 1 < text.size() &&
                    (text[i + 1] == '/' || text[i + 1] == '*')) {
                    // Interpolation expressions cannot contain comments/newlines.
                    return StringScan::Newline;
                }
                if (inner == '{') {
                    ++depth;
                    ++i;
                    continue;
                }
                if (inner == '}') {
                    --depth;
                    ++i;
                    if (depth == 0) {
                        break;
                    }
                    continue;
                }
                ++i;
            }
            if (depth != 0) {
                return StringScan::Unterminated;
            }
            continue;
        }
        if (ch == '}' && i + 1 < text.size() && text[i + 1] == '}') {
            i += 2;
            continue;
        }
        ++i;
    }
    return StringScan::Unterminated;
}

std::string strip_comments(std::string_view text) {
    std::string code;
    code.reserve(text.size());
    bool in_line_comment = false;
    bool in_block_comment = false;
    std::size_t i = 0;
    while (i < text.size()) {
        const char ch = text[i];
        const char next = i + 1 < text.size() ? text[i + 1] : '\0';
        if (in_line_comment) {
            if (ch == '\n') {
                in_line_comment = false;
                code.push_back('\n');
            }
            ++i;
            continue;
        }
        if (in_block_comment) {
            if (ch == '*' && next == '/') {
                in_block_comment = false;
                i += 2;
                code.push_back(' ');
            } else {
                ++i;
            }
            continue;
        }
        if (ch == '/' && next == '/') {
            in_line_comment = true;
            i += 2;
            continue;
        }
        if (ch == '/' && next == '*') {
            in_block_comment = true;
            i += 2;
            continue;
        }
        if (ch == '"') {
            const std::size_t start = i;
            const StringScan status = scan_string_literal(text, i);
            if (status == StringScan::Closed) {
                code.append(text.substr(start, i - start));
            } else {
                code.append(text.substr(start));
                i = text.size();
            }
            continue;
        }
        code.push_back(ch);
        ++i;
    }
    return code;
}

bool looks_like_test_header(const std::string& trimmed) {
    if (!starts_with_keyword(trimmed, "test")) {
        return false;
    }
    std::size_t i = 4;
    while (i < trimmed.size() &&
           (trimmed[i] == ' ' || trimmed[i] == '\t' || trimmed[i] == '\r' ||
            trimmed[i] == '\n')) {
        ++i;
    }
    return i == trimmed.size() || trimmed[i] == '"';
}

bool looks_like_declaration_start(const std::string& trimmed) {
    for (const char* keyword : {"import", "package", "class", "interface", "enum", "record",
                                "sealed", "public", "private"}) {
        if (starts_with_keyword(trimmed, keyword)) {
            return true;
        }
    }
    return false;
}

bool input_complete(const std::string& text) {
    int paren_depth = 0;
    int brace_depth = 0;
    int bracket_depth = 0;
    bool in_line_comment = false;
    bool in_block_comment = false;
    std::string code; // text minus comments, for trailing-operator/header checks
    code.reserve(text.size());
    std::size_t i = 0;
    while (i < text.size()) {
        const char ch = text[i];
        const char next = i + 1 < text.size() ? text[i + 1] : '\0';
        if (in_line_comment) {
            if (ch == '\n') {
                in_line_comment = false;
                code.push_back('\n');
            }
            ++i;
            continue;
        }
        if (in_block_comment) {
            if (ch == '*' && next == '/') {
                in_block_comment = false;
                i += 2;
                code.push_back(' ');
            } else {
                ++i;
            }
            continue;
        }
        if (ch == '/' && next == '/') {
            in_line_comment = true;
            i += 2;
            continue;
        }
        if (ch == '/' && next == '*') {
            in_block_comment = true;
            i += 2;
            continue;
        }
        if (ch == '"') {
            const std::size_t start = i;
            const StringScan status = scan_string_literal(text, i);
            if (status != StringScan::Closed) {
                // Unterminated literals/interpolations are errors (L002/L007),
                // not continuation prompts; let the lexer report them.
                return true;
            }
            code.append(text.substr(start, i - start));
            continue;
        }
        code.push_back(ch);
        if (ch == '(') {
            ++paren_depth;
        } else if (ch == ')') {
            --paren_depth;
        } else if (ch == '[') {
            ++bracket_depth;
        } else if (ch == ']') {
            --bracket_depth;
        } else if (ch == '{') {
            ++brace_depth;
        } else if (ch == '}') {
            --brace_depth;
        }
        ++i;
    }
    if (in_block_comment || paren_depth > 0 || brace_depth > 0 || bracket_depth > 0) {
        return false;
    }
    if (paren_depth < 0 || brace_depth < 0 || bracket_depth < 0) {
        return true; // Let the parser report the unmatched delimiter.
    }

    const std::string trimmed = trim(code);
    if (trimmed.empty()) {
        return true;
    }
    const char last = trimmed.back();
    if (std::string_view("+-*/%=<>&|.,").find(last) != std::string_view::npos) {
        return false;
    }
    if (last == ':') {
        return false;
    }
    // Control-flow/declaration headers without their opening brace continue on
    // the next line (e.g. `if (x)`, `class Foo`, `test "x"`).
    if (trimmed.find('{') == std::string::npos && trimmed.find(';') == std::string::npos) {
        for (const char* keyword :
             {"if", "else", "while", "for", "match", "class", "interface", "enum", "record",
              "sealed", "public", "private"}) {
            if (starts_with_keyword(trimmed, keyword)) {
                return false;
            }
        }
        if (looks_like_test_header(trimmed)) {
            return false;
        }
        if (looks_like_function_header(trimmed)) {
            return false;
        }
    }
    return true;
}

std::string trim_command(const std::string& line) {
    return trim(line);
}

bool stdin_is_tty() {
#ifdef _WIN32
    return _isatty(_fileno(stdin)) != 0;
#else
    return isatty(fileno(stdin)) != 0;
#endif
}

Diagnostic runtime_to_diagnostic(const RuntimeError& error, const SourceManager& sources) {
    Diagnostic diagnostic;
    diagnostic.code = error.code;
    diagnostic.severity = Severity::Error;
    diagnostic.message = error.message;
    if (!error.trace.empty()) {
        const TraceFrame& innermost = error.trace.front();
        diagnostic.span = Span::make(innermost.file, innermost.offset, innermost.offset + 1);
        for (std::size_t i = 1; i < error.trace.size(); ++i) {
            const TraceFrame& frame = error.trace[i];
            std::string note = "at " + frame.function;
            if (sources.has(frame.file)) {
                const SourceFile& file = sources.get(frame.file);
                const LineCol where = file.line_col(frame.offset);
                note += " (" + file.name + ":" + std::to_string(where.line) + ":" +
                        std::to_string(where.column) + ")";
            }
            diagnostic.notes.push_back(std::move(note));
        }
    }
    return diagnostic;
}

class SessionDirectory {
public:
    SessionDirectory() {
        std::error_code ec;
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
#ifdef _WIN32
        const auto pid = static_cast<long long>(_getpid());
#else
        const auto pid = static_cast<long long>(getpid());
#endif
        const std::string dir_name = "vela-repl-" + std::to_string(pid) + "-" +
                                     std::to_string(stamp);
        root_ = fs::temp_directory_path(ec) / dir_name;
        if (ec) {
            root_ = fs::path(dir_name);
        }
        ec.clear();
        if (!fs::create_directory(root_, ec)) {
            error_ = ec ? ec.message() : "path already exists";
            root_.clear();
            return;
        }
        created_ = true;
#ifndef _WIN32
        std::error_code permission_error;
        fs::permissions(root_, fs::perms::owner_all, fs::perm_options::replace,
                        permission_error);
        if (permission_error) {
            error_ = "cannot secure temporary directory: " + permission_error.message();
            std::error_code cleanup_error;
            fs::remove_all(root_, cleanup_error);
            created_ = false;
            root_.clear();
            return;
        }
#endif
        source_path_ = root_ / "repl.vela";
    }

    ~SessionDirectory() {
        if (created_) {
            std::error_code ec;
            fs::remove_all(root_, ec);
        }
    }

    bool ok() const { return error_.empty(); }
    const std::string& error() const { return error_; }
    const fs::path& source_path() const { return source_path_; }

    bool write(const std::string& text, std::string& error) const {
        std::ofstream output(source_path_, std::ios::binary | std::ios::trunc);
        if (!output) {
            error = std::strerror(errno);
            return false;
        }
        output << text;
        output.flush();
        if (!output) {
            error = std::strerror(errno);
            return false;
        }
        return true;
    }

private:
    fs::path root_;
    fs::path source_path_;
    std::string error_;
    bool created_ = false;
};

class ReplSession {
public:
    explicit ReplSession(const std::vector<std::string>& classpath_entries)
        : classpath_entries_(classpath_entries) {}

    bool initialize() {
        if (!directory_.ok()) {
            std::cerr << "vela: cannot create REPL workspace: " << directory_.error() << "\n";
            return false;
        }
        return true;
    }

    void run() {
        const bool interactive = stdin_is_tty();
        if (interactive) {
            std::cout << "Vela " << kVelaVersion
                      << " REPL — :help for commands, :quit to exit\n";
        }
        std::string buffer;
        while (true) {
            if (interactive) {
                std::cout << (buffer.empty() ? "vela> " : "...> ") << std::flush;
            }
            std::string line;
            if (!std::getline(std::cin, line)) {
                if (interactive) {
                    std::cout << "\n";
                }
                if (!buffer.empty()) {
                    process_input(buffer);
                }
                break;
            }
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            const std::string trimmed_line = trim(line);
            if (buffer.empty() && trimmed_line.empty()) {
                continue;
            }
            if (!trimmed_line.empty() && trimmed_line[0] == ':') {
                const std::string command = trim_command(trimmed_line);
                if (command == ":quit" || command == ":exit") {
                    return;
                }
                if (command == ":help") {
                    print_help();
                    continue;
                }
                if (command == ":reset") {
                    buffer.clear();
                    imports_source_.clear();
                    declarations_source_.clear();
                    std::cout << "session reset\n";
                    continue;
                }
                std::cerr << "unknown REPL command '" << command << "'; try :help\n";
                continue;
            }
            if (!buffer.empty()) {
                buffer += "\n";
            }
            buffer += line;
            if (!input_complete(buffer)) {
                continue;
            }
            process_input(buffer);
            buffer.clear();
        }
    }

private:
    void print_help() const {
        std::cout << "Vela REPL commands and input:\n"
                  << "  <expression>            Evaluate and print a value\n"
                  << "  <statement>;            Execute statements (local to this evaluation)\n"
                  << "  import ...;             Add persistent imports (before declarations)\n"
                  << "  <declaration>           Add persistent functions/classes/interfaces/enums/\n"
                  << "                          records/generic functions/test blocks\n"
                  << "  :reset                  Clear accumulated imports and declarations\n"
                  << "  :help                   Show this help\n"
                  << "  :quit, :exit            Leave the REPL\n"
                  << "Multiline blocks continue until delimiters are balanced.\n";
    }

    std::string build_source(bool require_main) const {
        std::string source = imports_source_;
        if (!declarations_source_.empty()) {
            source += "\n";
            source += declarations_source_;
        }
        if (require_main) {
            source += "\n";
            source += pending_main_;
        }
        return source;
    }

    bool compile_snapshot(bool require_main, SourceManager& sources,
                          CompiledProgram& compiled, DiagnosticBag& diagnostics) {
        std::string write_error;
        if (!directory_.write(build_source(require_main), write_error)) {
            std::cerr << "vela: cannot write REPL workspace: " << write_error << "\n";
            return false;
        }
        ProjectOptions options;
        options.entry_path = directory_.source_path().string();
        options.entry_display_name = "<repl>";
        options.classpath = classpath_entries_;
        options.require_main = require_main;
        ProjectResult project = compile_project(sources, options, diagnostics);
        if (project.io_error) {
            std::cerr << "vela: REPL workspace error: " << project.io_message << "\n";
            return false;
        }
        compiled = std::move(project.compiled);
        return true;
    }

    void process_input(const std::string& input) {
        const std::string trimmed = trim(strip_comments(input));
        if (trimmed.empty()) {
            return;
        }
        const InputProbe probe = probe_input(input);

        if (probe.parse_ok && probe.has_package) {
            std::cerr << "error: package declarations are not supported in the REPL\n";
            return;
        }
        if (probe.parse_ok && probe.has_imports && probe.has_declarations) {
            std::cerr << "error: enter imports and declarations separately\n";
            return;
        }

        if (probe.parse_ok && probe.has_imports) {
            const std::string candidate = imports_source_ + input + "\n";
            SourceManager sources;
            CompiledProgram compiled;
            DiagnosticBag diagnostics;
            const std::string saved = imports_source_;
            imports_source_ = candidate;
            const bool ok = compile_snapshot(false, sources, compiled, diagnostics);
            if (!ok || !compiled.ok() || diagnostics.has_errors()) {
                imports_source_ = saved;
                if (ok) {
                    render_diagnostics_text(std::cerr, sources, diagnostics.all());
                }
            }
            return;
        }

        const bool parsed_declarations = probe.parse_ok && probe.has_declarations;
        if (parsed_declarations || looks_like_declaration_start(trimmed)) {
            if (probe.has_main) {
                std::cerr << "error: defining 'main' is not supported in the REPL\n";
                return;
            }
            const std::string candidate = declarations_source_ + input + "\n";
            const std::string saved = declarations_source_;
            declarations_source_ = candidate;
            SourceManager sources;
            CompiledProgram compiled;
            DiagnosticBag diagnostics;
            const bool ok = compile_snapshot(false, sources, compiled, diagnostics);
            if (!ok || !compiled.ok() || diagnostics.has_errors()) {
                declarations_source_ = saved;
                if (ok) {
                    render_diagnostics_text(std::cerr, sources, diagnostics.all());
                }
            }
            return;
        }

        if (probe.parse_ok && !probe.has_imports && !probe.has_declarations) {
            // Empty/comment-only/semicolon-only input: nothing to evaluate.
            return;
        }

        const bool is_statement = !trimmed.empty() && trimmed.back() == ';';
        if (is_statement) {
            pending_main_ = "Void main() {\n" + input + "\n}\n";
        } else {
            pending_main_ = "Void main() {\n    println(\n" + input + "\n    );\n}\n";
        }
        SourceManager sources;
        CompiledProgram compiled;
        DiagnosticBag diagnostics;
        const bool ok = compile_snapshot(true, sources, compiled, diagnostics);
        pending_main_.clear();
        if (!ok) {
            return;
        }
        if (!compiled.ok() || diagnostics.has_errors()) {
            render_diagnostics_text(std::cerr, sources, diagnostics.all());
            return;
        }
        Vm vm(*compiled.bytecode, std::cout);
        std::expected<void, RuntimeError> result = vm.run();
        if (!result) {
            const std::vector<Diagnostic> runtime_diagnostics{
                runtime_to_diagnostic(result.error(), sources)};
            render_diagnostics_text(std::cerr, sources, runtime_diagnostics);
        }
    }

    std::vector<std::string> classpath_entries_;
    SessionDirectory directory_;
    std::string imports_source_;
    std::string declarations_source_;
    std::string pending_main_;
};

} // namespace

int run_repl(const std::vector<std::string>& classpath_entries) {
    ReplSession session(classpath_entries);
    if (!session.initialize()) {
        return 2;
    }
    session.run();
    return 0;
}

} // namespace vela
