#include "front/parser.hpp"

#include "front/lexer.hpp"

#include <utility>

namespace vela {

namespace {

bool is_future_reserved(TokenKind kind) {
    switch (kind) {
        case TokenKind::KwIn:
        case TokenKind::KwClass:
        case TokenKind::KwExtends:
        case TokenKind::KwInterface:
        case TokenKind::KwRecord:
        case TokenKind::KwEnum:
        case TokenKind::KwSealed:
        case TokenKind::KwImplements:
        case TokenKind::KwMatch:
        case TokenKind::KwImport:
        case TokenKind::KwModule:
        case TokenKind::KwPublic:
        case TokenKind::KwPrivate:
        case TokenKind::KwNull:
        case TokenKind::KwType:
        case TokenKind::KwAs:
        case TokenKind::KwIs:
            return true;
        default:
            return false;
    }
}

std::string reserved_word(TokenKind kind) {
    std::string text = describe_token(Token{kind, {}, {}, 0, {}});
    if (text.size() >= 2 && text.front() == '\'' && text.back() == '\'') {
        text = text.substr(1, text.size() - 2);
    }
    return text;
}

} // namespace

Parser::Parser(const std::vector<Token>& tokens, DiagnosticBag& diagnostics)
    : tokens_(tokens), diagnostics_(diagnostics) {}

const Token& Parser::peek(std::size_t offset) const {
    const std::size_t index = pos_ + offset;
    if (index >= tokens_.size()) {
        return tokens_.back();
    }
    return tokens_[index];
}

const Token& Parser::advance() {
    const Token& current = peek();
    if (pos_ < tokens_.size() && current.kind != TokenKind::EndOfFile) {
        ++pos_;
    }
    return current;
}

bool Parser::at(TokenKind kind) const {
    return peek().kind == kind;
}

bool Parser::match(TokenKind kind) {
    if (at(kind)) {
        advance();
        return true;
    }
    return false;
}

const Token* Parser::expect_token(TokenKind kind, std::string code, std::string message) {
    if (at(kind)) {
        return &advance();
    }
    error_at(peek(), std::move(code), std::move(message) + ", found " + describe_token(peek()));
    return nullptr;
}

void Parser::error_at(const Token& token, std::string code, std::string message) {
    diagnostics_.error(std::move(code), token.span, std::move(message));
}

void Parser::skip_newlines() {
    while (at(TokenKind::Newline)) {
        advance();
    }
}

void Parser::expect_statement_end() {
    if (at(TokenKind::Newline)) {
        skip_newlines();
        return;
    }
    if (at(TokenKind::RBrace) || at(TokenKind::EndOfFile)) {
        return;
    }
    if (at(TokenKind::Semicolon)) {
        error_at(peek(), "P006", "semicolons are not used in Vela; end the statement with a newline");
        advance();
        skip_newlines();
        return;
    }
    error_at(peek(), "P006",
             "expected a newline after the statement, found " + describe_token(peek()));
}

void Parser::synchronize_statement() {
    if (at(TokenKind::RBrace) || at(TokenKind::EndOfFile)) {
        return;
    }
    const std::size_t start = pos_;
    while (!at(TokenKind::Newline) && !at(TokenKind::RBrace) && !at(TokenKind::EndOfFile)) {
        advance();
    }
    if (at(TokenKind::Newline)) {
        skip_newlines();
    }
    if (pos_ == start && !at(TokenKind::RBrace) && !at(TokenKind::EndOfFile)) {
        advance();
    }
}

void Parser::synchronize_top_level() {
    while (!at(TokenKind::EndOfFile)) {
        const bool at_line_start =
            pos_ == 0 || tokens_[pos_ - 1].kind == TokenKind::Newline ||
            tokens_[pos_ - 1].kind == TokenKind::RBrace;
        if (at(TokenKind::KwClass) && at_line_start) {
            return;
        }
        if (at(TokenKind::KwInterface) && at_line_start) {
            return;
        }
        if (at(TokenKind::KwFun) && at_line_start) {
            return;
        }
        advance();
    }
}

Program Parser::parse_program() {
    Program program;
    skip_newlines();
    while (!at(TokenKind::EndOfFile)) {
        if (at(TokenKind::KwFun)) {
            std::optional<FunctionDecl> function = parse_function();
            if (function) {
                program.functions.push_back(std::move(*function));
            } else {
                synchronize_top_level();
            }
        } else if (at(TokenKind::KwClass)) {
            std::optional<ClassDecl> klass = parse_class();
            if (klass) {
                program.classes.push_back(std::move(*klass));
            } else {
                synchronize_top_level();
            }
        } else if (at(TokenKind::KwInterface)) {
            std::optional<InterfaceDecl> iface = parse_interface();
            if (iface) {
                program.interfaces.push_back(std::move(*iface));
            } else {
                synchronize_top_level();
            }
        } else if (is_future_reserved(peek().kind)) {
            const std::string word = reserved_word(peek().kind);
            error_at(peek(), "P007",
                     "'" + word + "' is reserved for a future version of Vela and is not supported yet");
            advance();
            synchronize_top_level();
        } else {
            error_at(peek(), "P008",
                     "expected a function declaration starting with 'fun', found " + describe_token(peek()));
            advance();
            synchronize_top_level();
        }
        skip_newlines();
    }
    return program;
}

std::optional<FunctionDecl> Parser::parse_function() {
    const Token& kw = advance(); // 'fun'

    const Token* name = expect_token(TokenKind::Identifier, "P001", "expected a function name after 'fun'");
    if (name == nullptr) {
        return std::nullopt;
    }
    if (!expect_token(TokenKind::LParen, "P001", "expected '(' after function name")) {
        return std::nullopt;
    }

    FunctionDecl function;
    function.name = name->text;
    function.name_span = name->span;
    function.span = kw.span;

    if (!parse_params(function.params)) {
        return std::nullopt;
    }

    if (match(TokenKind::Arrow)) {
        skip_newlines();
        std::optional<TypeRef> return_type = parse_type_ref();
        if (!return_type) {
            return std::nullopt;
        }
        function.return_type = std::move(*return_type);
    }

    function.body = parse_block();
    if (!function.body) {
        return std::nullopt;
    }
    function.span = merge_spans(kw.span, function.body->span);

    if (at(TokenKind::Newline) || at(TokenKind::EndOfFile)) {
        skip_newlines();
    } else if (at(TokenKind::Semicolon)) {
        error_at(peek(), "P006", "semicolons are not used in Vela; end the statement with a newline");
        advance();
        skip_newlines();
    } else {
        error_at(peek(), "P006",
                 "expected a newline after the function declaration, found " + describe_token(peek()));
    }
    return function;
}

std::optional<ClassDecl> Parser::parse_class() {
    const Token& kw = advance(); // 'class'
    const Token* name = expect_token(TokenKind::Identifier, "P001", "expected a class name after 'class'");
    if (name == nullptr) {
        return std::nullopt;
    }
    ClassDecl klass;
    klass.name = name->text;
    klass.name_span = name->span;
    klass.span = kw.span;

    if (match(TokenKind::LParen)) {
        skip_newlines();
        if (!at(TokenKind::RParen)) {
            while (true) {
                bool is_var = false;
                bool is_field = true;
                if (at(TokenKind::KwVal)) {
                    advance();
                } else if (at(TokenKind::KwVar)) {
                    is_var = true;
                    advance();
                } else if (!at(TokenKind::Identifier)) {
                    error_at(peek(), "P001",
                             "expected a constructor parameter name or 'val'/'var', found " +
                                 describe_token(peek()));
                    return std::nullopt;
                } else {
                    is_field = false; // constructor-only parameter
                }
                const Token* pname =
                    expect_token(TokenKind::Identifier, "P001", "expected a constructor parameter name");
                if (pname == nullptr) {
                    return std::nullopt;
                }
                if (!expect_token(TokenKind::Colon, "P001", "expected ':' after constructor parameter name")) {
                    return std::nullopt;
                }
                std::optional<TypeRef> type = parse_type_ref();
                if (!type) {
                    return std::nullopt;
                }
                ClassCtorParam param;
                param.is_var = is_var;
                param.is_field = is_field;
                param.name = pname->text;
                param.name_span = pname->span;
                param.type = std::move(*type);
                param.span = merge_spans(pname->span, param.type.span);
                klass.ctor_params.push_back(std::move(param));

                skip_newlines();
                if (match(TokenKind::RParen)) {
                    break;
                }
                if (!match(TokenKind::Comma)) {
                    error_at(peek(), "P001",
                             "expected ',' or ')' after constructor parameter, found " +
                                 describe_token(peek()));
                    return std::nullopt;
                }
                skip_newlines();
            }
        } else {
            advance(); // ')'
        }
    }

    if (match(TokenKind::KwExtends)) {
        const Token* parent =
            expect_token(TokenKind::Identifier, "P001", "expected a parent class name after 'extends'");
        if (parent == nullptr) {
            return std::nullopt;
        }
        klass.has_parent = true;
        klass.parent_name = parent->text;
        klass.parent_span = parent->span;
        if (at(TokenKind::LParen)) {
            Span close_span;
            if (!parse_call_arguments(klass.parent_args, close_span)) {
                return std::nullopt;
            }
        }
    }

    if (match(TokenKind::KwImplements)) {
        while (true) {
            const Token* interface_name =
                expect_token(TokenKind::Identifier, "P001", "expected an interface name after 'implements'");
            if (interface_name == nullptr) {
                return std::nullopt;
            }
            klass.interfaces.push_back(InterfaceRef{interface_name->text, interface_name->span});
            if (!match(TokenKind::Comma)) {
                break;
            }
            skip_newlines();
        }
    }

    const Token* lbrace = expect_token(TokenKind::LBrace, "P001", "expected '{' to start the class body");
    if (lbrace == nullptr) {
        return std::nullopt;
    }
    skip_newlines();
    while (!at(TokenKind::RBrace) && !at(TokenKind::EndOfFile)) {
        if (at(TokenKind::KwVal) || at(TokenKind::KwVar)) {
            const Token& field_kw = advance();
            ClassFieldDecl field;
            field.span = field_kw.span;
            field.is_var = field_kw.kind == TokenKind::KwVar;
            const Token* fname = expect_token(TokenKind::Identifier, "P001", "expected a field name");
            if (fname == nullptr) {
                synchronize_statement();
                skip_newlines();
                continue;
            }
            field.name = fname->text;
            field.name_span = fname->span;
            if (!expect_token(TokenKind::Colon, "P001", "expected ':' and a type for the field")) {
                synchronize_statement();
                skip_newlines();
                continue;
            }
            std::optional<TypeRef> type = parse_type_ref();
            if (!type) {
                synchronize_statement();
                skip_newlines();
                continue;
            }
            field.type = std::move(*type);
            if (!expect_token(TokenKind::Equal, "P001",
                              "expected '=' and an initial value for the field")) {
                synchronize_statement();
                skip_newlines();
                continue;
            }
            skip_newlines();
            ExprPtr init = parse_expression();
            if (!init) {
                synchronize_statement();
                skip_newlines();
                continue;
            }
            field.span = merge_spans(field_kw.span, init->span);
            field.init = std::move(init);
            klass.fields.push_back(std::move(field));
            expect_statement_end();
            skip_newlines();
        } else if (at(TokenKind::KwFun)) {
            std::optional<FunctionDecl> method = parse_function();
            if (method) {
                klass.methods.push_back(std::move(*method));
            } else {
                synchronize_statement();
            }
            skip_newlines();
        } else if (is_future_reserved(peek().kind)) {
            const std::string word = reserved_word(peek().kind);
            error_at(peek(), "P007",
                     "'" + word + "' is reserved for a future version of Vela and is not supported yet");
            synchronize_statement();
            skip_newlines();
        } else {
            error_at(peek(), "P001",
                     "expected a field or method declaration in class '" + klass.name + "', found " +
                         describe_token(peek()));
            synchronize_statement();
            skip_newlines();
        }
    }

    if (at(TokenKind::RBrace)) {
        const Token& rbrace = advance();
        klass.span = merge_spans(kw.span, rbrace.span);
    } else {
        error_at(peek(), "P003", "expected '}' to close class '" + klass.name + "'");
        const Token& last = tokens_[pos_ > 0 ? pos_ - 1 : 0];
        klass.span = merge_spans(kw.span, last.span);
    }

    if (at(TokenKind::Newline) || at(TokenKind::EndOfFile)) {
        skip_newlines();
    } else if (at(TokenKind::Semicolon)) {
        error_at(peek(), "P006", "semicolons are not used in Vela; end the statement with a newline");
        advance();
        skip_newlines();
    } else {
        error_at(peek(), "P006",
                 "expected a newline after the class declaration, found " + describe_token(peek()));
    }
    return klass;
}

std::optional<InterfaceDecl> Parser::parse_interface() {
    const Token& kw = advance(); // 'interface'
    const Token* name =
        expect_token(TokenKind::Identifier, "P001", "expected an interface name after 'interface'");
    if (name == nullptr) {
        return std::nullopt;
    }
    InterfaceDecl decl;
    decl.name = name->text;
    decl.name_span = name->span;
    decl.span = kw.span;

    if (!expect_token(TokenKind::LBrace, "P001", "expected '{' to start the interface body")) {
        return std::nullopt;
    }
    skip_newlines();
    while (!at(TokenKind::RBrace) && !at(TokenKind::EndOfFile)) {
        if (at(TokenKind::KwFun)) {
            const Token& fun_kw = advance();
            const Token* method_name =
                expect_token(TokenKind::Identifier, "P001", "expected a method name");
            if (method_name == nullptr) {
                synchronize_statement();
                skip_newlines();
                continue;
            }
            if (!expect_token(TokenKind::LParen, "P001", "expected '(' after method name")) {
                synchronize_statement();
                skip_newlines();
                continue;
            }
            InterfaceMethodDecl method;
            method.name = method_name->text;
            method.name_span = method_name->span;
            method.span = merge_spans(fun_kw.span, method_name->span);
            if (!parse_params(method.params)) {
                synchronize_statement();
                skip_newlines();
                continue;
            }
            if (match(TokenKind::Arrow)) {
                skip_newlines();
                std::optional<TypeRef> return_type = parse_type_ref();
                if (!return_type) {
                    synchronize_statement();
                    skip_newlines();
                    continue;
                }
                method.span = merge_spans(method.span, return_type->span);
                method.return_type = std::move(*return_type);
            }
            if (at(TokenKind::LBrace)) {
                error_at(peek(), "P001",
                         "interface methods cannot have a body; implement them in a class");
                std::unique_ptr<BlockStmt> ignored = parse_block();
                (void)ignored;
            }
            expect_statement_end();
            decl.methods.push_back(std::move(method));
            skip_newlines();
        } else if (is_future_reserved(peek().kind)) {
            const std::string word = reserved_word(peek().kind);
            error_at(peek(), "P007",
                     "'" + word + "' is reserved for a future version of Vela and is not supported yet");
            synchronize_statement();
            skip_newlines();
        } else {
            error_at(peek(), "P001",
                     "expected a method declaration in interface '" + decl.name + "', found " +
                         describe_token(peek()));
            synchronize_statement();
            skip_newlines();
        }
    }

    if (at(TokenKind::RBrace)) {
        const Token& rbrace = advance();
        decl.span = merge_spans(kw.span, rbrace.span);
    } else {
        error_at(peek(), "P003", "expected '}' to close interface '" + decl.name + "'");
        const Token& last = tokens_[pos_ > 0 ? pos_ - 1 : 0];
        decl.span = merge_spans(kw.span, last.span);
    }

    if (at(TokenKind::Newline) || at(TokenKind::EndOfFile)) {
        skip_newlines();
    } else if (at(TokenKind::Semicolon)) {
        error_at(peek(), "P006", "semicolons are not used in Vela; end the statement with a newline");
        advance();
        skip_newlines();
    } else {
        error_at(peek(), "P006",
                 "expected a newline after the interface declaration, found " + describe_token(peek()));
    }
    return decl;
}

bool Parser::parse_params(std::vector<Param>& out) {
    // Caller already consumed '('.
    skip_newlines();
    if (match(TokenKind::RParen)) {
        return true;
    }
    while (true) {
        const Token* name = expect_token(TokenKind::Identifier, "P001", "expected a parameter name");
        if (name == nullptr) {
            return false;
        }
        if (!expect_token(TokenKind::Colon, "P001", "expected ':' after parameter name")) {
            return false;
        }
        std::optional<TypeRef> type = parse_type_ref();
        if (!type) {
            return false;
        }
        Param param;
        param.name = name->text;
        param.name_span = name->span;
        param.type = std::move(*type);
        param.span = merge_spans(name->span, param.type.span);
        out.push_back(std::move(param));

        skip_newlines();
        if (match(TokenKind::RParen)) {
            return true;
        }
        if (!match(TokenKind::Comma)) {
            error_at(peek(), "P001",
                     "expected ',' or ')' after parameter, found " + describe_token(peek()));
            return false;
        }
        skip_newlines();
    }
}

std::optional<TypeRef> Parser::parse_type_ref() {
    const Token* token =
        expect_token(TokenKind::Identifier, "P004", "expected a type name (Int, Bool, String, Void, or List<T>)");
    if (token == nullptr) {
        return std::nullopt;
    }
    TypeRef ref;
    ref.span = token->span;
    ref.name = token->text;
    if (match(TokenKind::Less)) {
        skip_newlines();
        while (true) {
            std::optional<TypeRef> argument = parse_type_ref();
            if (!argument) {
                return std::nullopt;
            }
            ref.args.push_back(std::move(*argument));
            skip_newlines();
            if (match(TokenKind::Comma)) {
                skip_newlines();
                continue;
            }
            break;
        }
        const Token* close = expect_token(TokenKind::Greater, "P001", "expected '>' after type arguments");
        if (close == nullptr) {
            return std::nullopt;
        }
        ref.span = merge_spans(ref.span, close->span);
    }
    return ref;
}

std::unique_ptr<BlockStmt> Parser::parse_block() {
    const Token* lbrace = expect_token(TokenKind::LBrace, "P001", "expected '{'");
    if (lbrace == nullptr) {
        return nullptr;
    }
    auto block = std::make_unique<BlockStmt>(lbrace->span);
    skip_newlines();

    while (!at(TokenKind::RBrace) && !at(TokenKind::EndOfFile)) {
        const std::size_t before = pos_;
        StmtPtr statement = parse_statement();
        if (statement) {
            block->statements.push_back(std::move(statement));
        } else {
            synchronize_statement();
        }
        skip_newlines();
        if (pos_ == before && !at(TokenKind::RBrace) && !at(TokenKind::EndOfFile)) {
            advance();
            skip_newlines();
        }
    }

    if (at(TokenKind::RBrace)) {
        const Token& rbrace = advance();
        block->span = merge_spans(lbrace->span, rbrace.span);
    } else {
        error_at(peek(), "P003", "expected '}' to close this block");
        const Token& last = tokens_[pos_ > 0 ? pos_ - 1 : 0];
        block->span = merge_spans(lbrace->span, last.span);
    }
    return block;
}

StmtPtr Parser::parse_statement() {
    if (at(TokenKind::KwVal) || at(TokenKind::KwVar)) {
        return parse_var_decl();
    }
    if (at(TokenKind::KwIf)) {
        return parse_if(true);
    }
    if (at(TokenKind::KwWhile)) {
        return parse_while();
    }
    if (at(TokenKind::KwFor)) {
        return parse_for();
    }
    if (at(TokenKind::KwReturn)) {
        return parse_return();
    }
    if (at(TokenKind::KwBreak)) {
        const Token& kw = advance();
        Span span = kw.span;
        expect_statement_end();
        return std::make_unique<BreakStmt>(span);
    }
    if (at(TokenKind::KwContinue)) {
        const Token& kw = advance();
        Span span = kw.span;
        expect_statement_end();
        return std::make_unique<ContinueStmt>(span);
    }
    if (at(TokenKind::LBrace)) {
        return parse_block_statement();
    }
    if (at(TokenKind::Semicolon)) {
        error_at(peek(), "P006", "semicolons are not used in Vela; end the statement with a newline");
        synchronize_statement();
        return nullptr;
    }
    if (is_future_reserved(peek().kind)) {
        const std::string word = reserved_word(peek().kind);
        error_at(peek(), "P007",
                 "'" + word + "' is reserved for a future version of Vela and is not supported yet");
        synchronize_statement();
        return nullptr;
    }

    ExprPtr expr = parse_expression();
    if (!expr) {
        return nullptr;
    }

    if (match(TokenKind::Equal)) {
        skip_newlines();
        ExprPtr value = parse_expression();
        if (!value) {
            return nullptr;
        }
        if (expr->kind == ExprKind::Name) {
            const auto& name = static_cast<const NameExpr&>(*expr);
            Span span = merge_spans(name.span, value->span);
            std::string assigned_name = name.name;
            Span name_span = name.span;
            auto statement = std::make_unique<AssignStmt>(span, std::move(assigned_name), name_span,
                                                          std::move(value));
            expect_statement_end();
            return statement;
        }
        if (expr->kind == ExprKind::Index) {
            auto& index_expr = static_cast<IndexExpr&>(*expr);
            Span span = merge_spans(index_expr.span, value->span);
            auto statement = std::make_unique<IndexAssignStmt>(
                span, std::move(index_expr.target), std::move(index_expr.index), std::move(value));
            expect_statement_end();
            return statement;
        }
        if (expr->kind == ExprKind::Member) {
            auto& member = static_cast<MemberExpr&>(*expr);
            Span span = merge_spans(member.span, value->span);
            std::string member_name = member.name;
            Span member_span = member.name_span;
            auto statement = std::make_unique<MemberAssignStmt>(
                span, std::move(member.receiver), std::move(member_name), member_span, std::move(value));
            expect_statement_end();
            return statement;
        }
        // Invalid target: report it, keep parsing the value for diagnostics,
        // and preserve statement synchronization for recovery.
        diagnostics_.error(
            "P009", expr->span,
            "invalid assignment target; only variables, list elements, and fields can be assigned");
        Span span = merge_spans(expr->span, value->span);
        auto statement = std::make_unique<ExprStmt>(span, std::move(value));
        expect_statement_end();
        return statement;
    }

    Span span = expr->span;
    auto statement = std::make_unique<ExprStmt>(span, std::move(expr));
    expect_statement_end();
    return statement;
}

StmtPtr Parser::parse_var_decl() {
    const Token& keyword = advance(); // 'val' or 'var'
    const bool is_var = keyword.kind == TokenKind::KwVar;

    const Token* name = expect_token(TokenKind::Identifier, "P001",
                                     std::string("expected a variable name after '") +
                                         (is_var ? "var" : "val") + "'");
    if (name == nullptr) {
        return nullptr;
    }

    auto statement = std::make_unique<VarDeclStmt>(keyword.span, is_var, name->text, name->span);

    if (match(TokenKind::Colon)) {
        std::optional<TypeRef> type = parse_type_ref();
        if (!type) {
            return nullptr;
        }
        statement->type = std::move(*type);
    }

    if (!expect_token(TokenKind::Equal, "P001",
                      "expected '=' and an initial value for the variable")) {
        return nullptr;
    }
    skip_newlines();
    ExprPtr init = parse_expression();
    if (!init) {
        return nullptr;
    }
    statement->span = merge_spans(keyword.span, init->span);
    statement->init = std::move(init);
    expect_statement_end();
    return statement;
}

StmtPtr Parser::parse_for() {
    const Token& kw = advance(); // 'for'
    if (!expect_token(TokenKind::LParen, "P001", "expected '(' after 'for'")) {
        return nullptr;
    }
    const Token* name = expect_token(TokenKind::Identifier, "P001", "expected a loop variable name");
    if (name == nullptr) {
        return nullptr;
    }
    if (!expect_token(TokenKind::KwIn, "P001", "expected 'in' after the loop variable")) {
        return nullptr;
    }
    skip_newlines();
    ExprPtr first = parse_expression();
    if (!first) {
        return nullptr;
    }
    auto statement = std::make_unique<ForStmt>(kw.span);
    statement->name = name->text;
    statement->name_span = name->span;

    if (match(TokenKind::DotDot)) {
        skip_newlines();
        ExprPtr end = parse_expression();
        if (!end) {
            return nullptr;
        }
        statement->is_range = true;
        statement->range_start = std::move(first);
        statement->range_end = std::move(end);
    } else {
        statement->iterable = std::move(first);
    }

    if (!expect_token(TokenKind::RParen, "P001", "expected ')' after the for header")) {
        return nullptr;
    }
    std::unique_ptr<BlockStmt> body = parse_block();
    if (!body) {
        return nullptr;
    }
    statement->body = std::move(body);
    statement->span = merge_spans(kw.span, statement->body->span);
    expect_statement_end();
    return statement;
}

StmtPtr Parser::parse_if(bool require_end) {
    const Token& kw = advance(); // 'if'
    if (!expect_token(TokenKind::LParen, "P001", "expected '(' after 'if'")) {
        return nullptr;
    }
    ExprPtr cond = parse_expression();
    if (!cond) {
        return nullptr;
    }
    if (!expect_token(TokenKind::RParen, "P001", "expected ')' after the if condition")) {
        return nullptr;
    }
    std::unique_ptr<BlockStmt> then_block = parse_block();
    if (!then_block) {
        return nullptr;
    }
    Span end_span = then_block->span;

    StmtPtr else_branch;
    bool else_found = at(TokenKind::KwElse);
    if (!else_found) {
        std::size_t look = 0;
        while (peek(look).kind == TokenKind::Newline) {
            ++look;
        }
        if (peek(look).kind == TokenKind::KwElse) {
            skip_newlines();
            else_found = true;
        }
    }
    if (else_found) {
        advance(); // 'else'
        if (at(TokenKind::KwIf)) {
            StmtPtr nested = parse_if(false);
            if (!nested) {
                return nullptr;
            }
            end_span = nested->span;
            else_branch = std::move(nested);
        } else {
            std::unique_ptr<BlockStmt> else_block = parse_block();
            if (!else_block) {
                return nullptr;
            }
            end_span = else_block->span;
            else_branch = std::move(else_block);
        }
    }

    auto statement = std::make_unique<IfStmt>(merge_spans(kw.span, end_span), std::move(cond),
                                              std::move(then_block), std::move(else_branch));
    if (require_end) {
        expect_statement_end();
    }
    return statement;
}

StmtPtr Parser::parse_while() {
    const Token& kw = advance(); // 'while'
    if (!expect_token(TokenKind::LParen, "P001", "expected '(' after 'while'")) {
        return nullptr;
    }
    ExprPtr cond = parse_expression();
    if (!cond) {
        return nullptr;
    }
    if (!expect_token(TokenKind::RParen, "P001", "expected ')' after the while condition")) {
        return nullptr;
    }
    std::unique_ptr<BlockStmt> body = parse_block();
    if (!body) {
        return nullptr;
    }
    Span end_span = body->span;
    auto statement = std::make_unique<WhileStmt>(merge_spans(kw.span, end_span), std::move(cond),
                                                 std::move(body));
    expect_statement_end();
    return statement;
}

StmtPtr Parser::parse_return() {
    const Token& kw = advance(); // 'return'
    ExprPtr value;
    if (!at(TokenKind::Newline) && !at(TokenKind::RBrace) && !at(TokenKind::EndOfFile) &&
        !at(TokenKind::Semicolon)) {
        value = parse_expression();
        if (!value) {
            return nullptr;
        }
    }
    Span end_span = value ? value->span : kw.span;
    auto statement = std::make_unique<ReturnStmt>(merge_spans(kw.span, end_span), std::move(value));
    expect_statement_end();
    return statement;
}

StmtPtr Parser::parse_block_statement() {
    std::unique_ptr<BlockStmt> block = parse_block();
    if (!block) {
        return nullptr;
    }
    expect_statement_end();
    return block;
}

ExprPtr Parser::parse_expression() {
    return parse_or();
}

ExprPtr Parser::parse_or() {
    ExprPtr lhs = parse_and();
    if (!lhs) {
        return nullptr;
    }
    while (match(TokenKind::PipePipe)) {
        skip_newlines();
        ExprPtr rhs = parse_and();
        if (!rhs) {
            return nullptr;
        }
        Span span = merge_spans(lhs->span, rhs->span);
        lhs = std::make_unique<BinaryExpr>(span, BinaryOp::Or, std::move(lhs), std::move(rhs));
    }
    return lhs;
}

ExprPtr Parser::parse_and() {
    ExprPtr lhs = parse_equality();
    if (!lhs) {
        return nullptr;
    }
    while (match(TokenKind::AmpAmp)) {
        skip_newlines();
        ExprPtr rhs = parse_equality();
        if (!rhs) {
            return nullptr;
        }
        Span span = merge_spans(lhs->span, rhs->span);
        lhs = std::make_unique<BinaryExpr>(span, BinaryOp::And, std::move(lhs), std::move(rhs));
    }
    return lhs;
}

ExprPtr Parser::parse_equality() {
    ExprPtr lhs = parse_comparison();
    if (!lhs) {
        return nullptr;
    }
    while (at(TokenKind::EqualEqual) || at(TokenKind::BangEqual)) {
        const TokenKind op_kind = advance().kind;
        skip_newlines();
        ExprPtr rhs = parse_comparison();
        if (!rhs) {
            return nullptr;
        }
        const BinaryOp op = op_kind == TokenKind::EqualEqual ? BinaryOp::Eq : BinaryOp::NotEq;
        Span span = merge_spans(lhs->span, rhs->span);
        lhs = std::make_unique<BinaryExpr>(span, op, std::move(lhs), std::move(rhs));
    }
    return lhs;
}

ExprPtr Parser::parse_comparison() {
    ExprPtr lhs = parse_term();
    if (!lhs) {
        return nullptr;
    }
    while (at(TokenKind::Less) || at(TokenKind::LessEqual) || at(TokenKind::Greater) ||
           at(TokenKind::GreaterEqual)) {
        const TokenKind op_kind = advance().kind;
        skip_newlines();
        ExprPtr rhs = parse_term();
        if (!rhs) {
            return nullptr;
        }
        BinaryOp op = BinaryOp::Lt;
        switch (op_kind) {
            case TokenKind::Less:
                op = BinaryOp::Lt;
                break;
            case TokenKind::LessEqual:
                op = BinaryOp::LtEq;
                break;
            case TokenKind::Greater:
                op = BinaryOp::Gt;
                break;
            default:
                op = BinaryOp::GtEq;
                break;
        }
        Span span = merge_spans(lhs->span, rhs->span);
        lhs = std::make_unique<BinaryExpr>(span, op, std::move(lhs), std::move(rhs));
    }
    return lhs;
}

ExprPtr Parser::parse_term() {
    ExprPtr lhs = parse_factor();
    if (!lhs) {
        return nullptr;
    }
    while (at(TokenKind::Plus) || at(TokenKind::Minus)) {
        const TokenKind op_kind = advance().kind;
        skip_newlines();
        ExprPtr rhs = parse_factor();
        if (!rhs) {
            return nullptr;
        }
        const BinaryOp op = op_kind == TokenKind::Plus ? BinaryOp::Add : BinaryOp::Sub;
        Span span = merge_spans(lhs->span, rhs->span);
        lhs = std::make_unique<BinaryExpr>(span, op, std::move(lhs), std::move(rhs));
    }
    return lhs;
}

ExprPtr Parser::parse_factor() {
    ExprPtr lhs = parse_unary();
    if (!lhs) {
        return nullptr;
    }
    while (at(TokenKind::Star) || at(TokenKind::Slash) || at(TokenKind::Percent)) {
        const TokenKind op_kind = advance().kind;
        skip_newlines();
        ExprPtr rhs = parse_unary();
        if (!rhs) {
            return nullptr;
        }
        BinaryOp op = BinaryOp::Mul;
        if (op_kind == TokenKind::Slash) {
            op = BinaryOp::Div;
        } else if (op_kind == TokenKind::Percent) {
            op = BinaryOp::Mod;
        }
        Span span = merge_spans(lhs->span, rhs->span);
        lhs = std::make_unique<BinaryExpr>(span, op, std::move(lhs), std::move(rhs));
    }
    return lhs;
}

ExprPtr Parser::parse_unary() {
    if (at(TokenKind::Minus) || at(TokenKind::Bang)) {
        const Token& op_token = advance();
        skip_newlines();
        ExprPtr operand = parse_unary();
        if (!operand) {
            return nullptr;
        }
        const UnaryOp op = op_token.kind == TokenKind::Minus ? UnaryOp::Neg : UnaryOp::Not;
        Span span = merge_spans(op_token.span, operand->span);
        return std::make_unique<UnaryExpr>(span, op, std::move(operand));
    }
    return parse_postfix();
}

ExprPtr Parser::parse_postfix() {
    ExprPtr expr = parse_primary();
    if (!expr) {
        return nullptr;
    }
    while (true) {
        if (match(TokenKind::LBracket)) {
            skip_newlines();
            ExprPtr index = parse_expression();
            if (!index) {
                return nullptr;
            }
            skip_newlines();
            const Token* close =
                expect_token(TokenKind::RBracket, "P001", "expected ']' after the index expression");
            if (close == nullptr) {
                return nullptr;
            }
            Span span = merge_spans(expr->span, close->span);
            expr = std::make_unique<IndexExpr>(span, std::move(expr), std::move(index));
            continue;
        }
        if (match(TokenKind::Dot)) {
            const Token* member =
                expect_token(TokenKind::Identifier, "P001", "expected a member name after '.'");
            if (member == nullptr) {
                return nullptr;
            }
            if (at(TokenKind::LParen)) {
                std::vector<ExprPtr> args;
                Span close_span;
                if (!parse_call_arguments(args, close_span)) {
                    return nullptr;
                }
                auto call = std::make_unique<MethodCallExpr>(
                    merge_spans(expr->span, close_span), std::move(expr), member->text, member->span);
                call->args = std::move(args);
                expr = std::move(call);
            } else {
                Span span = merge_spans(expr->span, member->span);
                expr = std::make_unique<MemberExpr>(span, std::move(expr), member->text, member->span);
            }
            continue;
        }
        break;
    }
    return expr;
}

bool Parser::parse_call_arguments(std::vector<ExprPtr>& args, Span& close_span) {
    const Token* open =
        expect_token(TokenKind::LParen, "P001", "expected '(' before the argument list");
    if (open == nullptr) {
        return false;
    }
    (void)open;
    skip_newlines();
    if (!at(TokenKind::RParen)) {
        while (true) {
            ExprPtr arg = parse_expression();
            if (!arg) {
                return false;
            }
            args.push_back(std::move(arg));
            skip_newlines();
            if (match(TokenKind::Comma)) {
                skip_newlines();
                if (at(TokenKind::RParen)) {
                    break; // trailing comma
                }
                continue;
            }
            break;
        }
    }
    const Token* rparen =
        expect_token(TokenKind::RParen, "P001", "expected ')' after function arguments");
    if (rparen == nullptr) {
        return false;
    }
    close_span = rparen->span;
    return true;
}

ExprPtr Parser::parse_primary() {
    const Token& token = peek();
    switch (token.kind) {
        case TokenKind::IntLiteral:
            advance();
            return std::make_unique<IntLitExpr>(token.span, token.int_value);
        case TokenKind::StringLiteral:
            advance();
            if (!token.pieces.empty()) {
                return parse_interpolated_string(token);
            }
            return std::make_unique<StringLitExpr>(token.span, token.text);
        case TokenKind::KwTrue:
            advance();
            return std::make_unique<BoolLitExpr>(token.span, true);
        case TokenKind::KwFalse:
            advance();
            return std::make_unique<BoolLitExpr>(token.span, false);
        case TokenKind::KwThis:
            advance();
            return std::make_unique<ThisExpr>(token.span);
        case TokenKind::Identifier:
            if (peek(1).kind == TokenKind::LParen) {
                return parse_call();
            }
            advance();
            return std::make_unique<NameExpr>(token.span, token.text);
        case TokenKind::LParen: {
            advance();
            skip_newlines();
            ExprPtr expr = parse_expression();
            if (!expr) {
                return nullptr;
            }
            skip_newlines();
            const Token* rparen =
                expect_token(TokenKind::RParen, "P001", "expected ')' after the expression");
            if (rparen == nullptr) {
                return nullptr;
            }
            expr->span = merge_spans(token.span, rparen->span);
            return expr;
        }
        case TokenKind::LBracket:
            return parse_list_literal();
        default:
            error_at(token, "P002", "expected an expression, found " + describe_token(token));
            return nullptr;
    }
}

ExprPtr Parser::parse_list_literal() {
    const Token& open = advance(); // '['
    auto list = std::make_unique<ListLitExpr>(open.span);
    skip_newlines();
    if (!at(TokenKind::RBracket)) {
        while (true) {
            ExprPtr element = parse_expression();
            if (!element) {
                return nullptr;
            }
            list->elements.push_back(std::move(element));
            skip_newlines();
            if (match(TokenKind::Comma)) {
                skip_newlines();
                if (at(TokenKind::RBracket)) {
                    break; // trailing comma is allowed
                }
                continue;
            }
            break;
        }
    }
    const Token* close =
        expect_token(TokenKind::RBracket, "P001", "expected ']' to close the list literal");
    if (close == nullptr) {
        return nullptr;
    }
    list->span = merge_spans(open.span, close->span);
    return list;
}

ExprPtr Parser::parse_embedded_expression() {
    skip_newlines();
    ExprPtr expression = parse_expression();
    if (!expression) {
        return nullptr;
    }
    skip_newlines();
    if (!at(TokenKind::EndOfFile)) {
        error_at(peek(), "P002",
                 "unexpected " + describe_token(peek()) + " in string interpolation");
        return nullptr;
    }
    return expression;
}

ExprPtr Parser::parse_interpolated_string(const Token& token) {
    std::vector<ExprPtr> parts;
    for (const StringPiece& piece : token.pieces) {
        if (piece.kind == StringPieceKind::Literal) {
            if (!piece.text.empty()) {
                parts.push_back(std::make_unique<StringLitExpr>(piece.span, piece.text));
            }
            continue;
        }
        // Re-lex the raw expression fragment with offsets in the original file
        // so every inner diagnostic points at the right characters.
        Lexer sub_lexer(piece.span.file, piece.text, diagnostics_, piece.span.begin);
        std::vector<Token> sub_tokens = sub_lexer.tokenize();
        Parser sub_parser(sub_tokens, diagnostics_);
        ExprPtr expression = sub_parser.parse_embedded_expression();
        if (!expression) {
            return nullptr;
        }
        auto call = std::make_unique<CallExpr>(expression->span, "toString", expression->span);
        call->args.push_back(std::move(expression));
        parts.push_back(std::move(call));
    }

    if (parts.empty()) {
        // A lex error can leave an interpolated token with no pieces; treat it
        // as an empty string so parsing can continue without crashing.
        return std::make_unique<StringLitExpr>(token.span, "");
    }

    ExprPtr result = std::move(parts[0]);
    for (std::size_t i = 1; i < parts.size(); ++i) {
        Span span = merge_spans(result->span, parts[i]->span);
        result = std::make_unique<BinaryExpr>(span, BinaryOp::Add, std::move(result),
                                              std::move(parts[i]));
    }
    return result;
}

ExprPtr Parser::parse_call() {
    const Token& name = advance(); // identifier
    std::vector<ExprPtr> args;
    Span close_span;
    if (!parse_call_arguments(args, close_span)) {
        return nullptr;
    }
    auto call = std::make_unique<CallExpr>(merge_spans(name.span, close_span), name.text, name.span);
    call->args = std::move(args);
    return call;
}

} // namespace vela
