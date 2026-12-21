#pragma once

#include "common/source.hpp"

#include <string>
#include <vector>

namespace vela {

enum class Severity { Error, Warning, Note };

const char* severity_name(Severity severity);

// A user-facing diagnostic. `code` is a stable identifier such as "T001";
// `span` points into a SourceManager-owned file.
struct Diagnostic {
    std::string code;
    Severity severity = Severity::Error;
    std::string message;
    Span span;
    std::vector<std::string> notes;
};

class DiagnosticBag {
public:
    Diagnostic& error(std::string code, Span span, std::string message);
    Diagnostic& warning(std::string code, Span span, std::string message);
    Diagnostic& note(std::string code, Span span, std::string message);

    bool has_errors() const;
    bool empty() const;
    std::size_t error_count() const;
    const std::vector<Diagnostic>& all() const;
    std::vector<Diagnostic>& all();
    void extend(DiagnosticBag&& other);
    void clear();

private:
    std::vector<Diagnostic> diagnostics_;
};

} // namespace vela
