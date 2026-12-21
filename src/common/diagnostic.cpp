#include "common/diagnostic.hpp"

#include <algorithm>

namespace vela {

const char* severity_name(Severity severity) {
    switch (severity) {
        case Severity::Error:
            return "error";
        case Severity::Warning:
            return "warning";
        case Severity::Note:
            return "note";
    }
    return "error";
}

Diagnostic& DiagnosticBag::error(std::string code, Span span, std::string message) {
    diagnostics_.push_back(Diagnostic{std::move(code), Severity::Error, std::move(message), span, {}});
    return diagnostics_.back();
}

Diagnostic& DiagnosticBag::warning(std::string code, Span span, std::string message) {
    diagnostics_.push_back(Diagnostic{std::move(code), Severity::Warning, std::move(message), span, {}});
    return diagnostics_.back();
}

Diagnostic& DiagnosticBag::note(std::string code, Span span, std::string message) {
    diagnostics_.push_back(Diagnostic{std::move(code), Severity::Note, std::move(message), span, {}});
    return diagnostics_.back();
}

bool DiagnosticBag::has_errors() const {
    return std::any_of(diagnostics_.begin(), diagnostics_.end(), [](const Diagnostic& d) {
        return d.severity == Severity::Error;
    });
}

bool DiagnosticBag::empty() const {
    return diagnostics_.empty();
}

std::size_t DiagnosticBag::error_count() const {
    return static_cast<std::size_t>(
        std::count_if(diagnostics_.begin(), diagnostics_.end(), [](const Diagnostic& d) {
            return d.severity == Severity::Error;
        }));
}

const std::vector<Diagnostic>& DiagnosticBag::all() const {
    return diagnostics_;
}

std::vector<Diagnostic>& DiagnosticBag::all() {
    return diagnostics_;
}

void DiagnosticBag::extend(DiagnosticBag&& other) {
    diagnostics_.insert(diagnostics_.end(),
                        std::make_move_iterator(other.diagnostics_.begin()),
                        std::make_move_iterator(other.diagnostics_.end()));
    other.diagnostics_.clear();
}

void DiagnosticBag::clear() {
    diagnostics_.clear();
}

} // namespace vela
