#pragma once

#include "common/diagnostic.hpp"
#include "front/token.hpp"

#include <cstdint>
#include <string_view>
#include <vector>

namespace vela {

// Converts source text into tokens. The returned vector is never empty and
// always ends with an EndOfFile token. Lexical errors are appended to the
// DiagnosticBag; tokenization continues after errors.
//
// `base_offset` is added to every span offset. It lets the parser re-lex an
// interpolated expression fragment while keeping spans in the original file.
class Lexer {
public:
    Lexer(FileId file, std::string_view source, DiagnosticBag& diagnostics,
          std::uint32_t base_offset = 0);
    std::vector<Token> tokenize();

private:
    char peek(std::size_t offset = 0) const;
    bool at_end() const;
    void advance();
    bool match_char(char expected);
    Span make_span(std::uint32_t begin, std::uint32_t end) const;
    void add_token(TokenKind kind, std::uint32_t start, std::uint32_t end, std::string text = {});

    void lex_identifier(std::uint32_t start);
    void lex_number(std::uint32_t start);
    void lex_string(std::uint32_t start);

    // Helpers used to find the end of an interpolation expression. They skip
    // nested strings (including nested interpolations) and nested braces
    // without validating the embedded expression; the parser does that later.
    // On failure they set `error_pos` and return false. `pos_` is left at the
    // failure point.
    bool skip_nested_string(std::uint32_t& error_pos);
    bool skip_nested_interpolation(std::uint32_t& error_pos);

    FileId file_;
    std::string_view source_;
    DiagnosticBag& diagnostics_;
    std::size_t pos_ = 0;
    std::uint32_t base_offset_ = 0;
    std::vector<Token> tokens_;
};

} // namespace vela
