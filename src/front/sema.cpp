#include "front/sema.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>

namespace vela {

namespace {

std::size_t edit_distance(std::string_view a, std::string_view b) {
    const std::size_t n = a.size();
    const std::size_t m = b.size();
    std::vector<std::size_t> previous(m + 1);
    std::vector<std::size_t> current(m + 1);
    for (std::size_t j = 0; j <= m; ++j) {
        previous[j] = j;
    }
    for (std::size_t i = 1; i <= n; ++i) {
        current[0] = i;
        for (std::size_t j = 1; j <= m; ++j) {
            const std::size_t cost = a[i - 1] == b[j - 1] ? 0 : 1;
            current[j] = std::min({previous[j] + 1, current[j - 1] + 1, previous[j - 1] + cost});
        }
        std::swap(previous, current);
    }
    return previous[m];
}

std::string suggest(std::string_view target, const std::vector<std::string>& candidates) {
    if (target.empty()) {
        return {};
    }
    const std::size_t max_distance = target.size() <= 4 ? 1 : 2;
    std::string best;
    std::size_t best_distance = max_distance + 1;
    for (const std::string& candidate : candidates) {
        const std::size_t distance = edit_distance(target, candidate);
        if (distance < best_distance || (distance == best_distance && !best.empty() && candidate < best)) {
            best_distance = distance;
            best = candidate;
        }
    }
    return best_distance <= max_distance ? best : std::string{};
}

std::optional<BuiltinKind> builtin_kind(std::string_view name) {
    if (name == "print") {
        return BuiltinKind::Print;
    }
    if (name == "println") {
        return BuiltinKind::Println;
    }
    if (name == "toString") {
        return BuiltinKind::ToString;
    }
    return std::nullopt;
}

std::string plural_arguments(std::size_t count) {
    return std::to_string(count) + (count == 1 ? " argument" : " arguments");
}

} // namespace

TypeChecker::TypeChecker(const SourceManager& sources, DiagnosticBag& diagnostics)
    : sources_(sources), diagnostics_(diagnostics) {}

std::optional<HirProgram> TypeChecker::check(const Program& program, bool require_main) {
    functions_.clear();
    function_index_.clear();
    main_index_ = -1;

    for (const FunctionDecl& decl : program.functions) {
        register_function(decl);
    }
    check_program_main(require_main);

    HirProgram hir;
    hir.functions.reserve(program.functions.size());
    for (std::size_t i = 0; i < program.functions.size(); ++i) {
        // Functions were registered in the same order, so indices line up.
        hir.functions.push_back(check_function(program.functions[i], static_cast<int>(i)));
    }
    hir.main_index = main_index_;

    if (diagnostics_.has_errors()) {
        return std::nullopt;
    }
    return hir;
}

void TypeChecker::register_function(const FunctionDecl& decl) {
    FunctionInfo info;
    info.name = decl.name;
    info.index = static_cast<int>(functions_.size());
    info.name_span = decl.name_span;
    info.span = decl.span;

    if (builtin_kind(decl.name)) {
        diagnostics_.error("T009", decl.name_span,
                           "function name '" + decl.name + "' is reserved for a builtin");
    } else {
        const auto existing = function_index_.find(decl.name);
        if (existing != function_index_.end()) {
            Diagnostic& diagnostic = diagnostics_.error(
                "T009", decl.name_span, "duplicate function '" + decl.name + "'");
            const FunctionInfo& previous = functions_[static_cast<std::size_t>(existing->second)];
            const LineCol where = sources_.has(previous.name_span.file)
                                      ? sources_.get(previous.name_span.file).line_col(previous.name_span.begin)
                                      : LineCol{};
            diagnostic.notes.push_back("previous definition of '" + decl.name + "' was at line " +
                                       std::to_string(where.line));
        } else {
            function_index_.emplace(decl.name, info.index);
            if (decl.name == "main") {
                main_index_ = info.index;
            }
        }
    }

    if (decl.return_type) {
        std::optional<Type> return_type = resolve_type(*decl.return_type, true);
        info.return_type = return_type.value_or(Type::error());
    } else {
        info.return_type = Type::unit();
    }

    for (const Param& param : decl.params) {
        std::optional<Type> param_type = resolve_type(param.type, false);
        info.param_types.push_back(param_type.value_or(Type::error()));
    }

    functions_.push_back(std::move(info));
}

void TypeChecker::check_program_main(bool require_main) {
    if (!require_main) {
        return;
    }
    if (main_index_ < 0) {
        diagnostics_.error("T010", Span{}, "program must define 'fun main()'");
        return;
    }
    const FunctionInfo& main = functions_[static_cast<std::size_t>(main_index_)];
    const bool bad_params = !main.param_types.empty();
    const bool bad_return = main.return_type.is_valid() && !main.return_type.is_unit();
    if (bad_params || bad_return) {
        diagnostics_.error("T010", main.name_span,
                           "main must be declared as 'fun main()' with no parameters and no return type");
    }
}

HirFunction TypeChecker::check_function(const FunctionDecl& decl, int function_index) {
    scopes_.clear();
    locals_.clear();
    next_slot_ = 0;

    const FunctionInfo& info = functions_[static_cast<std::size_t>(function_index)];
    current_return_type_ = info.return_type;

    push_scope();

    HirFunction function;
    function.name = decl.name;
    function.name_span = decl.name_span;
    function.span = decl.span;
    function.return_type = info.return_type;

    for (std::size_t i = 0; i < decl.params.size(); ++i) {
        const Param& param = decl.params[i];
        const Type type = info.param_types[i];
        (void)declare_local(param.name, type, false, param.name_span);
        function.params.push_back(HirParam{param.name, type, param.span});
    }

    bool always_returns = false;
    if (decl.body) {
        always_returns = check_statements(decl.body->statements, function.body);
    }

    if (info.return_type.is_valid() && !info.return_type.is_unit() && !always_returns) {
        diagnostics_.error("T008", info.name_span,
                           "function '" + info.name + "' must return a value of type " +
                               info.return_type.name() + " on all paths");
    }

    function.local_count = next_slot_;
    function.locals = std::move(locals_);
    pop_scope();
    return function;
}

std::optional<Type> TypeChecker::resolve_type(const TypeRef& ref, bool allow_void) {
    if (ref.name == "Int") {
        return Type::int_type();
    }
    if (ref.name == "Bool") {
        return Type::bool_type();
    }
    if (ref.name == "String") {
        return Type::string_type();
    }
    if (ref.name == "Void") {
        if (allow_void) {
            return Type::unit();
        }
        diagnostics_.error("T013", ref.span, "type Void is only allowed as a function return type");
        return std::nullopt;
    }
    const std::string suggestion = suggest(ref.name, {"Int", "Bool", "String", "Void"});
    std::string message = "unknown type '" + ref.name + "'";
    if (!suggestion.empty()) {
        message += "; did you mean '" + suggestion + "'?";
    }
    diagnostics_.error("T003", ref.span, std::move(message));
    return std::nullopt;
}

int TypeChecker::declare_local(const std::string& name, Type type, bool is_mutable, Span span) {
    const int slot = next_slot_++;
    locals_.push_back(LocalInfo{name, type, is_mutable, span});

    auto& scope = scopes_.back();
    const auto existing = scope.find(name);
    if (existing != scope.end()) {
        Diagnostic& diagnostic =
            diagnostics_.error("T009", span, "duplicate declaration of '" + name + "' in the same scope");
        const LineCol where = sources_.has(existing->second.span.file)
                                  ? sources_.get(existing->second.span.file)
                                        .line_col(existing->second.span.begin)
                                  : LineCol{};
        diagnostic.notes.push_back("previous declaration was at line " + std::to_string(where.line));
    }
    scope[name] = LocalVar{slot, type, is_mutable, name, span};
    return slot;
}

const TypeChecker::LocalVar* TypeChecker::lookup_local(const std::string& name) const {
    for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
        const auto found = scope->find(name);
        if (found != scope->end()) {
            return &found->second;
        }
    }
    return nullptr;
}

void TypeChecker::push_scope() {
    scopes_.emplace_back();
}

void TypeChecker::pop_scope() {
    if (!scopes_.empty()) {
        scopes_.pop_back();
    }
}

std::vector<std::string> TypeChecker::visible_local_names() const {
    std::vector<std::string> names;
    for (const auto& scope : scopes_) {
        for (const auto& entry : scope) {
            names.push_back(entry.first);
        }
    }
    return names;
}

std::vector<std::string> TypeChecker::function_names() const {
    std::vector<std::string> names;
    names.reserve(function_index_.size());
    for (const auto& entry : function_index_) {
        names.push_back(entry.first);
    }
    return names;
}

bool TypeChecker::check_statements(const std::vector<StmtPtr>& statements,
                                   std::vector<HirStmtPtr>& out) {
    bool always_returns = false;
    for (const StmtPtr& statement : statements) {
        if (check_stmt(*statement, out)) {
            always_returns = true;
        }
    }
    return always_returns;
}

bool TypeChecker::check_block_into(const BlockStmt& block, std::vector<HirStmtPtr>& out) {
    push_scope();
    const bool result = check_statements(block.statements, out);
    pop_scope();
    return result;
}

bool TypeChecker::check_stmt(const Stmt& stmt, std::vector<HirStmtPtr>& out) {
    switch (stmt.kind) {
        case StmtKind::Block: {
            const auto& block = static_cast<const BlockStmt&>(stmt);
            return check_block_into(block, out);
        }
        case StmtKind::VarDecl: {
            const auto& decl = static_cast<const VarDeclStmt&>(stmt);
            HirExprPtr init = check_expr(*decl.init);

            Type declared = Type::error();
            if (decl.type) {
                std::optional<Type> annotated = resolve_type(*decl.type, false);
                if (annotated) {
                    declared = *annotated;
                    if (init->type.is_valid() && !init->type.is_error() && init->type != declared) {
                        diagnostics_.error("T001", decl.init->span,
                                           "type mismatch: expected " + std::string(declared.name()) +
                                               ", found " + std::string(init->type.name()));
                    }
                }
            } else if (init->type.is_valid() && !init->type.is_error()) {
                if (init->type.is_unit()) {
                    diagnostics_.error("T011", decl.init->span,
                                       "cannot bind a Void value to a variable; '" + decl.name +
                                           "' needs a value");
                    declared = Type::error();
                } else {
                    declared = init->type;
                }
            }

            const int slot = declare_local(decl.name, declared, decl.is_var, decl.name_span);
            out.push_back(std::make_unique<HirVarDecl>(decl.span, slot, decl.name, declared,
                                                       std::move(init)));
            return false;
        }
        case StmtKind::Assign: {
            const auto& assign = static_cast<const AssignStmt&>(stmt);
            HirExprPtr value = check_expr(*assign.value);
            const LocalVar* var = lookup_local(assign.name);
            int slot = -1;
            if (var == nullptr) {
                std::string message = "undefined variable '" + assign.name + "'";
                const auto found_function = function_index_.find(assign.name);
                if (found_function != function_index_.end()) {
                    message += "; '" + assign.name + "' is a function, not a variable";
                } else {
                    const std::string candidate = suggest(assign.name, visible_local_names());
                    if (!candidate.empty()) {
                        message += "; did you mean '" + candidate + "'?";
                    }
                }
                diagnostics_.error("T002", assign.name_span, std::move(message));
            } else {
                slot = var->slot;
                if (!var->is_mutable) {
                    Diagnostic& diagnostic = diagnostics_.error(
                        "T006", assign.name_span,
                        "cannot assign to immutable variable '" + assign.name + "'");
                    diagnostic.notes.push_back(
                        "variables declared with 'val' and function parameters cannot be reassigned; "
                        "declare it with 'var' instead");
                }
                if (value->type.is_valid() && !value->type.is_error() && var->type.is_valid() &&
                    !var->type.is_error() && value->type != var->type) {
                    diagnostics_.error("T001", assign.value->span,
                                       "type mismatch in assignment: expected " +
                                           std::string(var->type.name()) + ", found " +
                                           std::string(value->type.name()));
                }
            }
            out.push_back(std::make_unique<HirAssign>(assign.span, slot, assign.name, std::move(value)));
            return false;
        }
        case StmtKind::If: {
            const auto& branch = static_cast<const IfStmt&>(stmt);
            HirExprPtr cond = check_expr(*branch.cond);
            if (cond->type.is_valid() && !cond->type.is_error() && cond->type != Type::bool_type()) {
                diagnostics_.error("T007", branch.cond->span,
                                   "condition must be Bool, found " + std::string(cond->type.name()));
            }
            auto hir_if = std::make_unique<HirIf>(branch.span, std::move(cond),
                                                  branch.else_branch != nullptr);
            const bool then_returns = check_block_into(*branch.then_block, hir_if->then_body);
            bool else_returns = false;
            if (branch.else_branch) {
                if (branch.else_branch->kind == StmtKind::Block) {
                    else_returns = check_block_into(
                        static_cast<const BlockStmt&>(*branch.else_branch), hir_if->else_body);
                } else {
                    else_returns = check_stmt(*branch.else_branch, hir_if->else_body);
                }
            }
            const bool always = branch.else_branch != nullptr && then_returns && else_returns;
            out.push_back(std::move(hir_if));
            return always;
        }
        case StmtKind::While: {
            const auto& loop = static_cast<const WhileStmt&>(stmt);
            HirExprPtr cond = check_expr(*loop.cond);
            if (cond->type.is_valid() && !cond->type.is_error() && cond->type != Type::bool_type()) {
                diagnostics_.error("T007", loop.cond->span,
                                   "condition must be Bool, found " + std::string(cond->type.name()));
            }
            auto hir_while = std::make_unique<HirWhile>(loop.span, std::move(cond));
            check_block_into(*loop.body, hir_while->body);
            out.push_back(std::move(hir_while));
            return false;
        }
        case StmtKind::Return: {
            const auto& ret = static_cast<const ReturnStmt&>(stmt);
            HirExprPtr value;
            if (current_return_type_.is_valid() && current_return_type_.is_unit()) {
                if (ret.value) {
                    value = check_expr(*ret.value);
                    diagnostics_.error("T008", ret.value->span,
                                       "cannot return a value from a function with return type Void");
                    value.reset();
                }
            } else if (current_return_type_.is_error()) {
                if (ret.value) {
                    value = check_expr(*ret.value);
                }
            } else {
                if (!ret.value) {
                    diagnostics_.error("T008", ret.span,
                                       "missing return value; expected " +
                                           std::string(current_return_type_.name()));
                } else {
                    value = check_expr(*ret.value);
                    if (value->type.is_valid() && !value->type.is_error()) {
                        if (value->type.is_unit()) {
                            diagnostics_.error("T008", ret.value->span,
                                               "cannot return a Void value from a function returning " +
                                                   std::string(current_return_type_.name()));
                        } else if (value->type != current_return_type_) {
                            diagnostics_.error("T008", ret.value->span,
                                               "cannot return a value of type " +
                                                   std::string(value->type.name()) +
                                                   " from a function returning " +
                                                   std::string(current_return_type_.name()));
                        }
                    }
                }
            }
            out.push_back(std::make_unique<HirReturn>(ret.span, std::move(value)));
            return true;
        }
        case StmtKind::Expr: {
            const auto& expr_stmt = static_cast<const ExprStmt&>(stmt);
            HirExprPtr expr = check_expr(*expr_stmt.expr);
            out.push_back(std::make_unique<HirExprStmt>(expr_stmt.span, std::move(expr)));
            return false;
        }
    }
    return false;
}

HirExprPtr TypeChecker::check_expr(const Expr& expr) {
    switch (expr.kind) {
        case ExprKind::IntLit: {
            const auto& lit = static_cast<const IntLitExpr&>(expr);
            return std::make_unique<HirIntLit>(lit.span, lit.value);
        }
        case ExprKind::BoolLit: {
            const auto& lit = static_cast<const BoolLitExpr&>(expr);
            return std::make_unique<HirBoolLit>(lit.span, lit.value);
        }
        case ExprKind::StringLit: {
            const auto& lit = static_cast<const StringLitExpr&>(expr);
            return std::make_unique<HirStringLit>(lit.span, lit.value);
        }
        case ExprKind::Name: {
            const auto& name = static_cast<const NameExpr&>(expr);
            const LocalVar* var = lookup_local(name.name);
            if (var == nullptr) {
                std::string message = "undefined variable '" + name.name + "'";
                if (function_index_.find(name.name) != function_index_.end()) {
                    message += "; '" + name.name + "' is a function — did you mean '" + name.name + "()'?";
                } else {
                    const std::string candidate = suggest(name.name, visible_local_names());
                    if (!candidate.empty()) {
                        message += "; did you mean '" + candidate + "'?";
                    }
                }
                diagnostics_.error("T002", name.span, std::move(message));
                return std::make_unique<HirErrorExpr>(name.span);
            }
            return std::make_unique<HirLocal>(name.span, var->type, var->slot, name.name);
        }
        case ExprKind::Unary:
            return check_unary(static_cast<const UnaryExpr&>(expr));
        case ExprKind::Binary:
            return check_binary(static_cast<const BinaryExpr&>(expr));
        case ExprKind::Call:
            return check_call(static_cast<const CallExpr&>(expr));
    }
    return std::make_unique<HirErrorExpr>(expr.span);
}

HirExprPtr TypeChecker::check_unary(const UnaryExpr& unary) {
    HirExprPtr operand = check_expr(*unary.operand);
    Type result = Type::error();
    const Type& type = operand->type;
    if (type.is_valid() && !type.is_error()) {
        if (unary.op == UnaryOp::Neg) {
            if (type == Type::int_type()) {
                result = Type::int_type();
            } else {
                diagnostics_.error("T005", unary.span,
                                   "unary '-' expects Int, found " + std::string(type.name()));
            }
        } else {
            if (type == Type::bool_type()) {
                result = Type::bool_type();
            } else {
                diagnostics_.error("T005", unary.span,
                                   "operator '!' expects Bool, found " + std::string(type.name()));
            }
        }
    }
    return std::make_unique<HirUnary>(unary.span, result, unary.op, std::move(operand));
}

HirExprPtr TypeChecker::check_binary(const BinaryExpr& binary) {
    HirExprPtr lhs = check_expr(*binary.lhs);
    HirExprPtr rhs = check_expr(*binary.rhs);
    const Type left = lhs->type;
    const Type right = rhs->type;
    Type result = Type::error();

    if (left.is_valid() && right.is_valid() && !left.is_error() && !right.is_error()) {
        const std::string operands =
            std::string(left.name()) + " and " + std::string(right.name());
        const bool ints = left == Type::int_type() && right == Type::int_type();
        const bool bools = left == Type::bool_type() && right == Type::bool_type();
        switch (binary.op) {
            case BinaryOp::Add:
                if (ints) {
                    result = Type::int_type();
                } else if (left == Type::string_type() && right == Type::string_type()) {
                    result = Type::string_type();
                } else {
                    diagnostics_.error("T005", binary.span,
                                       "operator '+' expects two Ints or two Strings, found " + operands);
                }
                break;
            case BinaryOp::Sub:
            case BinaryOp::Mul:
            case BinaryOp::Div:
            case BinaryOp::Mod:
                if (ints) {
                    result = Type::int_type();
                } else {
                    diagnostics_.error("T005", binary.span,
                                       std::string("operator '") + binary_op_symbol(binary.op) +
                                           "' expects Int operands, found " + operands);
                }
                break;
            case BinaryOp::Eq:
            case BinaryOp::NotEq:
                if (left == right && left.is_printable()) {
                    result = Type::bool_type();
                } else {
                    diagnostics_.error("T005", binary.span,
                                       std::string("operator '") + binary_op_symbol(binary.op) +
                                           "' expects operands of the same type, found " + operands);
                }
                break;
            case BinaryOp::Lt:
            case BinaryOp::LtEq:
            case BinaryOp::Gt:
            case BinaryOp::GtEq:
                if (ints) {
                    result = Type::bool_type();
                } else {
                    diagnostics_.error("T005", binary.span,
                                       std::string("operator '") + binary_op_symbol(binary.op) +
                                           "' expects Int operands, found " + operands);
                }
                break;
            case BinaryOp::And:
            case BinaryOp::Or:
                if (bools) {
                    result = Type::bool_type();
                } else {
                    diagnostics_.error("T005", binary.span,
                                       std::string("operator '") + binary_op_symbol(binary.op) +
                                           "' expects Bool operands, found " + operands);
                }
                break;
        }
    }
    return std::make_unique<HirBinary>(binary.span, result, binary.op, std::move(lhs), std::move(rhs));
}

HirExprPtr TypeChecker::check_call(const CallExpr& call) {
    std::vector<HirExprPtr> args;
    args.reserve(call.args.size());
    for (const ExprPtr& arg : call.args) {
        args.push_back(check_expr(*arg));
    }

    const std::optional<BuiltinKind> builtin = builtin_kind(call.callee);
    if (builtin) {
        const bool is_print = *builtin == BuiltinKind::Print;
        const bool is_to_string = *builtin == BuiltinKind::ToString;
        const std::size_t argc = args.size();
        const bool arity_ok =
            is_to_string ? argc == 1 : (is_print ? argc == 1 : (argc == 0 || argc == 1));
        if (!arity_ok) {
            diagnostics_.error("T004", call.span,
                               call.callee +
                                   (is_to_string ? " expects 1 argument, found "
                                    : is_print    ? " expects 1 argument, found "
                                                  : " expects 0 or 1 arguments, found ") +
                                   std::to_string(argc));
        } else if (argc == 1) {
            const Type& type = args[0]->type;
            if (type.is_valid() && !type.is_error() && !type.is_printable()) {
                diagnostics_.error("T001", args[0]->span,
                                   call.callee + " expects Int, Bool, or String, found " +
                                       std::string(type.name()));
            }
        }
        auto hir_call = std::make_unique<HirCall>(
            call.span, is_to_string ? Type::string_type() : Type::unit(), call.callee);
        hir_call->is_builtin = true;
        hir_call->builtin = *builtin;
        hir_call->args = std::move(args);
        return hir_call;
    }

    const auto found = function_index_.find(call.callee);
    if (found == function_index_.end()) {
        std::vector<std::string> candidates = function_names();
        candidates.push_back("print");
        candidates.push_back("println");
        candidates.push_back("toString");
        std::string message = "undefined function '" + call.callee + "'";
        const std::string candidate = suggest(call.callee, candidates);
        if (!candidate.empty()) {
            message += "; did you mean '" + candidate + "'?";
        }
        diagnostics_.error("T002", call.callee_span, std::move(message));
        auto hir_call = std::make_unique<HirCall>(call.span, Type::error(), call.callee);
        hir_call->args = std::move(args);
        return hir_call;
    }

    const FunctionInfo& info = functions_[static_cast<std::size_t>(found->second)];
    if (args.size() != info.param_types.size()) {
        diagnostics_.error("T004", call.span,
                           "function '" + call.callee + "' expects " +
                               plural_arguments(info.param_types.size()) + ", found " +
                               std::to_string(args.size()));
    } else {
        for (std::size_t i = 0; i < args.size(); ++i) {
            const Type& expected = info.param_types[i];
            const Type& actual = args[i]->type;
            if (expected.is_valid() && !expected.is_error() && actual.is_valid() &&
                !actual.is_error() && expected != actual) {
                diagnostics_.error("T001", args[i]->span,
                                   "argument " + std::to_string(i + 1) + " to '" + call.callee +
                                       "' expects " + std::string(expected.name()) + ", found " +
                                       std::string(actual.name()));
            }
        }
    }

    auto hir_call = std::make_unique<HirCall>(call.span, info.return_type, call.callee);
    hir_call->is_builtin = false;
    hir_call->function_index = info.index;
    hir_call->args = std::move(args);
    return hir_call;
}

} // namespace vela
