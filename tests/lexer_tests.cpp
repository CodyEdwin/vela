#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "front/lexer.hpp"
#include "front/token.hpp"

#include <string>
#include <vector>

using namespace vela;
using namespace vela_test;

namespace {

struct Lexed {
    std::vector<Token> tokens;
    DiagnosticBag diagnostics;
};

Lexed lex_source(const std::string& source) {
    DiagnosticBag bag;
    Lexer lexer(0, source, bag);
    std::vector<Token> tokens = lexer.tokenize();
    return Lexed{std::move(tokens), std::move(bag)};
}

std::vector<TokenKind> kinds_of(const Lexed& lexed) {
    std::vector<TokenKind> kinds;
    for (const Token& token : lexed.tokens) {
        kinds.push_back(token.kind);
    }
    return kinds;
}

} // namespace

TEST_CASE(lexer_operators_and_punctuation) {
    const Lexed lexed = lex_source("+ - * / % = == != < <= > >= && || ! ( ) { } , : -> ;");
    CHECK(lexed.diagnostics.empty());

    const std::vector<TokenKind> expected = {
        TokenKind::Plus,       TokenKind::Minus,     TokenKind::Star,       TokenKind::Slash,
        TokenKind::Percent,    TokenKind::Equal,     TokenKind::EqualEqual, TokenKind::BangEqual,
        TokenKind::Less,       TokenKind::LessEqual, TokenKind::Greater,    TokenKind::GreaterEqual,
        TokenKind::AmpAmp,     TokenKind::PipePipe,  TokenKind::Bang,       TokenKind::LParen,
        TokenKind::RParen,     TokenKind::LBrace,    TokenKind::RBrace,     TokenKind::Comma,
        TokenKind::Colon,      TokenKind::Arrow,     TokenKind::Semicolon,  TokenKind::EndOfFile,
    };
    const std::vector<TokenKind> actual = kinds_of(lexed);
    CHECK_EQ(actual.size(), expected.size());
    for (std::size_t i = 0; i < expected.size() && i < actual.size(); ++i) {
        CHECK_EQ(actual[i], expected[i]);
    }
}

TEST_CASE(lexer_keywords_and_identifiers) {
    const Lexed lexed =
        lex_source("fun foo val variable if iffy true false while return for in class interface record enum");
    CHECK(lexed.diagnostics.empty());

    const std::vector<TokenKind> expected = {
        TokenKind::KwFun,    TokenKind::Identifier, TokenKind::KwVal,       TokenKind::Identifier,
        TokenKind::KwIf,     TokenKind::Identifier, TokenKind::KwTrue,      TokenKind::KwFalse,
        TokenKind::KwWhile,  TokenKind::KwReturn,   TokenKind::KwFor,       TokenKind::KwIn,
        TokenKind::KwClass,  TokenKind::KwInterface, TokenKind::KwRecord,   TokenKind::KwEnum,
        TokenKind::EndOfFile,
    };
    const std::vector<TokenKind> actual = kinds_of(lexed);
    CHECK_EQ(actual.size(), expected.size());
    for (std::size_t i = 0; i < expected.size() && i < actual.size(); ++i) {
        CHECK_EQ(actual[i], expected[i]);
    }
    CHECK_EQ(lexed.tokens[1].text, std::string("foo"));
    CHECK_EQ(lexed.tokens[3].text, std::string("variable"));
}

TEST_CASE(lexer_token_spans) {
    const Lexed lexed = lex_source("fun main()\n");
    CHECK(lexed.diagnostics.empty());
    CHECK_EQ(lexed.tokens.size(), 6U);

    CHECK_EQ(lexed.tokens[0].kind, TokenKind::KwFun);
    CHECK_EQ(lexed.tokens[0].span.begin, 0U);
    CHECK_EQ(lexed.tokens[0].span.end, 3U);

    CHECK_EQ(lexed.tokens[1].kind, TokenKind::Identifier);
    CHECK_EQ(lexed.tokens[1].span.begin, 4U);
    CHECK_EQ(lexed.tokens[1].span.end, 8U);

    CHECK_EQ(lexed.tokens[2].kind, TokenKind::LParen);
    CHECK_EQ(lexed.tokens[2].span.begin, 8U);
    CHECK_EQ(lexed.tokens[2].span.end, 9U);

    CHECK_EQ(lexed.tokens[4].kind, TokenKind::Newline);
    CHECK_EQ(lexed.tokens[4].span.begin, 10U);
    CHECK_EQ(lexed.tokens[4].span.end, 11U);

    CHECK_EQ(lexed.tokens[5].kind, TokenKind::EndOfFile);
    CHECK_EQ(lexed.tokens[5].span.begin, 11U);
    CHECK_EQ(lexed.tokens[5].span.end, 11U);
}

TEST_CASE(lexer_integer_literals) {
    const Lexed lexed = lex_source("0 1 42 1_000_000 9223372036854775807");
    CHECK(lexed.diagnostics.empty());
    CHECK_EQ(lexed.tokens.size(), 6U);
    CHECK_EQ(lexed.tokens[0].int_value, 0);
    CHECK_EQ(lexed.tokens[1].int_value, 1);
    CHECK_EQ(lexed.tokens[2].int_value, 42);
    CHECK_EQ(lexed.tokens[3].int_value, 1000000);
    CHECK_EQ(lexed.tokens[4].int_value, 9223372036854775807LL);
    CHECK_EQ(lexed.tokens[0].text, std::string("0"));
    CHECK_EQ(lexed.tokens[3].text, std::string("1_000_000"));
}

TEST_CASE(lexer_integer_literal_errors) {
    {
        const Lexed lexed = lex_source("9223372036854775808");
        CHECK_EQ(lexed.diagnostics.error_count(), 1U);
        CHECK(has_diagnostic(lexed.diagnostics, "L004"));
        CHECK(any_message_contains(lexed.diagnostics, "too large for Int"));
        CHECK_EQ(lexed.tokens[0].kind, TokenKind::IntLiteral);
    }
    {
        const Lexed lexed = lex_source("12_3_");
        CHECK_EQ(lexed.diagnostics.error_count(), 1U);
        CHECK(has_diagnostic(lexed.diagnostics, "L004"));
        CHECK(any_message_contains(lexed.diagnostics, "digit separator"));
    }
    {
        const Lexed lexed = lex_source("1__2");
        CHECK_EQ(lexed.diagnostics.error_count(), 1U);
        CHECK(any_message_contains(lexed.diagnostics, "digit separator"));
    }
    {
        const Lexed lexed = lex_source("123abc");
        CHECK_EQ(lexed.diagnostics.error_count(), 1U);
        CHECK(any_message_contains(lexed.diagnostics, "invalid suffix"));
        CHECK_EQ(lexed.tokens.size(), 2U);
        CHECK_EQ(lexed.tokens[0].kind, TokenKind::IntLiteral);
    }
    {
        const Lexed lexed = lex_source("1_000 + 2");
        CHECK(lexed.diagnostics.empty());
        CHECK_EQ(lexed.tokens.size(), 4U);
    }
}

TEST_CASE(lexer_string_literals) {
    {
        const Lexed lexed = lex_source("\"\"");
        CHECK(lexed.diagnostics.empty());
        CHECK_EQ(lexed.tokens.size(), 2U);
        CHECK_EQ(lexed.tokens[0].kind, TokenKind::StringLiteral);
        CHECK_EQ(lexed.tokens[0].text, std::string(""));
    }
    {
        const Lexed lexed = lex_source(R"VELA("a\nb\t\"q\" \\ \0end")VELA");
        CHECK(lexed.diagnostics.empty());
        CHECK_EQ(lexed.tokens.size(), 2U);
        const std::string expected = std::string("a\nb\t\"q\" \\ ") + '\0' + "end";
        CHECK_EQ(lexed.tokens[0].text, expected);
    }
    {
        const Lexed lexed = lex_source("\"unicode: héllo ✓\"");
        CHECK(lexed.diagnostics.empty());
        CHECK_EQ(lexed.tokens[0].text, std::string("unicode: héllo ✓"));
    }
}

TEST_CASE(lexer_string_literal_errors) {
    {
        const Lexed lexed = lex_source("\"never closed\nval x = 1");
        CHECK(has_diagnostic(lexed.diagnostics, "L002"));
        CHECK(any_message_contains(lexed.diagnostics, "unterminated string"));
        CHECK_EQ(lexed.tokens[0].kind, TokenKind::StringLiteral);
        CHECK_EQ(lexed.tokens[1].kind, TokenKind::Newline);
    }
    {
        const Lexed lexed = lex_source("\"bad \\q escape\"");
        CHECK(has_diagnostic(lexed.diagnostics, "L003"));
        CHECK(any_message_contains(lexed.diagnostics, "invalid escape sequence '\\q'"));
        CHECK_EQ(lexed.tokens[0].text, std::string("bad q escape"));
    }
}

TEST_CASE(lexer_line_comments) {
    const Lexed lexed = lex_source("// comment\nval x = 1 // trailing\n");
    CHECK(lexed.diagnostics.empty());
    const std::vector<TokenKind> expected = {
        TokenKind::Newline, TokenKind::KwVal, TokenKind::Identifier, TokenKind::Equal,
        TokenKind::IntLiteral, TokenKind::Newline, TokenKind::EndOfFile,
    };
    const std::vector<TokenKind> actual = kinds_of(lexed);
    CHECK_EQ(actual.size(), expected.size());
    for (std::size_t i = 0; i < expected.size() && i < actual.size(); ++i) {
        CHECK_EQ(actual[i], expected[i]);
    }
}

TEST_CASE(lexer_block_comments) {
    {
        const Lexed lexed = lex_source("val /* inline */ x = 1\n");
        CHECK(lexed.diagnostics.empty());
        const std::vector<TokenKind> expected = {
            TokenKind::KwVal, TokenKind::Identifier, TokenKind::Equal, TokenKind::IntLiteral,
            TokenKind::Newline, TokenKind::EndOfFile,
        };
        const std::vector<TokenKind> actual = kinds_of(lexed);
        CHECK_EQ(actual.size(), expected.size());
        for (std::size_t i = 0; i < expected.size() && i < actual.size(); ++i) {
            CHECK_EQ(actual[i], expected[i]);
        }
    }
    {
        // A block comment containing a newline still separates statements.
        const Lexed lexed = lex_source("val x = 1 /* one\n two */ val y = 2\n");
        CHECK(lexed.diagnostics.empty());
        bool saw_separator = false;
        for (std::size_t i = 0; i + 1 < lexed.tokens.size(); ++i) {
            if (lexed.tokens[i].kind == TokenKind::IntLiteral &&
                lexed.tokens[i + 1].kind == TokenKind::Newline) {
                saw_separator = true;
            }
        }
        CHECK(saw_separator);
    }
    {
        const Lexed lexed = lex_source("/* never closed");
        CHECK(has_diagnostic(lexed.diagnostics, "L005"));
        CHECK(any_message_contains(lexed.diagnostics, "unterminated block comment"));
    }
}

TEST_CASE(lexer_invalid_characters) {
    const Lexed lexed = lex_source("a & b | c ' # . @");
    CHECK_EQ(lexed.diagnostics.error_count(), 6U);
    for (std::size_t i = 0; i < lexed.diagnostics.all().size(); ++i) {
        CHECK_EQ(lexed.diagnostics.all()[i].code, std::string("L001"));
    }
    CHECK(any_message_contains(lexed.diagnostics, "did you mean '&&'?"));
    CHECK(any_message_contains(lexed.diagnostics, "did you mean '||'?"));
    CHECK(any_message_contains(lexed.diagnostics, "strings use double quotes"));
    CHECK(any_message_contains(lexed.diagnostics, "comments start with"));
}

TEST_CASE(lexer_invalid_character_does_not_stop_tokenizing) {
    const Lexed lexed = lex_source("val x = @ 1\n");
    CHECK(has_diagnostic(lexed.diagnostics, "L001"));
    bool saw_int = false;
    for (const Token& token : lexed.tokens) {
        if (token.kind == TokenKind::IntLiteral) {
            saw_int = true;
        }
    }
    CHECK(saw_int);
}

TEST_CASE(lexer_interpolated_string_pieces) {
    const Lexed lexed = lex_source("\"a {x + 1} b\"");
    CHECK(lexed.diagnostics.empty());
    CHECK_EQ(lexed.tokens.size(), 2U);
    const Token& token = lexed.tokens[0];
    CHECK_EQ(token.kind, TokenKind::StringLiteral);
    CHECK_EQ(token.pieces.size(), 3U);
    if (token.pieces.size() == 3U) {
        CHECK_EQ(token.pieces[0].kind, StringPieceKind::Literal);
        CHECK_EQ(token.pieces[0].text, std::string("a "));
        CHECK_EQ(token.pieces[0].span.begin, 1U);
        CHECK_EQ(token.pieces[0].span.end, 3U);

        CHECK_EQ(token.pieces[1].kind, StringPieceKind::Expression);
        CHECK_EQ(token.pieces[1].text, std::string("x + 1"));
        CHECK_EQ(token.pieces[1].span.begin, 4U);
        CHECK_EQ(token.pieces[1].span.end, 9U);

        CHECK_EQ(token.pieces[2].kind, StringPieceKind::Literal);
        CHECK_EQ(token.pieces[2].text, std::string(" b"));
        CHECK_EQ(token.pieces[2].span.begin, 10U);
        CHECK_EQ(token.pieces[2].span.end, 12U);
    }
}

TEST_CASE(lexer_interpolated_string_escaped_braces) {
    {
        const Lexed lexed = lex_source("\"{{not}} {y}!\"");
        CHECK(lexed.diagnostics.empty());
        const Token& token = lexed.tokens[0];
        CHECK_EQ(token.pieces.size(), 3U);
        if (token.pieces.size() == 3U) {
            CHECK_EQ(token.pieces[0].text, std::string("{not} "));
            CHECK_EQ(token.pieces[1].kind, StringPieceKind::Expression);
            CHECK_EQ(token.pieces[1].text, std::string("y"));
            CHECK_EQ(token.pieces[2].text, std::string("!"));
        }
    }
    {
        const Lexed lexed = lex_source("\"{{x}} and }}\"");
        CHECK(lexed.diagnostics.empty());
        CHECK(lexed.tokens[0].pieces.empty());
        CHECK_EQ(lexed.tokens[0].text, std::string("{x} and }"));
    }
}

TEST_CASE(lexer_nested_interpolation_and_strings) {
    {
        const Lexed lexed = lex_source("\"outer {\"inner\"}\"");
        CHECK(lexed.diagnostics.empty());
        const Token& token = lexed.tokens[0];
        CHECK_EQ(token.pieces.size(), 2U);
        if (token.pieces.size() == 2U) {
            CHECK_EQ(token.pieces[0].text, std::string("outer "));
            CHECK_EQ(token.pieces[1].kind, StringPieceKind::Expression);
            CHECK_EQ(token.pieces[1].text, std::string("\"inner\""));
        }
    }
    {
        const Lexed lexed = lex_source("\"a {\"b {1 + 2}\"}\"");
        CHECK(lexed.diagnostics.empty());
        const Token& token = lexed.tokens[0];
        CHECK_EQ(token.pieces.size(), 2U);
        if (token.pieces.size() == 2U) {
            CHECK_EQ(token.pieces[1].kind, StringPieceKind::Expression);
            CHECK_EQ(token.pieces[1].text, std::string("\"b {1 + 2}\""));
        }
    }
}

TEST_CASE(lexer_interpolation_errors) {
    {
        const Lexed lexed = lex_source("\"value: {x\"");
        CHECK(has_diagnostic(lexed.diagnostics, "L007"));
        CHECK(any_message_contains(lexed.diagnostics, "unterminated interpolation"));
    }
    {
        const Lexed lexed = lex_source("\"value: {x + 1\n");
        CHECK(has_diagnostic(lexed.diagnostics, "L007"));
    }
    {
        const Lexed lexed = lex_source("\"a } b\"");
        CHECK(has_diagnostic(lexed.diagnostics, "L006"));
        CHECK(any_message_contains(lexed.diagnostics, "unmatched '}'"));
        CHECK_EQ(lexed.tokens[0].text, std::string("a } b"));
    }
}

TEST_CASE(lexer_brackets_and_range_operator) {
    const Lexed lexed = lex_source("[1, 2][0] 0..5 .");
    const std::vector<TokenKind> expected = {
        TokenKind::LBracket, TokenKind::IntLiteral, TokenKind::Comma,    TokenKind::IntLiteral,
        TokenKind::RBracket, TokenKind::LBracket,  TokenKind::IntLiteral, TokenKind::RBracket,
        TokenKind::IntLiteral, TokenKind::DotDot,  TokenKind::IntLiteral, TokenKind::EndOfFile,
    };
    const std::vector<TokenKind> actual = kinds_of(lexed);
    CHECK_EQ(actual.size(), expected.size());
    for (std::size_t i = 0; i < expected.size() && i < actual.size(); ++i) {
        CHECK_EQ(actual[i], expected[i]);
    }
    CHECK_EQ(lexed.diagnostics.error_count(), 1U);
    CHECK(any_message_contains(lexed.diagnostics, "member access is not supported yet"));
    CHECK(any_message_contains(lexed.diagnostics, "unexpected character '.'"));
}

TEST_CASE(lexer_describe_token) {
    Token token;
    token.kind = TokenKind::Identifier;
    token.text = "foo";
    CHECK_EQ(describe_token(token), std::string("'foo'"));

    token.kind = TokenKind::KwFun;
    token.text.clear();
    CHECK_EQ(describe_token(token), std::string("'fun'"));

    token.kind = TokenKind::Newline;
    CHECK_EQ(describe_token(token), std::string("newline"));

    token.kind = TokenKind::EndOfFile;
    CHECK_EQ(describe_token(token), std::string("end of file"));

    token.kind = TokenKind::Arrow;
    CHECK_EQ(describe_token(token), std::string("'->'"));
}
