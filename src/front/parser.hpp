#pragma once

#include "common/diagnostic.hpp"
#include "front/ast.hpp"
#include "front/token.hpp"

#include <optional>
#include <vector>

namespace vela {

// Recursive-descent parser for Vela. Statements are semicolon-terminated and
// newlines are ordinary whitespace. The parser recovers at statement and
// top-level boundaries and reports diagnostics through the bag it is given.
class Parser {
public:
    Parser(const std::vector<Token>& tokens, DiagnosticBag& diagnostics);
    Program parse_program();
    // Parses one complete expression followed by EOF. Used for string
    // interpolation fragments with a shared DiagnosticBag.
    ExprPtr parse_embedded_expression();

private:
    const Token& peek(std::size_t offset = 0) const;
    const Token& advance();
    bool at(TokenKind kind) const;
    bool match(TokenKind kind);
    const Token* expect_token(TokenKind kind, std::string code, std::string message);
    void error_at(const Token& token, std::string code, std::string message);
    void expect_semicolon();
    void synchronize_statement();
    void synchronize_top_level();

    // Lookahead helpers used to tell type-first declarations from expressions.
    std::size_t skip_type_speculation(std::size_t position) const;
    bool looks_like_var_decl() const;
    bool looks_like_function_start(std::size_t position) const;
    bool looks_like_lambda() const;

    std::optional<FunctionDecl> parse_function();
    std::optional<TestDecl> parse_test();
    std::optional<ClassDecl> parse_class();
    std::optional<InterfaceDecl> parse_interface();
    std::optional<EnumDecl> parse_enum();
    std::optional<RecordDecl> parse_record();
    bool parse_params(std::vector<Param>& out); // caller consumed '('; consumes ')'
    bool parse_call_arguments(std::vector<ExprPtr>& args, Span& close_span);
    std::optional<TypeRef> parse_type_ref();
    bool parse_qualified_name(std::string& out, Span& span, std::string message);
    std::unique_ptr<BlockStmt> parse_block();

    StmtPtr parse_statement();
    StmtPtr parse_var_decl(bool is_final);
    StmtPtr parse_if();
    StmtPtr parse_while();
    StmtPtr parse_for();
    StmtPtr parse_return();
    StmtPtr parse_block_statement();

    ExprPtr parse_expression();
    ExprPtr parse_or();
    ExprPtr parse_and();
    ExprPtr parse_equality();
    ExprPtr parse_comparison();
    ExprPtr parse_type_test();
    ExprPtr parse_term();
    ExprPtr parse_factor();
    ExprPtr parse_unary();
    ExprPtr parse_postfix();
    ExprPtr parse_primary();
    ExprPtr parse_call();
    ExprPtr parse_lambda();
    ExprPtr parse_list_literal();
    ExprPtr parse_match();
    std::optional<Pattern> parse_pattern();
    ExprPtr parse_interpolated_string(const Token& token);

    const std::vector<Token>& tokens_;
    DiagnosticBag& diagnostics_;
    std::size_t pos_ = 0;
};

} // namespace vela
