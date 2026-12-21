#pragma once

#include "common/source.hpp"

#include <cstdint>
#include <string>
#include <vector>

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
    KwThis,

    // Reserved for future milestones; using them is a syntax error today.
    KwFor,
    KwIn,
    KwClass,
    KwExtends,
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
    LBracket,
    RBracket,
    Comma,
    Colon,
    Arrow,
    Dot,
    DotDot,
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

enum class StringPieceKind { Literal, Expression };

// A piece of an interpolated string literal. Literal pieces hold decoded text;
// expression pieces hold the raw source of the embedded expression (without
// braces). Spans point into the original source file, so the parser can
// re-lex and parse an expression piece with accurate locations.
struct StringPiece {
    StringPieceKind kind = StringPieceKind::Literal;
    std::string text;
    Span span;
};

struct Token {
    TokenKind kind = TokenKind::EndOfFile;
    Span span;
    // Identifier/keyword lexeme, raw integer text, or the decoded value of a
    // simple (non-interpolated) string literal.
    std::string text;
    std::int64_t int_value = 0;
    // Non-empty only for interpolated string literals.
    std::vector<StringPiece> pieces;
};

const char* token_kind_name(TokenKind kind);
bool is_keyword(TokenKind kind);
// Human-readable form for diagnostics: 'foo', 'if', newline, end of file.
std::string describe_token(const Token& token);

} // namespace vela
