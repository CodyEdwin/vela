#include "common/diagnostic_renderer.hpp"

#include <algorithm>
#include <cstdio>
#include <sstream>

namespace vela {

namespace {

std::string format_uint(std::uint64_t value) {
    return std::to_string(value);
}

} // namespace

void render_diagnostic_text(std::ostream& out, const SourceManager& sources, const Diagnostic& diagnostic) {
    out << severity_name(diagnostic.severity) << '[' << diagnostic.code << "]: " << diagnostic.message << '\n';

    if (diagnostic.span.valid && sources.has(diagnostic.span.file)) {
        const SourceFile& file = sources.get(diagnostic.span.file);
        const LineCol start = file.line_col(diagnostic.span.begin);
        const std::string line_str = std::to_string(start.line);
        const std::string pad(line_str.size(), ' ');

        out << pad << "--> " << file.name << ':' << start.line << ':' << start.column << '\n';
        out << pad << " |\n";

        const std::string_view text = file.line_text(start.line);
        out << line_str << " | " << text << '\n';

        // Preserve tabs in the prefix so the caret lines up with the source.
        std::string prefix;
        const std::size_t prefix_len = start.column > 1 ? static_cast<std::size_t>(start.column - 1) : 0;
        prefix.reserve(prefix_len);
        for (std::size_t i = 0; i < prefix_len; ++i) {
            const char ch = i < text.size() ? text[i] : ' ';
            prefix.push_back(ch == '\t' ? '\t' : ' ');
        }

        std::uint32_t end_column = start.column + 1;
        if (diagnostic.span.end > diagnostic.span.begin) {
            const LineCol end = file.line_col(diagnostic.span.end);
            if (end.line == start.line) {
                end_column = std::max<std::uint32_t>(end.column, start.column + 1);
            } else {
                end_column = static_cast<std::uint32_t>(text.size()) + 1;
            }
        }
        const std::uint32_t max_end = static_cast<std::uint32_t>(text.size()) + 1;
        end_column = std::min<std::uint32_t>(end_column, std::max(max_end, start.column + 1));
        const std::size_t caret_len =
            std::max<std::size_t>(1, static_cast<std::size_t>(end_column - start.column));

        out << pad << " | " << prefix << std::string(caret_len, '^') << '\n';
        for (const std::string& note : diagnostic.notes) {
            out << pad << " = note: " << note << '\n';
        }
    } else {
        for (const std::string& note : diagnostic.notes) {
            out << "  = note: " << note << '\n';
        }
    }
}

void render_diagnostics_text(std::ostream& out, const SourceManager& sources,
                             const std::vector<Diagnostic>& diagnostics) {
    for (const Diagnostic& diagnostic : diagnostics) {
        render_diagnostic_text(out, sources, diagnostic);
    }
}

std::string json_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (const char ch : text) {
        const auto byte = static_cast<unsigned char>(ch);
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
            case '\b':
                out += "\\b";
                break;
            case '\f':
                out += "\\f";
                break;
            default:
                if (byte < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(byte));
                    out += buf;
                } else {
                    out.push_back(ch);
                }
                break;
        }
    }
    return out;
}

std::string diagnostic_to_json(const SourceManager& sources, const Diagnostic& diagnostic) {
    std::ostringstream out;
    out << '{';
    out << "\"code\":\"" << json_escape(diagnostic.code) << "\",";
    out << "\"severity\":\"" << severity_name(diagnostic.severity) << "\",";
    out << "\"message\":\"" << json_escape(diagnostic.message) << "\"";

    if (diagnostic.span.valid && sources.has(diagnostic.span.file)) {
        const SourceFile& file = sources.get(diagnostic.span.file);
        const LineCol start = file.line_col(diagnostic.span.begin);
        const LineCol end = file.line_col(diagnostic.span.end);
        out << ",\"file\":\"" << json_escape(file.name) << "\"";
        out << ",\"line\":" << format_uint(start.line);
        out << ",\"column\":" << format_uint(start.column);
        out << ",\"endLine\":" << format_uint(end.line);
        out << ",\"endColumn\":" << format_uint(end.column);
        out << ",\"offset\":" << format_uint(diagnostic.span.begin);
        out << ",\"length\":"
            << format_uint(diagnostic.span.end >= diagnostic.span.begin
                               ? diagnostic.span.end - diagnostic.span.begin
                               : 0);
    } else {
        out << ",\"file\":null,\"line\":null,\"column\":null,\"endLine\":null,\"endColumn\":null";
        out << ",\"offset\":null,\"length\":null";
    }

    out << ",\"notes\":[";
    for (std::size_t i = 0; i < diagnostic.notes.size(); ++i) {
        if (i != 0) {
            out << ',';
        }
        out << '"' << json_escape(diagnostic.notes[i]) << '"';
    }
    out << "]}";
    return out.str();
}

std::string json_report(const SourceManager& sources, const std::vector<Diagnostic>& diagnostics) {
    bool ok = true;
    for (const Diagnostic& diagnostic : diagnostics) {
        if (diagnostic.severity == Severity::Error) {
            ok = false;
            break;
        }
    }
    std::ostringstream out;
    out << "{\"ok\":" << (ok ? "true" : "false") << ",\"diagnostics\":[";
    for (std::size_t i = 0; i < diagnostics.size(); ++i) {
        if (i != 0) {
            out << ',';
        }
        out << diagnostic_to_json(sources, diagnostics[i]);
    }
    out << "]}\n";
    return out.str();
}

} // namespace vela
