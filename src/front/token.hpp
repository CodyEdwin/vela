#pragma once

#include "common/source.hpp"

#include <cstdint>
#include <string>

namespace vela {

enum class TokenKind {
    EndOfFile,
    Newline,
    Identifier,
    IntLiteral,
    StringLiteral,

    // Implemented keywords
    KwFun,
    KwVal,
    KwVar,
    KwIf,
    KwElse,
    KwWhile,
    KwReturn,
    KwTrue,
    KwFalse,

    // Reserved for future milestones; using them is a syntax error today.
    KwFor,
    KwIn,
    KwClass,
    KwInterface,
    KwRecord,
    KwEnum,
    KwSealed,
    KwImplements,
    KwMatch,
    KwImport,
    KwModule,
    KwPublic,
    KwPrivate,
    KwNull,
    KwBreak,
    KwContinue,
    KwType,
    KwAs,
    KwIs,

    // Punctuation and operators
    LParen,
    RParen,
    LBrace,
    RBrace,
    Comma,
    Colon,
    Arrow,
    Semicolon,
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    Equal,
    EqualEqual,
    BangEqual,
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    AmpAmp,
    PipePipe,
    Bang,
};

struct Token {
    TokenKind kind = TokenKind::EndOfFile;
    Span span;
    // Identifier/keyword lexeme, raw integer text, or the decoded value of a
    // string literal.
    std::string text;
    std::int64_t int_value = 0;
};

const char* token_kind_name(TokenKind kind);
bool is_keyword(TokenKind kind);
// Human-readable form for diagnostics: 'foo', 'if', newline, end of file.
std::string describe_token(const Token& token);

} // namespace vela
