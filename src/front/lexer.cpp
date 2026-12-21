#include "front/lexer.hpp"

#include <cctype>
#include <cstdint>
#include <limits>
#include <string>

namespace vela {

namespace {

bool is_ident_start(char ch) {
    const auto byte = static_cast<unsigned char>(ch);
    return std::isalpha(byte) != 0 || ch == '_';
}

bool is_ident_continue(char ch) {
    const auto byte = static_cast<unsigned char>(ch);
    return std::isalnum(byte) != 0 || ch == '_';
}

bool is_digit(char ch) {
    const auto byte = static_cast<unsigned char>(ch);
    return std::isdigit(byte) != 0;
}

TokenKind keyword_kind(std::string_view word) {
    if (word == "fun") return TokenKind::KwFun;
    if (word == "val") return TokenKind::KwVal;
    if (word == "var") return TokenKind::KwVar;
    if (word == "if") return TokenKind::KwIf;
    if (word == "else") return TokenKind::KwElse;
    if (word == "while") return TokenKind::KwWhile;
    if (word == "return") return TokenKind::KwReturn;
    if (word == "true") return TokenKind::KwTrue;
    if (word == "false") return TokenKind::KwFalse;
    if (word == "for") return TokenKind::KwFor;
    if (word == "in") return TokenKind::KwIn;
    if (word == "class") return TokenKind::KwClass;
    if (word == "interface") return TokenKind::KwInterface;
    if (word == "record") return TokenKind::KwRecord;
    if (word == "enum") return TokenKind::KwEnum;
    if (word == "sealed") return TokenKind::KwSealed;
    if (word == "implements") return TokenKind::KwImplements;
    if (word == "match") return TokenKind::KwMatch;
    if (word == "import") return TokenKind::KwImport;
    if (word == "module") return TokenKind::KwModule;
    if (word == "public") return TokenKind::KwPublic;
    if (word == "private") return TokenKind::KwPrivate;
    if (word == "null") return TokenKind::KwNull;
    if (word == "break") return TokenKind::KwBreak;
    if (word == "continue") return TokenKind::KwContinue;
    if (word == "type") return TokenKind::KwType;
    if (word == "as") return TokenKind::KwAs;
    if (word == "is") return TokenKind::KwIs;
    return TokenKind::Identifier;
}

std::size_t utf8_sequence_length(unsigned char lead) {
    if ((lead & 0x80U) == 0) return 1;
    if ((lead & 0xE0U) == 0xC0U) return 2;
    if ((lead & 0xF0U) == 0xE0U) return 3;
    if ((lead & 0xF8U) == 0xF0U) return 4;
    return 1;
}

} // namespace

Lexer::Lexer(FileId file, std::string_view source, DiagnosticBag& diagnostics,
             std::uint32_t base_offset)
    : file_(file), source_(source), diagnostics_(diagnostics), base_offset_(base_offset) {}

char Lexer::peek(std::size_t offset) const {
    const std::size_t index = pos_ + offset;
    return index < source_.size() ? source_[index] : '\0';
}

bool Lexer::at_end() const {
    return pos_ >= source_.size();
}

void Lexer::advance() {
    if (!at_end()) {
        ++pos_;
    }
}

bool Lexer::match_char(char expected) {
    if (peek() == expected && !at_end()) {
        advance();
        return true;
    }
    return false;
}

Span Lexer::make_span(std::uint32_t begin, std::uint32_t end) const {
    return Span::make(file_, base_offset_ + begin, base_offset_ + end);
}

void Lexer::add_token(TokenKind kind, std::uint32_t start, std::uint32_t end, std::string text) {
    Token token;
    token.kind = kind;
    token.span = make_span(start, end);
    token.text = std::move(text);
    tokens_.push_back(std::move(token));
}

void Lexer::lex_identifier(std::uint32_t start) {
    while (!at_end() && is_ident_continue(peek())) {
        advance();
    }
    const std::string text(source_.substr(start, pos_ - start));
    add_token(keyword_kind(text), start, static_cast<std::uint32_t>(pos_), text);
}

void Lexer::lex_number(std::uint32_t start) {
    std::uint64_t value = 0;
    bool overflow = false;
    bool invalid_separator = false;
    bool previous_underscore = false;

    while (!at_end() && (is_digit(peek()) || peek() == '_')) {
        const char ch = peek();
        advance();
        if (ch == '_') {
            if (previous_underscore || pos_ - 1 == start) {
                invalid_separator = true;
            }
            previous_underscore = true;
            continue;
        }
        previous_underscore = false;
        const auto digit = static_cast<std::uint64_t>(ch - '0');
        constexpr std::uint64_t kMax = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
        if (value > (kMax - digit) / 10U) {
            overflow = true;
        } else {
            value = value * 10U + digit;
        }
    }

    if (previous_underscore) {
        invalid_separator = true;
    }

    if (!at_end() && (is_ident_start(peek()) || is_digit(peek()))) {
        // Consume a stray suffix such as `123abc` so the error is local.
        while (!at_end() && is_ident_continue(peek())) {
            advance();
        }
        diagnostics_.error("L004", make_span(start, static_cast<std::uint32_t>(pos_)),
                           "invalid suffix on integer literal");
    } else if (invalid_separator) {
        diagnostics_.error("L004", make_span(start, static_cast<std::uint32_t>(pos_)),
                           "invalid digit separator in integer literal");
    } else if (overflow) {
        diagnostics_.error(
            "L004", make_span(start, static_cast<std::uint32_t>(pos_)),
            "integer literal is too large for Int (maximum is 9223372036854775807)");
    }

    const std::string raw(source_.substr(start, pos_ - start));
    Token token;
    token.kind = TokenKind::IntLiteral;
    token.span = make_span(start, static_cast<std::uint32_t>(pos_));
    token.text = raw;
    token.int_value = (overflow || invalid_separator) ? 0 : static_cast<std::int64_t>(value);
    tokens_.push_back(std::move(token));
}

bool Lexer::skip_nested_string(std::uint32_t& error_pos) {
    advance(); // opening quote
    while (!at_end()) {
        const char ch = peek();
        if (ch == '\n') {
            error_pos = static_cast<std::uint32_t>(pos_);
            return false;
        }
        if (ch == '\\') {
            advance();
            if (at_end() || peek() == '\n') {
                error_pos = static_cast<std::uint32_t>(pos_);
                return false;
            }
            advance();
            continue;
        }
        if (ch == '"') {
            advance();
            return true;
        }
        if (ch == '{') {
            if (peek(1) == '{') {
                advance();
                advance();
                continue;
            }
            advance(); // '{'
            if (!skip_nested_interpolation(error_pos)) {
                return false;
            }
            continue;
        }
        if (ch == '}') {
            // Inside a nested string an unmatched '}' is validated by the
            // sub-lexer later; for skipping it is just a literal character.
            advance();
            if (peek() == '}') {
                advance();
            }
            continue;
        }
        advance();
    }
    error_pos = static_cast<std::uint32_t>(pos_);
    return false;
}

bool Lexer::skip_nested_interpolation(std::uint32_t& error_pos) {
    int depth = 1;
    while (!at_end()) {
        const char ch = peek();
        if (ch == '\n') {
            error_pos = static_cast<std::uint32_t>(pos_);
            return false;
        }
        if (ch == '"') {
            if (!skip_nested_string(error_pos)) {
                return false;
            }
            continue;
        }
        if (ch == '/' && peek(1) == '/') {
            error_pos = static_cast<std::uint32_t>(pos_);
            return false;
        }
        if (ch == '/' && peek(1) == '*') {
            advance();
            advance();
            while (!at_end() && !(peek() == '*' && peek(1) == '/')) {
                if (peek() == '\n') {
                    error_pos = static_cast<std::uint32_t>(pos_);
                    return false;
                }
                advance();
            }
            if (at_end()) {
                error_pos = static_cast<std::uint32_t>(pos_);
                return false;
            }
            advance();
            advance();
            continue;
        }
        if (ch == '{') {
            ++depth;
            advance();
            continue;
        }
        if (ch == '}') {
            --depth;
            advance();
            if (depth == 0) {
                return true;
            }
            continue;
        }
        advance();
    }
    error_pos = static_cast<std::uint32_t>(pos_);
    return false;
}

void Lexer::lex_string(std::uint32_t start) {
    advance(); // opening quote
    std::string literal;
    std::vector<StringPiece> pieces;
    bool saw_interpolation = false;
    bool terminated = false;
    bool interpolation_failed = false;
    auto literal_start = static_cast<std::uint32_t>(pos_);

    auto push_literal = [&](std::uint32_t end) {
        if (!literal.empty()) {
            pieces.push_back(StringPiece{StringPieceKind::Literal, literal, make_span(literal_start, end)});
        }
        literal.clear();
    };

    while (!at_end()) {
        const char ch = peek();
        if (ch == '"') {
            const auto content_end = static_cast<std::uint32_t>(pos_);
            advance();
            terminated = true;
            if (saw_interpolation) {
                push_literal(content_end);
            }
            break;
        }
        if (ch == '\n') {
            break; // newline is left for the main loop
        }
        if (ch == '\\') {
            const auto escape_start = static_cast<std::uint32_t>(pos_);
            advance();
            if (at_end() || peek() == '\n') {
                break;
            }
            const char escaped = peek();
            advance();
            switch (escaped) {
                case 'n':
                    literal.push_back('\n');
                    break;
                case 'r':
                    literal.push_back('\r');
                    break;
                case 't':
                    literal.push_back('\t');
                    break;
                case '\\':
                    literal.push_back('\\');
                    break;
                case '"':
                    literal.push_back('"');
                    break;
                case '0':
                    literal.push_back('\0');
                    break;
                default: {
                    std::string message = "invalid escape sequence '\\";
                    message.push_back(escaped);
                    message += "'";
                    diagnostics_.error("L003", make_span(escape_start, static_cast<std::uint32_t>(pos_)),
                                       std::move(message));
                    literal.push_back(escaped);
                    break;
                }
            }
            continue;
        }
        if (ch == '{') {
            if (peek(1) == '{') {
                advance();
                advance();
                literal.push_back('{');
                continue;
            }
            const auto brace_open = static_cast<std::uint32_t>(pos_);
            if (!literal.empty()) {
                push_literal(brace_open);
            }
            saw_interpolation = true;
            advance(); // '{'
            const auto expr_start = static_cast<std::uint32_t>(pos_);
            std::uint32_t error_pos = expr_start;
            if (!skip_nested_interpolation(error_pos)) {
                diagnostics_.error(
                    "L007", make_span(brace_open, error_pos),
                    "unterminated interpolation in string literal (interpolations cannot span lines)");
                interpolation_failed = true;
                break;
            }
            const auto close_pos = static_cast<std::uint32_t>(pos_ - 1);
            pieces.push_back(StringPiece{
                StringPieceKind::Expression,
                std::string(source_.substr(expr_start, close_pos - expr_start)),
                make_span(expr_start, close_pos)});
            literal_start = static_cast<std::uint32_t>(pos_);
            continue;
        }
        if (ch == '}') {
            if (peek(1) == '}') {
                advance();
                advance();
                literal.push_back('}');
                continue;
            }
            diagnostics_.error("L006", make_span(static_cast<std::uint32_t>(pos_),
                                                 static_cast<std::uint32_t>(pos_ + 1)),
                               "unmatched '}' in string literal; use '}}' to write a literal '}'");
            literal.push_back('}');
            advance();
            continue;
        }
        literal.push_back(ch);
        advance();
    }

    if (!terminated && !interpolation_failed) {
        diagnostics_.error("L002", make_span(start, static_cast<std::uint32_t>(pos_)),
                           "unterminated string literal (strings cannot span lines)");
    }

    Token token;
    token.kind = TokenKind::StringLiteral;
    token.span = make_span(start, static_cast<std::uint32_t>(pos_));
    if (saw_interpolation) {
        if (!terminated && !interpolation_failed && !literal.empty()) {
            push_literal(static_cast<std::uint32_t>(pos_));
        }
        token.pieces = std::move(pieces);
    } else {
        token.text = std::move(literal);
    }
    tokens_.push_back(std::move(token));
}

std::vector<Token> Lexer::tokenize() {
    while (!at_end()) {
        const char ch = peek();
        const auto start = static_cast<std::uint32_t>(pos_);

        if (ch == ' ' || ch == '\t') {
            advance();
            continue;
        }
        if (ch == '\n') {
            advance();
            add_token(TokenKind::Newline, start, static_cast<std::uint32_t>(pos_));
            continue;
        }
        if (ch == '/' && peek(1) == '/') {
            while (!at_end() && peek() != '\n') {
                advance();
            }
            continue;
        }
        if (ch == '/' && peek(1) == '*') {
            advance();
            advance();
            bool saw_newline = false;
            std::uint32_t newline_offset = start;
            while (!at_end() && !(peek() == '*' && peek(1) == '/')) {
                if (peek() == '\n' && !saw_newline) {
                    saw_newline = true;
                    newline_offset = static_cast<std::uint32_t>(pos_);
                }
                advance();
            }
            if (at_end()) {
                diagnostics_.error("L005", make_span(start, static_cast<std::uint32_t>(pos_)),
                                   "unterminated block comment");
                break;
            }
            advance(); // *
            advance(); // /
            if (saw_newline) {
                // A comment containing a newline still separates statements.
                add_token(TokenKind::Newline, newline_offset, newline_offset + 1);
            }
            continue;
        }
        if (is_ident_start(ch)) {
            lex_identifier(start);
            continue;
        }
        if (is_digit(ch)) {
            lex_number(start);
            continue;
        }
        if (ch == '"') {
            lex_string(start);
            continue;
        }

        advance(); // consume the operator/punctuation character
        switch (ch) {
            case '(':
                add_token(TokenKind::LParen, start, static_cast<std::uint32_t>(pos_));
                break;
            case ')':
                add_token(TokenKind::RParen, start, static_cast<std::uint32_t>(pos_));
                break;
            case '{':
                add_token(TokenKind::LBrace, start, static_cast<std::uint32_t>(pos_));
                break;
            case '}':
                add_token(TokenKind::RBrace, start, static_cast<std::uint32_t>(pos_));
                break;
            case '[':
                add_token(TokenKind::LBracket, start, static_cast<std::uint32_t>(pos_));
                break;
            case ']':
                add_token(TokenKind::RBracket, start, static_cast<std::uint32_t>(pos_));
                break;
            case '.':
                if (match_char('.')) {
                    add_token(TokenKind::DotDot, start, static_cast<std::uint32_t>(pos_));
                } else {
                    diagnostics_.error("L001", make_span(start, static_cast<std::uint32_t>(pos_)),
                                       "unexpected character '.'; member access is not supported yet");
                }
                break;
            case ',':
                add_token(TokenKind::Comma, start, static_cast<std::uint32_t>(pos_));
                break;
            case ':':
                add_token(TokenKind::Colon, start, static_cast<std::uint32_t>(pos_));
                break;
            case ';':
                add_token(TokenKind::Semicolon, start, static_cast<std::uint32_t>(pos_));
                break;
            case '+':
                add_token(TokenKind::Plus, start, static_cast<std::uint32_t>(pos_));
                break;
            case '-':
                if (match_char('>')) {
                    add_token(TokenKind::Arrow, start, static_cast<std::uint32_t>(pos_));
                } else {
                    add_token(TokenKind::Minus, start, static_cast<std::uint32_t>(pos_));
                }
                break;
            case '*':
                add_token(TokenKind::Star, start, static_cast<std::uint32_t>(pos_));
                break;
            case '/':
                add_token(TokenKind::Slash, start, static_cast<std::uint32_t>(pos_));
                break;
            case '%':
                add_token(TokenKind::Percent, start, static_cast<std::uint32_t>(pos_));
                break;
            case '=':
                if (match_char('=')) {
                    add_token(TokenKind::EqualEqual, start, static_cast<std::uint32_t>(pos_));
                } else {
                    add_token(TokenKind::Equal, start, static_cast<std::uint32_t>(pos_));
                }
                break;
            case '!':
                if (match_char('=')) {
                    add_token(TokenKind::BangEqual, start, static_cast<std::uint32_t>(pos_));
                } else {
                    add_token(TokenKind::Bang, start, static_cast<std::uint32_t>(pos_));
                }
                break;
            case '<':
                if (match_char('=')) {
                    add_token(TokenKind::LessEqual, start, static_cast<std::uint32_t>(pos_));
                } else {
                    add_token(TokenKind::Less, start, static_cast<std::uint32_t>(pos_));
                }
                break;
            case '>':
                if (match_char('=')) {
                    add_token(TokenKind::GreaterEqual, start, static_cast<std::uint32_t>(pos_));
                } else {
                    add_token(TokenKind::Greater, start, static_cast<std::uint32_t>(pos_));
                }
                break;
            case '&':
                if (match_char('&')) {
                    add_token(TokenKind::AmpAmp, start, static_cast<std::uint32_t>(pos_));
                } else {
                    diagnostics_.error("L001", make_span(start, static_cast<std::uint32_t>(pos_)),
                                       "unexpected character '&'; did you mean '&&'?");
                }
                break;
            case '|':
                if (match_char('|')) {
                    add_token(TokenKind::PipePipe, start, static_cast<std::uint32_t>(pos_));
                } else {
                    diagnostics_.error("L001", make_span(start, static_cast<std::uint32_t>(pos_)),
                                       "unexpected character '|'; did you mean '||'?");
                }
                break;
            case '\'':
                diagnostics_.error("L001", make_span(start, static_cast<std::uint32_t>(pos_)),
                                   "unexpected character '\\''; strings use double quotes");
                break;
            case '#':
                diagnostics_.error("L001", make_span(start, static_cast<std::uint32_t>(pos_)),
                                   "unexpected character '#'; comments start with '//' or '/*'");
                break;
            default: {
                std::size_t length = 1;
                const auto lead = static_cast<unsigned char>(ch);
                if (lead >= 0x80U) {
                    length = utf8_sequence_length(lead);
                    while (length > 1 && at_end()) {
                        --length;
                    }
                    for (std::size_t i = 1; i < length && !at_end(); ++i) {
                        advance();
                    }
                }
                const std::string snippet(source_.substr(start, length));
                diagnostics_.error("L001",
                                   make_span(start, static_cast<std::uint32_t>(start + length)),
                                   "unexpected character '" + snippet + "'");
                break;
            }
        }
    }

    Token eof;
    eof.kind = TokenKind::EndOfFile;
    eof.span = make_span(static_cast<std::uint32_t>(source_.size()),
                         static_cast<std::uint32_t>(source_.size()));
    tokens_.push_back(std::move(eof));
    return std::move(tokens_);
}

} // namespace vela
