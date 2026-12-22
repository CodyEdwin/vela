#include "front/parser.hpp"

#include "front/lexer.hpp"

#include <limits>
#include <utility>

namespace vela {

namespace {

constexpr std::size_t kNoPosition = std::numeric_limits<std::size_t>::max();

bool is_future_reserved(TokenKind kind) {
    switch (kind) {
        case TokenKind::KwIn:
        case TokenKind::KwExtends:
        case TokenKind::KwImplements:
        case TokenKind::KwModule:
        case TokenKind::KwType:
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

void Parser::expect_semicolon() {
    if (match(TokenKind::Semicolon)) {
        return;
    }
    error_at(peek(), "P006", "expected ';' after statement, found " + describe_token(peek()));
}

void Parser::synchronize_statement() {
    if (at(TokenKind::RBrace) || at(TokenKind::EndOfFile)) {
        return;
    }
    while (!at(TokenKind::Semicolon) && !at(TokenKind::RBrace) && !at(TokenKind::EndOfFile)) {
        advance();
    }
    if (at(TokenKind::Semicolon)) {
        advance();
    }
}

std::size_t Parser::skip_type_speculation(std::size_t position) const {
    if (position >= tokens_.size() || tokens_[position].kind != TokenKind::Identifier) {
        return kNoPosition;
    }
    std::size_t p = position + 1;
    while (p + 1 < tokens_.size() && tokens_[p].kind == TokenKind::Dot &&
           tokens_[p + 1].kind == TokenKind::Identifier) {
        p += 2;
    }
    if (p < tokens_.size() && tokens_[p].kind == TokenKind::Less) {
        int depth = 0;
        bool closed = false;
        while (p < tokens_.size()) {
            const TokenKind kind = tokens_[p].kind;
            if (kind == TokenKind::Less) {
                ++depth;
                ++p;
            } else if (kind == TokenKind::Greater) {
                --depth;
                ++p;
                if (depth == 0) {
                    closed = true;
                    break;
                }
            } else if (kind == TokenKind::Identifier || kind == TokenKind::Comma ||
                       kind == TokenKind::Question || kind == TokenKind::Dot) {
                ++p;
            } else {
                return kNoPosition;
            }
        }
        if (!closed) {
            return kNoPosition;
        }
    }
    if (p < tokens_.size() && tokens_[p].kind == TokenKind::Question) {
        ++p;
    }
    return p;
}

bool Parser::looks_like_var_decl() const {
    const std::size_t after_type = skip_type_speculation(pos_);
    if (after_type == kNoPosition || after_type + 1 >= tokens_.size()) {
        return false;
    }
    return tokens_[after_type].kind == TokenKind::Identifier &&
           tokens_[after_type + 1].kind == TokenKind::Equal;
}

bool Parser::looks_like_function_start(std::size_t position) const {
    const std::size_t after_return_type = skip_type_speculation(position);
    if (after_return_type == kNoPosition || after_return_type + 1 >= tokens_.size()) {
        return false;
    }
    return tokens_[after_return_type].kind == TokenKind::Identifier &&
           tokens_[after_return_type + 1].kind == TokenKind::LParen;
}

void Parser::synchronize_top_level() {
    int brace_depth = 0;
    while (!at(TokenKind::EndOfFile)) {
        if (brace_depth == 0) {
            if (at(TokenKind::KwClass) || at(TokenKind::KwInterface) || at(TokenKind::KwEnum) ||
                at(TokenKind::KwRecord) || at(TokenKind::KwSealed) ||
                is_future_reserved(peek().kind) || looks_like_function_start(pos_)) {
                return;
            }
        }
        if (at(TokenKind::LBrace)) {
            ++brace_depth;
        } else if (at(TokenKind::RBrace) && brace_depth > 0) {
            --brace_depth;
        }
        advance();
    }
}

Program Parser::parse_program() {
    Program program;

    if (at(TokenKind::KwPackage)) {
        const Token& kw = advance();
        PackageDecl pkg;
        pkg.span = kw.span;
        const Token* first =
            expect_token(TokenKind::Identifier, "P001", "expected a package name after 'package'");
        if (first == nullptr) {
            synchronize_top_level();
        } else {
            pkg.parts.push_back(first->text);
            pkg.name = first->text;
            pkg.span = merge_spans(kw.span, first->span);
            while (match(TokenKind::Dot)) {
                const Token* part = expect_token(TokenKind::Identifier, "P001",
                                                 "expected a package name segment after '.'");
                if (part == nullptr) {
                    break;
                }
                pkg.parts.push_back(part->text);
                pkg.name += ".";
                pkg.name += part->text;
                pkg.span = merge_spans(pkg.span, part->span);
            }
            if (expect_token(TokenKind::Semicolon, "P006",
                             "expected ';' after package declaration") != nullptr) {
                pkg.span = merge_spans(pkg.span, tokens_[pos_ - 1].span);
            }
            program.package = std::move(pkg);
        }
    }

    while (at(TokenKind::KwImport)) {
        const Token& kw = advance();
        ImportDecl import;
        import.span = kw.span;
        bool ok = true;
        const Token* first =
            expect_token(TokenKind::Identifier, "P001", "expected a package name after 'import'");
        if (first == nullptr) {
            ok = false;
        } else {
            import.segments.push_back(first->text);
            import.span = merge_spans(kw.span, first->span);
            while (match(TokenKind::Dot)) {
                if (match(TokenKind::Star)) {
                    import.wildcard = true;
                    import.span = merge_spans(import.span, tokens_[pos_ - 1].span);
                    break;
                }
                const Token* part = expect_token(TokenKind::Identifier, "P001",
                                                 "expected an imported name or '*' after '.'");
                if (part == nullptr) {
                    ok = false;
                    break;
                }
                import.segments.push_back(part->text);
                import.span = merge_spans(import.span, part->span);
            }
            if (ok && match(TokenKind::Semicolon)) {
                import.span = merge_spans(import.span, tokens_[pos_ - 1].span);
            } else if (ok) {
                error_at(peek(), "P006", "expected ';' after import declaration, found " +
                                             describe_token(peek()));
                ok = false;
            }
        }
        if (!ok) {
            synchronize_top_level();
        } else {
            program.imports.push_back(std::move(import));
        }
    }

    while (!at(TokenKind::EndOfFile)) {
        if (match(TokenKind::Semicolon)) {
            continue; // tolerate empty declarations
        }
        bool is_public = false;
        if (match(TokenKind::KwPublic)) {
            is_public = true;
        } else if (at(TokenKind::KwPrivate)) {
            error_at(peek(), "P001",
                     "'private' is not allowed on top-level declarations; top-level declarations "
                     "are package-private by default (use 'public' to export)");
            advance();
            synchronize_top_level();
            continue;
        }
        const bool is_test_start =
            at(TokenKind::Identifier) && peek().text == "test" &&
            (peek(1).kind == TokenKind::StringLiteral || peek(1).kind == TokenKind::LBrace);
        if (is_public && is_test_start) {
            error_at(peek(), "P001", "test blocks cannot be marked public");
            advance();
            synchronize_top_level();
            continue;
        }
        if (is_public &&
            !(at(TokenKind::KwClass) || at(TokenKind::KwInterface) || at(TokenKind::KwEnum) ||
              at(TokenKind::KwRecord) ||
              (at(TokenKind::KwSealed) &&
               (peek(1).kind == TokenKind::KwClass || peek(1).kind == TokenKind::KwInterface)) ||
              at(TokenKind::Identifier))) {
            error_at(peek(), "P001",
                     "expected a top-level declaration after 'public', found " +
                         describe_token(peek()));
            synchronize_top_level();
            continue;
        }
        if (!is_public && at(TokenKind::KwPackage)) {
            error_at(peek(), "P001",
                     "package declaration must be the first declaration in the file");
            advance();
            synchronize_top_level();
        } else if (at(TokenKind::KwImport)) {
            error_at(peek(), "P001",
                     "import declarations must appear before other declarations");
            advance();
            synchronize_top_level();
        } else if (at(TokenKind::KwSealed) && peek(1).kind == TokenKind::KwClass) {
            const std::size_t before = pos_;
            std::optional<ClassDecl> klass = parse_class();
            if (klass) {
                klass->is_public = is_public;
                program.classes.push_back(std::move(*klass));
            } else {
                if (pos_ == before) {
                    advance();
                }
                synchronize_top_level();
            }
        } else if (at(TokenKind::KwSealed) && peek(1).kind == TokenKind::KwInterface) {
            const std::size_t before = pos_;
            std::optional<InterfaceDecl> iface = parse_interface();
            if (iface) {
                iface->is_public = is_public;
                program.interfaces.push_back(std::move(*iface));
            } else {
                if (pos_ == before) {
                    advance();
                }
                synchronize_top_level();
            }
        } else if (at(TokenKind::KwSealed)) {
            error_at(peek(), "P001", "'sealed' must be followed by 'class' or 'interface'");
            advance();
            synchronize_top_level();
        } else if (at(TokenKind::KwClass)) {
            const std::size_t before = pos_;
            std::optional<ClassDecl> klass = parse_class();
            if (klass) {
                klass->is_public = is_public;
                program.classes.push_back(std::move(*klass));
            } else {
                if (pos_ == before) {
                    advance();
                }
                synchronize_top_level();
            }
        } else if (at(TokenKind::KwInterface)) {
            const std::size_t before = pos_;
            std::optional<InterfaceDecl> iface = parse_interface();
            if (iface) {
                iface->is_public = is_public;
                program.interfaces.push_back(std::move(*iface));
            } else {
                if (pos_ == before) {
                    advance();
                }
                synchronize_top_level();
            }
        } else if (at(TokenKind::KwEnum)) {
            const std::size_t before = pos_;
            std::optional<EnumDecl> enum_decl = parse_enum();
            if (enum_decl) {
                enum_decl->is_public = is_public;
                program.enums.push_back(std::move(*enum_decl));
            } else {
                if (pos_ == before) {
                    advance();
                }
                synchronize_top_level();
            }
        } else if (at(TokenKind::KwRecord)) {
            const std::size_t before = pos_;
            std::optional<RecordDecl> record_decl = parse_record();
            if (record_decl) {
                record_decl->is_public = is_public;
                program.records.push_back(std::move(*record_decl));
            } else {
                if (pos_ == before) {
                    advance();
                }
                synchronize_top_level();
            }
        } else if (is_future_reserved(peek().kind)) {
            const std::string word = reserved_word(peek().kind);
            error_at(peek(), "P007",
                     "'" + word + "' is reserved for a future version of Vela and is not supported yet");
            advance();
            synchronize_top_level();
        } else if (is_test_start) {
            const std::size_t before = pos_;
            std::optional<TestDecl> test = parse_test();
            if (test) {
                program.tests.push_back(std::move(*test));
            } else {
                if (pos_ == before) {
                    advance();
                }
                synchronize_top_level();
            }
        } else if (at(TokenKind::Identifier)) {
            const std::size_t before = pos_;
            std::optional<FunctionDecl> function = parse_function();
            if (function) {
                function->is_public = is_public;
                program.functions.push_back(std::move(*function));
            } else {
                if (pos_ == before) {
                    advance();
                }
                synchronize_top_level();
            }
        } else {
            error_at(peek(), "P008",
                     "expected a declaration starting with a return type, 'class', or 'interface', found " +
                         describe_token(peek()));
            advance();
            synchronize_top_level();
        }
    }
    return program;
}

bool Parser::parse_qualified_name(std::string& out, Span& span, std::string message) {
    const Token* first = expect_token(TokenKind::Identifier, "P001", std::move(message));
    if (first == nullptr) {
        return false;
    }
    out = first->text;
    span = first->span;
    while (match(TokenKind::Dot)) {
        const Token* part =
            expect_token(TokenKind::Identifier, "P001", "expected a name after '.'");
        if (part == nullptr) {
            return false;
        }
        out += ".";
        out += part->text;
        span = merge_spans(span, part->span);
    }
    return true;
}

std::optional<TypeRef> Parser::parse_type_ref() {
    const Token* token = expect_token(TokenKind::Identifier, "P004",
                                      "expected a type name (Int, Bool, String, Void, List<T>, or a class/interface)");
    if (token == nullptr) {
        return std::nullopt;
    }
    TypeRef ref;
    ref.span = token->span;
    ref.name = token->text;
    while (match(TokenKind::Dot)) {
        const Token* part =
            expect_token(TokenKind::Identifier, "P004", "expected a type name after '.'");
        if (part == nullptr) {
            return std::nullopt;
        }
        ref.name += ".";
        ref.name += part->text;
        ref.span = merge_spans(ref.span, part->span);
    }
    if (match(TokenKind::Less)) {
        while (true) {
            std::optional<TypeRef> argument = parse_type_ref();
            if (!argument) {
                return std::nullopt;
            }
            ref.args.push_back(std::move(*argument));
            if (match(TokenKind::Comma)) {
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
    if (match(TokenKind::Question)) {
        ref.nullable = true;
        ref.span = merge_spans(ref.span, tokens_[pos_ - 1].span);
    }
    return ref;
}

bool Parser::looks_like_lambda() const {
    if (peek().kind != TokenKind::LParen) {
        return false;
    }
    int depth = 0;
    for (std::size_t i = 0; ; ++i) {
        const Token& token = peek(i);
        if (token.kind == TokenKind::EndOfFile) {
            return false;
        }
        if (token.kind == TokenKind::LParen) {
            ++depth;
        } else if (token.kind == TokenKind::RParen) {
            --depth;
            if (depth == 0) {
                return peek(i + 1).kind == TokenKind::LBrace;
            }
        }
    }
}

bool Parser::parse_params(std::vector<Param>& out) {
    // Caller already consumed '('.
    if (match(TokenKind::RParen)) {
        return true;
    }
    while (true) {
        const Span start_span = peek().span;
        std::optional<TypeRef> type = parse_type_ref();
        if (!type) {
            return false;
        }
        const Token* name = expect_token(TokenKind::Identifier, "P001", "expected a parameter name");
        if (name == nullptr) {
            return false;
        }
        Param param;
        param.name = name->text;
        param.name_span = name->span;
        param.type = std::move(*type);
        param.span = merge_spans(start_span, name->span);
        out.push_back(std::move(param));

        if (match(TokenKind::RParen)) {
            return true;
        }
        if (!match(TokenKind::Comma)) {
            error_at(peek(), "P001",
                     "expected ',' or ')' after parameter, found " + describe_token(peek()));
            return false;
        }
    }
}

std::optional<TestDecl> Parser::parse_test() {
    const Token& kw = advance(); // contextual 'test'
    if (!at(TokenKind::StringLiteral)) {
        error_at(peek(), "P001",
                 "expected a test name string literal after 'test', found " +
                     describe_token(peek()));
        return std::nullopt;
    }
    const Token& name = advance();
    if (!name.pieces.empty()) {
        error_at(name, "P002", "test name must be a simple string literal without interpolation");
        if (at(TokenKind::LBrace)) {
            std::unique_ptr<BlockStmt> ignored = parse_block();
        }
        return std::nullopt;
    }
    if (name.text.empty()) {
        error_at(name, "P001", "test name cannot be empty");
        if (at(TokenKind::LBrace)) {
            std::unique_ptr<BlockStmt> ignored = parse_block();
        }
        return std::nullopt;
    }
    std::unique_ptr<BlockStmt> body = parse_block();
    if (!body) {
        return std::nullopt;
    }
    TestDecl test;
    test.name = name.text;
    test.name_span = name.span;
    test.span = merge_spans(kw.span, body->span);
    test.body = std::move(body);
    return test;
}

std::optional<FunctionDecl> Parser::parse_function() {
    const Span start_span = peek().span;
    std::optional<TypeRef> return_type = parse_type_ref();
    if (!return_type) {
        return std::nullopt;
    }
    const Token* name = expect_token(TokenKind::Identifier, "P001", "expected a function name");
    if (name == nullptr) {
        return std::nullopt;
    }

    FunctionDecl function;
    function.name = name->text;
    function.name_span = name->span;
    if (match(TokenKind::Less)) {
        if (at(TokenKind::Greater)) {
            error_at(peek(), "P004", "expected a type parameter name after '<'");
            return std::nullopt;
        }
        while (true) {
            const Token* param = expect_token(
                TokenKind::Identifier, "P004", "expected a type parameter name");
            if (param == nullptr) {
                return std::nullopt;
            }
            function.type_params.push_back(param->text);
            if (match(TokenKind::Comma)) {
                continue;
            }
            if (match(TokenKind::Greater)) {
                break;
            }
            error_at(peek(), "P001",
                     "expected ',' or '>' after type parameter, found " +
                         describe_token(peek()));
            return std::nullopt;
        }
    }
    if (!expect_token(TokenKind::LParen, "P001", "expected '(' after function name")) {
        return std::nullopt;
    }
    function.return_type = std::move(*return_type);

    if (!parse_params(function.params)) {
        return std::nullopt;
    }
    function.body = parse_block();
    if (!function.body) {
        return std::nullopt;
    }
    function.span = merge_spans(start_span, function.body->span);
    return function;
}

std::optional<ClassDecl> Parser::parse_class() {
    bool is_sealed = false;
    Span start_span = peek().span;
    if (match(TokenKind::KwSealed)) {
        is_sealed = true;
        if (!expect_token(TokenKind::KwClass, "P001", "expected 'class' after 'sealed'")) {
            return std::nullopt;
        }
    } else {
        start_span = advance().span; // 'class'
    }
    const Token* name = expect_token(TokenKind::Identifier, "P001", "expected a class name after 'class'");
    if (name == nullptr) {
        return std::nullopt;
    }
    ClassDecl klass;
    klass.name = name->text;
    klass.name_span = name->span;
    klass.is_sealed = is_sealed;
    klass.span = start_span;

    if (match(TokenKind::LParen)) {
        if (!at(TokenKind::RParen)) {
            while (true) {
                const Span param_start = peek().span;
                bool is_private = false;
                if (match(TokenKind::KwPublic)) {
                    // explicit public; fields are public by default
                } else if (match(TokenKind::KwPrivate)) {
                    is_private = true;
                }
                bool is_final = false;
                if (match(TokenKind::KwFinal)) {
                    is_final = true;
                }
                if (at(TokenKind::KwPublic) || at(TokenKind::KwPrivate) ||
                    at(TokenKind::KwFinal)) {
                    error_at(peek(), "P001",
                             "duplicate or misplaced modifier in constructor parameter");
                    return std::nullopt;
                }
                std::optional<TypeRef> type = parse_type_ref();
                if (!type) {
                    return std::nullopt;
                }
                const Token* pname =
                    expect_token(TokenKind::Identifier, "P001", "expected a constructor parameter name");
                if (pname == nullptr) {
                    return std::nullopt;
                }
                ClassCtorParam param;
                param.is_final = is_final;
                param.is_private = is_private;
                param.name = pname->text;
                param.name_span = pname->span;
                param.type = std::move(*type);
                param.span = merge_spans(param_start, pname->span);
                klass.ctor_params.push_back(std::move(param));

                if (match(TokenKind::RParen)) {
                    break;
                }
                if (!match(TokenKind::Comma)) {
                    error_at(peek(), "P001",
                             "expected ',' or ')' after constructor parameter, found " +
                                 describe_token(peek()));
                    return std::nullopt;
                }
            }
        } else {
            advance(); // ')'
        }
    }

    if (match(TokenKind::KwExtends)) {
        klass.has_parent = true;
        if (!parse_qualified_name(klass.parent_name, klass.parent_span,
                                  "expected a parent class name after 'extends'")) {
            return std::nullopt;
        }
        if (at(TokenKind::LParen)) {
            Span close_span;
            if (!parse_call_arguments(klass.parent_args, close_span)) {
                return std::nullopt;
            }
        }
    }

    if (match(TokenKind::KwImplements)) {
        while (true) {
            std::string interface_name;
            Span interface_span;
            if (!parse_qualified_name(interface_name, interface_span,
                                      "expected an interface name after 'implements'")) {
                return std::nullopt;
            }
            klass.interfaces.push_back(InterfaceRef{std::move(interface_name), interface_span});
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
    }

    if (at(TokenKind::Identifier) && peek().text == "permits") {
        advance(); // contextual 'permits'
        while (true) {
            std::string permit_name;
            Span permit_span;
            if (!parse_qualified_name(permit_name, permit_span,
                                      "expected a permitted type name after 'permits'")) {
                return std::nullopt;
            }
            klass.permits.push_back(InterfaceRef{std::move(permit_name), permit_span});
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
    }

    const Token* lbrace = expect_token(TokenKind::LBrace, "P001", "expected '{' to start the class body");
    if (lbrace == nullptr) {
        return std::nullopt;
    }

    while (!at(TokenKind::RBrace) && !at(TokenKind::EndOfFile)) {
        if (match(TokenKind::Semicolon)) {
            continue; // empty member
        }
        const Span decl_start = peek().span;
        bool member_private = false;
        if (match(TokenKind::KwPublic)) {
            // explicit public; members are public by default
        } else if (match(TokenKind::KwPrivate)) {
            member_private = true;
        }
        if (at(TokenKind::KwPublic) || at(TokenKind::KwPrivate)) {
            error_at(peek(), "P001", "duplicate visibility modifier on class member");
            synchronize_statement();
            continue;
        }
        if (at(TokenKind::KwFinal)) {
            const Span field_start = decl_start;
            advance(); // 'final'
            std::optional<TypeRef> type = parse_type_ref();
            if (!type) {
                synchronize_statement();
                continue;
            }
            const Token* fname = expect_token(TokenKind::Identifier, "P001", "expected a field name");
            if (fname == nullptr) {
                synchronize_statement();
                continue;
            }
            if (!expect_token(TokenKind::Equal, "P001",
                              "expected '=' and an initial value for the field")) {
                synchronize_statement();
                continue;
            }
            ExprPtr init = parse_expression();
            if (!init) {
                synchronize_statement();
                continue;
            }
            ClassFieldDecl field;
            field.span = merge_spans(field_start, init->span);
            field.is_final = true;
            field.is_private = member_private;
            field.name = fname->text;
            field.name_span = fname->span;
            field.type = std::move(*type);
            field.init = std::move(init);
            klass.fields.push_back(std::move(field));
            expect_semicolon();
            continue;
        }
        if (at(TokenKind::Identifier)) {
            const Span member_start = decl_start;
            std::optional<TypeRef> type = parse_type_ref();
            if (!type) {
                synchronize_statement();
                continue;
            }
            const Token* member_name =
                expect_token(TokenKind::Identifier, "P001", "expected a member name");
            if (member_name == nullptr) {
                synchronize_statement();
                continue;
            }
            if (at(TokenKind::LParen)) {
                advance(); // '('
                FunctionDecl method;
                method.name = member_name->text;
                method.name_span = member_name->span;
                method.is_private = member_private;
                method.return_type = std::move(*type);
                if (!parse_params(method.params)) {
                    synchronize_statement();
                    continue;
                }
                method.body = parse_block();
                if (!method.body) {
                    synchronize_statement();
                    continue;
                }
                method.span = merge_spans(member_start, method.body->span);
                klass.methods.push_back(std::move(method));
            } else if (match(TokenKind::Equal)) {
                ExprPtr init = parse_expression();
                if (!init) {
                    synchronize_statement();
                    continue;
                }
                ClassFieldDecl field;
                field.span = merge_spans(member_start, init->span);
                field.is_final = false;
                field.is_private = member_private;
                field.name = member_name->text;
                field.name_span = member_name->span;
                field.type = std::move(*type);
                field.init = std::move(init);
                klass.fields.push_back(std::move(field));
                expect_semicolon();
            } else {
                error_at(peek(), "P001",
                         "expected '(' for a method or '=' for a field after '" + member_name->text +
                             "', found " + describe_token(peek()));
                synchronize_statement();
            }
            continue;
        }
        if (is_future_reserved(peek().kind)) {
            const std::string word = reserved_word(peek().kind);
            error_at(peek(), "P007",
                     "'" + word + "' is reserved for a future version of Vela and is not supported yet");
            synchronize_statement();
            continue;
        }
        error_at(peek(), "P001",
                 "expected a field or method declaration in class '" + klass.name + "', found " +
                     describe_token(peek()));
        synchronize_statement();
    }

    if (at(TokenKind::RBrace)) {
        const Token& rbrace = advance();
        klass.span = merge_spans(start_span, rbrace.span);
    } else {
        error_at(peek(), "P003", "expected '}' to close class '" + klass.name + "'");
        const Token& last = tokens_[pos_ > 0 ? pos_ - 1 : 0];
        klass.span = merge_spans(start_span, last.span);
    }
    return klass;
}

std::optional<InterfaceDecl> Parser::parse_interface() {
    bool is_sealed = false;
    Span start_span = peek().span;
    if (match(TokenKind::KwSealed)) {
        is_sealed = true;
        if (!expect_token(TokenKind::KwInterface, "P001", "expected 'interface' after 'sealed'")) {
            return std::nullopt;
        }
    } else {
        start_span = advance().span; // 'interface'
    }
    const Token* name =
        expect_token(TokenKind::Identifier, "P001", "expected an interface name after 'interface'");
    if (name == nullptr) {
        return std::nullopt;
    }
    InterfaceDecl decl;
    decl.name = name->text;
    decl.name_span = name->span;
    decl.is_sealed = is_sealed;
    decl.span = start_span;

    if (match(TokenKind::KwExtends)) {
        while (true) {
            std::string parent_name;
            Span parent_span;
            if (!parse_qualified_name(parent_name, parent_span,
                                      "expected a parent interface name after 'extends'")) {
                return std::nullopt;
            }
            decl.parents.push_back(InterfaceRef{std::move(parent_name), parent_span});
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
    }

    if (at(TokenKind::Identifier) && peek().text == "permits") {
        advance(); // contextual 'permits'
        while (true) {
            std::string permit_name;
            Span permit_span;
            if (!parse_qualified_name(permit_name, permit_span,
                                      "expected a permitted type name after 'permits'")) {
                return std::nullopt;
            }
            decl.permits.push_back(InterfaceRef{std::move(permit_name), permit_span});
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
    }

    if (!expect_token(TokenKind::LBrace, "P001", "expected '{' to start the interface body")) {
        return std::nullopt;
    }
    while (!at(TokenKind::RBrace) && !at(TokenKind::EndOfFile)) {
        if (match(TokenKind::Semicolon)) {
            continue;
        }
        const Span method_span_start = peek().span;
        bool method_private = false;
        if (match(TokenKind::KwPublic)) {
            // explicit public; interface methods are public by default
        } else if (match(TokenKind::KwPrivate)) {
            method_private = true;
        }
        if (at(TokenKind::KwPublic) || at(TokenKind::KwPrivate)) {
            error_at(peek(), "P001", "duplicate visibility modifier on interface method");
            synchronize_statement();
            continue;
        }
        if (at(TokenKind::Identifier)) {
            const Span method_start = method_span_start;
            std::optional<TypeRef> return_type = parse_type_ref();
            if (!return_type) {
                synchronize_statement();
                continue;
            }
            const Token* method_name =
                expect_token(TokenKind::Identifier, "P001", "expected a method name");
            if (method_name == nullptr) {
                synchronize_statement();
                continue;
            }
            if (!expect_token(TokenKind::LParen, "P001", "expected '(' after method name")) {
                synchronize_statement();
                continue;
            }
            InterfaceMethodDecl method;
            method.name = method_name->text;
            method.name_span = method_name->span;
            method.is_private = method_private;
            method.return_type = std::move(*return_type);
            if (!parse_params(method.params)) {
                synchronize_statement();
                continue;
            }
            Span end_span;
            if (at(TokenKind::LBrace)) {
                method.body = parse_block();
                if (!method.body) {
                    synchronize_statement();
                    continue;
                }
                end_span = method.body->span;
            } else {
                expect_semicolon();
                end_span = tokens_[pos_ > 0 ? pos_ - 1 : 0].span;
            }
            method.span = merge_spans(method_start, end_span);
            decl.methods.push_back(std::move(method));
            continue;
        }
        if (is_future_reserved(peek().kind)) {
            const std::string word = reserved_word(peek().kind);
            error_at(peek(), "P007",
                     "'" + word + "' is reserved for a future version of Vela and is not supported yet");
            synchronize_statement();
            continue;
        }
        error_at(peek(), "P001",
                 "expected a method declaration in interface '" + decl.name + "', found " +
                     describe_token(peek()));
        synchronize_statement();
    }

    if (at(TokenKind::RBrace)) {
        const Token& rbrace = advance();
        decl.span = merge_spans(start_span, rbrace.span);
    } else {
        error_at(peek(), "P003", "expected '}' to close interface '" + decl.name + "'");
        const Token& last = tokens_[pos_ > 0 ? pos_ - 1 : 0];
        decl.span = merge_spans(start_span, last.span);
    }
    return decl;
}

std::optional<RecordDecl> Parser::parse_record() {
    const Token& kw = advance(); // 'record'
    const Token* name =
        expect_token(TokenKind::Identifier, "P001", "expected a record name after 'record'");
    if (name == nullptr) {
        return std::nullopt;
    }
    RecordDecl decl;
    decl.name = name->text;
    decl.name_span = name->span;
    decl.span = kw.span;

    if (!expect_token(TokenKind::LParen, "P001", "expected '(' after the record name")) {
        return std::nullopt;
    }
    if (!at(TokenKind::RParen)) {
        while (true) {
            const Span component_start = peek().span;
            std::optional<TypeRef> type = parse_type_ref();
            if (!type) {
                return std::nullopt;
            }
            const Token* component_name =
                expect_token(TokenKind::Identifier, "P001", "expected a component name");
            if (component_name == nullptr) {
                return std::nullopt;
            }
            RecordComponent component;
            component.name = component_name->text;
            component.name_span = component_name->span;
            component.type = std::move(*type);
            component.span = merge_spans(component_start, component_name->span);
            decl.components.push_back(std::move(component));
            if (match(TokenKind::Comma)) {
                if (at(TokenKind::RParen)) {
                    break; // trailing comma
                }
                continue;
            }
            break;
        }
    }
    if (!expect_token(TokenKind::RParen, "P001", "expected ')' after record components")) {
        return std::nullopt;
    }
    const Token* semi = expect_token(TokenKind::Semicolon, "P006",
                                     "expected ';' after record declaration");
    if (semi == nullptr) {
        return std::nullopt;
    }
    decl.span = merge_spans(kw.span, semi->span);
    decl.span.end = semi->span.end;
    return decl;
}

std::optional<EnumDecl> Parser::parse_enum() {
    const Token& kw = advance(); // 'enum'
    const Token* name = expect_token(TokenKind::Identifier, "P001", "expected an enum name after 'enum'");
    if (name == nullptr) {
        return std::nullopt;
    }
    EnumDecl decl;
    decl.name = name->text;
    decl.name_span = name->span;
    decl.span = kw.span;

    if (!expect_token(TokenKind::LBrace, "P001", "expected '{' to start the enum body")) {
        return std::nullopt;
    }
    while (!at(TokenKind::RBrace) && !at(TokenKind::EndOfFile)) {
        if (match(TokenKind::Semicolon)) {
            continue; // tolerate Java-style separator/terminator
        }
        const Token* value_name =
            expect_token(TokenKind::Identifier, "P001", "expected an enum value name");
        if (value_name == nullptr) {
            synchronize_statement();
            continue;
        }
        decl.values.push_back(EnumValueDecl{value_name->text, value_name->span, value_name->span});
        if (match(TokenKind::Comma) || match(TokenKind::Semicolon)) {
            continue;
        }
        break;
    }
    if (at(TokenKind::RBrace)) {
        const Token& rbrace = advance();
        decl.span = merge_spans(kw.span, rbrace.span);
    } else {
        error_at(peek(), "P003", "expected '}' to close enum '" + decl.name + "'");
        const Token& last = tokens_[pos_ > 0 ? pos_ - 1 : 0];
        decl.span = merge_spans(kw.span, last.span);
    }
    return decl;
}

std::unique_ptr<BlockStmt> Parser::parse_block() {
    const Token* lbrace = expect_token(TokenKind::LBrace, "P001", "expected '{'");
    if (lbrace == nullptr) {
        return nullptr;
    }
    auto block = std::make_unique<BlockStmt>(lbrace->span);

    while (!at(TokenKind::RBrace) && !at(TokenKind::EndOfFile)) {
        if (match(TokenKind::Semicolon)) {
            continue; // empty statement
        }
        const std::size_t before = pos_;
        StmtPtr statement = parse_statement();
        if (statement) {
            block->statements.push_back(std::move(statement));
        } else {
            synchronize_statement();
        }
        if (pos_ == before && !at(TokenKind::RBrace) && !at(TokenKind::EndOfFile)) {
            advance();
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
    if (at(TokenKind::KwFinal)) {
        return parse_var_decl(true);
    }
    if (at(TokenKind::Identifier) && looks_like_var_decl()) {
        return parse_var_decl(false);
    }
    if (at(TokenKind::KwIf)) {
        return parse_if();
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
        expect_semicolon();
        return std::make_unique<BreakStmt>(span);
    }
    if (at(TokenKind::KwContinue)) {
        const Token& kw = advance();
        Span span = kw.span;
        expect_semicolon();
        return std::make_unique<ContinueStmt>(span);
    }
    if (at(TokenKind::LBrace)) {
        return parse_block_statement();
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
            expect_semicolon();
            return statement;
        }
        if (expr->kind == ExprKind::Index) {
            auto& index_expr = static_cast<IndexExpr&>(*expr);
            Span span = merge_spans(index_expr.span, value->span);
            auto statement = std::make_unique<IndexAssignStmt>(
                span, std::move(index_expr.target), std::move(index_expr.index), std::move(value));
            expect_semicolon();
            return statement;
        }
        if (expr->kind == ExprKind::Member) {
            auto& member = static_cast<MemberExpr&>(*expr);
            Span span = merge_spans(member.span, value->span);
            std::string member_name = member.name;
            Span member_span = member.name_span;
            auto statement = std::make_unique<MemberAssignStmt>(
                span, std::move(member.receiver), std::move(member_name), member_span, std::move(value));
            expect_semicolon();
            return statement;
        }
        // Invalid target: report it, keep parsing the value for diagnostics,
        // and preserve statement synchronization for recovery.
        diagnostics_.error(
            "P009", expr->span,
            "invalid assignment target; only variables, list elements, and fields can be assigned");
        Span span = merge_spans(expr->span, value->span);
        auto statement = std::make_unique<ExprStmt>(span, std::move(value));
        expect_semicolon();
        return statement;
    }

    Span span = expr->span;
    auto statement = std::make_unique<ExprStmt>(span, std::move(expr));
    expect_semicolon();
    return statement;
}

StmtPtr Parser::parse_var_decl(bool is_final) {
    const Span start_span = peek().span;
    if (is_final) {
        advance(); // 'final'
    }
    std::optional<TypeRef> type = parse_type_ref();
    if (!type) {
        return nullptr;
    }
    const Token* name = expect_token(TokenKind::Identifier, "P001", "expected a variable name");
    if (name == nullptr) {
        return nullptr;
    }
    auto statement = std::make_unique<VarDeclStmt>(start_span, is_final, name->text, name->span);
    statement->type = std::move(*type);

    if (!expect_token(TokenKind::Equal, "P001",
                      "expected '=' and an initial value for the variable")) {
        return nullptr;
    }
    ExprPtr init = parse_expression();
    if (!init) {
        return nullptr;
    }
    statement->span = merge_spans(start_span, init->span);
    statement->init = std::move(init);
    expect_semicolon();
    return statement;
}

StmtPtr Parser::parse_if() {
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
    if (match(TokenKind::KwElse)) {
        if (at(TokenKind::KwIf)) {
            StmtPtr nested = parse_if();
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

    return std::make_unique<IfStmt>(merge_spans(kw.span, end_span), std::move(cond),
                                    std::move(then_block), std::move(else_branch));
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
    return std::make_unique<WhileStmt>(merge_spans(kw.span, body->span), std::move(cond),
                                       std::move(body));
}

StmtPtr Parser::parse_for() {
    const Token& kw = advance(); // 'for'
    if (!expect_token(TokenKind::LParen, "P001", "expected '(' after 'for'")) {
        return nullptr;
    }
    std::optional<TypeRef> var_type = parse_type_ref();
    if (!var_type) {
        return nullptr;
    }
    const Token* name = expect_token(TokenKind::Identifier, "P001", "expected a loop variable name");
    if (name == nullptr) {
        return nullptr;
    }
    if (!expect_token(TokenKind::KwIn, "P001", "expected 'in' after the loop variable")) {
        return nullptr;
    }
    ExprPtr first = parse_expression();
    if (!first) {
        return nullptr;
    }
    auto statement = std::make_unique<ForStmt>(kw.span);
    statement->var_type = std::move(*var_type);
    statement->name = name->text;
    statement->name_span = name->span;

    if (match(TokenKind::DotDot)) {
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
    return statement;
}

StmtPtr Parser::parse_return() {
    const Token& kw = advance(); // 'return'
    ExprPtr value;
    if (!at(TokenKind::Semicolon)) {
        value = parse_expression();
        if (!value) {
            return nullptr;
        }
    }
    Span end_span = value ? value->span : kw.span;
    auto statement = std::make_unique<ReturnStmt>(merge_spans(kw.span, end_span), std::move(value));
    expect_semicolon();
    return statement;
}

StmtPtr Parser::parse_block_statement() {
    return parse_block();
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
    ExprPtr lhs = parse_type_test();
    if (!lhs) {
        return nullptr;
    }
    while (at(TokenKind::Less) || at(TokenKind::LessEqual) || at(TokenKind::Greater) ||
           at(TokenKind::GreaterEqual)) {
        const TokenKind op_kind = advance().kind;
        ExprPtr rhs = parse_type_test();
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

ExprPtr Parser::parse_type_test() {
    ExprPtr expr = parse_term();
    if (!expr) {
        return nullptr;
    }
    while (at(TokenKind::KwIs) || at(TokenKind::KwAs)) {
        const TokenKind op_kind = advance().kind;
        std::optional<TypeRef> type = parse_type_ref();
        if (!type) {
            return nullptr;
        }
        const Span span = merge_spans(expr->span, type->span);
        if (op_kind == TokenKind::KwIs) {
            expr = std::make_unique<IsExpr>(span, std::move(expr), std::move(*type));
        } else {
            expr = std::make_unique<AsExpr>(span, std::move(expr), std::move(*type));
        }
    }
    return expr;
}

ExprPtr Parser::parse_term() {
    ExprPtr lhs = parse_factor();
    if (!lhs) {
        return nullptr;
    }
    while (at(TokenKind::Plus) || at(TokenKind::Minus)) {
        const TokenKind op_kind = advance().kind;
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
        if (at(TokenKind::LParen)) {
            std::vector<ExprPtr> args;
            Span close_span;
            if (!parse_call_arguments(args, close_span)) {
                return nullptr;
            }
            Span span = merge_spans(expr->span, close_span);
            expr = std::make_unique<CallValueExpr>(span, std::move(expr), std::move(args));
            continue;
        }
        if (match(TokenKind::Bang)) {
            const Span span = merge_spans(expr->span, tokens_[pos_ - 1].span);
            expr = std::make_unique<NonNullExpr>(span, std::move(expr));
            continue;
        }
        if (match(TokenKind::Question)) {
            const Span span = merge_spans(expr->span, tokens_[pos_ - 1].span);
            expr = std::make_unique<TryExpr>(span, std::move(expr));
            continue;
        }
        if (match(TokenKind::LBracket)) {
            ExprPtr index = parse_expression();
            if (!index) {
                return nullptr;
            }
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
    const Token* open = expect_token(TokenKind::LParen, "P001", "expected '(' before the argument list");
    if (open == nullptr) {
        return false;
    }
    (void)open;
    if (!at(TokenKind::RParen)) {
        while (true) {
            ExprPtr arg = parse_expression();
            if (!arg) {
                return false;
            }
            args.push_back(std::move(arg));
            if (match(TokenKind::Comma)) {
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
        case TokenKind::KwNull:
            advance();
            return std::make_unique<NullLitExpr>(token.span);
        case TokenKind::Identifier:
            if (peek(1).kind == TokenKind::LParen) {
                return parse_call();
            }
            advance();
            return std::make_unique<NameExpr>(token.span, token.text);
        case TokenKind::LParen: {
            if (looks_like_lambda()) {
                return parse_lambda();
            }
            advance();
            ExprPtr expr = parse_expression();
            if (!expr) {
                return nullptr;
            }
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
        case TokenKind::KwMatch:
            return parse_match();
        default:
            error_at(token, "P002", "expected an expression, found " + describe_token(token));
            return nullptr;
    }
}

ExprPtr Parser::parse_lambda() {
    const Token& open = advance(); // '('
    auto lambda = std::make_unique<LambdaExpr>(open.span);
    if (!at(TokenKind::RParen)) {
        while (true) {
            const Span start_span = peek().span;
            std::optional<TypeRef> type = parse_type_ref();
            if (!type) {
                return nullptr;
            }
            const Token* name = expect_token(TokenKind::Identifier, "P001",
                                             "expected a parameter name in the lambda");
            if (name == nullptr) {
                return nullptr;
            }
            LambdaParam param;
            param.name = name->text;
            param.name_span = name->span;
            param.type = std::move(*type);
            param.span = merge_spans(start_span, name->span);
            lambda->params.push_back(std::move(param));
            if (match(TokenKind::RParen)) {
                break;
            }
            if (!match(TokenKind::Comma)) {
                error_at(peek(), "P001",
                         "expected ',' or ')' after lambda parameter, found " +
                             describe_token(peek()));
                return nullptr;
            }
        }
    } else {
        advance(); // ')'
    }
    lambda->body = parse_block();
    if (!lambda->body) {
        return nullptr;
    }
    lambda->span = merge_spans(open.span, lambda->body->span);
    return lambda;
}

ExprPtr Parser::parse_list_literal() {
    const Token& open = advance(); // '['
    auto list = std::make_unique<ListLitExpr>(open.span);
    if (!at(TokenKind::RBracket)) {
        while (true) {
            ExprPtr element = parse_expression();
            if (!element) {
                return nullptr;
            }
            list->elements.push_back(std::move(element));
            if (match(TokenKind::Comma)) {
                if (at(TokenKind::RBracket)) {
                    break; // trailing comma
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

std::optional<Pattern> Parser::parse_pattern() {
    const Token& token = peek();
    if (token.kind == TokenKind::Identifier) {
        if ((token.text == "Ok" || token.text == "Err") &&
            peek(1).kind == TokenKind::LParen) {
            const bool is_ok = token.text == "Ok";
            advance(); // Ok / Err
            advance(); // '('
            if (!at(TokenKind::Identifier)) {
                error_at(peek(), "P002",
                         "expected a binding name or '_' in '" + token.text + "(...)' pattern");
                return std::nullopt;
            }
            const Token& binding = advance();
            const Token* close = expect_token(
                TokenKind::RParen, "P001",
                "expected ')' after the '" + token.text + "' pattern binding");
            if (close == nullptr) {
                return std::nullopt;
            }
            Pattern pattern;
            pattern.kind = is_ok ? PatternKind::ResultOk : PatternKind::ResultErr;
            pattern.span = merge_spans(token.span, close->span);
            pattern.binding_name = binding.text;
            return pattern;
        }
        if (token.text == "_") {
            advance();
            Pattern pattern;
            pattern.kind = PatternKind::Wildcard;
            pattern.span = token.span;
            return pattern;
        }
        // Scan a dotted qualified name: IDENT { "." IDENT }.
        std::size_t scan = 1;
        while (peek(scan).kind == TokenKind::Dot && peek(scan + 1).kind == TokenKind::Identifier) {
            scan += 2;
        }
        const Token& after = peek(scan);
        if (after.kind == TokenKind::FatArrow || after.kind == TokenKind::KwIf) {
            if (scan == 1) {
                advance();
                Pattern pattern;
                pattern.kind = PatternKind::Binding;
                pattern.span = token.span;
                pattern.binding_name = token.text;
                return pattern;
            }
            // Enum value pattern: qualified enum name followed by value name.
            std::string enum_name = token.text;
            Span end_span = token.span;
            const std::size_t segments = (scan + 1) / 2;
            for (std::size_t segment = 1; segment < segments; ++segment) {
                const Token& part = peek(segment * 2);
                if (segment + 1 < segments) {
                    enum_name += ".";
                }
                if (segment + 1 == segments) {
                    end_span = part.span; // value token span
                }
                if (segment + 1 < segments) {
                    enum_name += part.text;
                } else {
                    Pattern pattern;
                    pattern.kind = PatternKind::EnumValue;
                    pattern.span = merge_spans(token.span, part.span);
                    pattern.enum_name = std::move(enum_name);
                    pattern.value_name = part.text;
                    for (std::size_t i = 0; i < scan; ++i) {
                        advance();
                    }
                    return pattern;
                }
            }
            (void)end_span;
        }
        if (after.kind == TokenKind::Identifier) {
            std::string type_name = token.text;
            for (std::size_t part = 1; part <= scan / 2; ++part) {
                type_name += ".";
                type_name += peek(part * 2).text;
            }
            const Token& binding = peek(scan);
            Pattern pattern;
            pattern.kind = PatternKind::Type;
            pattern.type_name = std::move(type_name);
            pattern.binding_name = binding.text;
            pattern.span = merge_spans(token.span, binding.span);
            for (std::size_t i = 0; i < scan + 1; ++i) {
                advance();
            }
            return pattern;
        }
        error_at(token, "P002",
                 "expected a pattern (literal, Enum.Value, Type name, binding, or '_')");
        return std::nullopt;
    }
    if (token.kind == TokenKind::IntLiteral) {
        advance();
        Pattern pattern;
        pattern.kind = PatternKind::IntLit;
        pattern.span = token.span;
        pattern.int_value = token.int_value;
        return pattern;
    }
    if (token.kind == TokenKind::Minus && peek(1).kind == TokenKind::IntLiteral) {
        advance();
        const Token& number = advance();
        Pattern pattern;
        pattern.kind = PatternKind::IntLit;
        pattern.span = merge_spans(token.span, number.span);
        pattern.int_value = -number.int_value;
        return pattern;
    }
    if (token.kind == TokenKind::KwTrue || token.kind == TokenKind::KwFalse) {
        advance();
        Pattern pattern;
        pattern.kind = PatternKind::BoolLit;
        pattern.span = token.span;
        pattern.bool_value = token.kind == TokenKind::KwTrue;
        return pattern;
    }
    if (token.kind == TokenKind::StringLiteral) {
        advance();
        Pattern pattern;
        pattern.kind = PatternKind::StringLit;
        pattern.span = token.span;
        pattern.string_value = token.text;
        return pattern;
    }
    error_at(token, "P002", "expected a pattern, found " + describe_token(token));
    return std::nullopt;
}

ExprPtr Parser::parse_match() {
    const Token& kw = advance(); // 'match'
    if (!expect_token(TokenKind::LParen, "P001", "expected '(' after 'match'")) {
        return nullptr;
    }
    ExprPtr scrutinee = parse_expression();
    if (!scrutinee) {
        return nullptr;
    }
    if (!expect_token(TokenKind::RParen, "P001", "expected ')' after the match value")) {
        return nullptr;
    }
    if (!expect_token(TokenKind::LBrace, "P001", "expected '{' to start the match arms")) {
        return nullptr;
    }
    auto node = std::make_unique<MatchExpr>(kw.span);
    node->scrutinee = std::move(scrutinee);
    while (!at(TokenKind::RBrace) && !at(TokenKind::EndOfFile)) {
        if (match(TokenKind::Semicolon)) {
            continue;
        }
        std::optional<Pattern> pattern = parse_pattern();
        if (!pattern) {
            return nullptr;
        }
        ExprPtr guard;
        if (match(TokenKind::KwIf)) {
            guard = parse_expression();
            if (!guard) {
                return nullptr;
            }
        }
        if (!expect_token(TokenKind::FatArrow, "P001", "expected '=>' after the match pattern")) {
            return nullptr;
        }
        ExprPtr value = parse_expression();
        if (!value) {
            return nullptr;
        }
        MatchArm arm;
        arm.span = merge_spans(pattern->span, value->span);
        arm.pattern = std::move(*pattern);
        arm.guard = std::move(guard);
        arm.value = std::move(value);
        node->arms.push_back(std::move(arm));
        if (match(TokenKind::Comma)) {
            if (at(TokenKind::RBrace)) {
                break;
            }
            continue;
        }
        break;
    }
    const Token* close =
        expect_token(TokenKind::RBrace, "P001", "expected '}' to close the match expression");
    if (close == nullptr) {
        return nullptr;
    }
    node->span = merge_spans(kw.span, close->span);
    return node;
}

ExprPtr Parser::parse_embedded_expression() {
    ExprPtr expression = parse_expression();
    if (!expression) {
        return nullptr;
    }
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
