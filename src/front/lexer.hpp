#pragma once

#include "common/diagnostic.hpp"
#include "front/token.hpp"

#include <string_view>
#include <vector>

namespace vela {

// Converts normalised source text into tokens. The returned vector is never
// empty and always ends with an EndOfFile token. Lexical errors are appended
// to the DiagnosticBag; tokenization continues after errors.
class Lexer {
public:
    Lexer(FileId file, std::string_view source, DiagnosticBag& diagnostics);
    std::vector<Token> tokenize();

private:
    char peek(std::size_t offset = 0) const;
    bool at_end() const;
    void advance();
    bool match_char(char expected);
    void add_token(TokenKind kind, std::uint32_t start, std::uint32_t end, std::string text = {});

    void lex_identifier(std::uint32_t start);
    void lex_number(std::uint32_t start);
    void lex_string(std::uint32_t start);

    FileId file_;
    std::string_view source_;
    DiagnosticBag& diagnostics_;
    std::size_t pos_ = 0;
    std::vector<Token> tokens_;
};

} // namespace vela
