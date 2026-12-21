#include "front/sema.hpp"

#include <algorithm>
#include <cstddef>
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
    if (name == "len") {
        return BuiltinKind::Len;
    }
    if (name == "push") {
        return BuiltinKind::Push;
    }
    return std::nullopt;
}

std::string plural_arguments(std::size_t count) {
    return std::to_string(count) + (count == 1 ? " argument" : " arguments");
}

const char* printable_types() {
    return "Int, Bool, String, or List";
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
    loop_depth_ = 0;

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
    const auto reject_args = [&](const char* type_name) -> bool {
        if (ref.args.empty()) {
            return false;
        }
        diagnostics_.error("T003", ref.span,
                           std::string("type '") + type_name + "' does not take type arguments");
        return true;
    };

    if (ref.name == "Int") {
        if (reject_args("Int")) return std::nullopt;
        return Type::int_type();
    }
    if (ref.name == "Bool") {
        if (reject_args("Bool")) return std::nullopt;
        return Type::bool_type();
    }
    if (ref.name == "String") {
        if (reject_args("String")) return std::nullopt;
        return Type::string_type();
    }
    if (ref.name == "Void") {
        if (reject_args("Void")) return std::nullopt;
        if (allow_void) {
            return Type::unit();
        }
        diagnostics_.error("T013", ref.span, "type Void is only allowed as a function return type");
        return std::nullopt;
    }
    if (ref.name == "List") {
        if (ref.args.size() != 1) {
            diagnostics_.error("T003", ref.span,
                               "type 'List' requires exactly one type argument, e.g. List<Int>");
            return std::nullopt;
        }
        std::optional<Type> element = resolve_type(ref.args[0], false);
        if (!element) {
            return std::nullopt;
        }
        return Type::list_of(*element);
    }

    const std::string suggestion = suggest(ref.name, {"Int", "Bool", "String", "Void", "List"});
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

int TypeChecker::allocate_hidden_local(Type type, Span span) {
    const int slot = next_slot_++;
    locals_.push_back(LocalInfo{"", type, false, span});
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
            Type declared = Type::error();
            const bool has_annotation = decl.type.has_value();
            if (has_annotation) {
                std::optional<Type> annotated = resolve_type(*decl.type, false);
                if (annotated) {
                    declared = *annotated;
                }
            }

            HirExprPtr init = check_expr(*decl.init, declared);

            if (has_annotation) {
                if (declared.is_valid() && !init->type.is_error() && init->type.is_valid() &&
                    init->type != declared) {
                    diagnostics_.error("T001", decl.init->span,
                                       "type mismatch: expected " + declared.name() + ", found " +
                                           init->type.name());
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
            const LocalVar* var = lookup_local(assign.name);
            HirExprPtr value = check_expr(*assign.value, var != nullptr ? var->type : Type::error());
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
                                       "type mismatch in assignment: expected " + var->type.name() +
                                           ", found " + value->type.name());
                }
            }
            out.push_back(std::make_unique<HirAssign>(assign.span, slot, assign.name, std::move(value)));
            return false;
        }
        case StmtKind::IndexAssign: {
            const auto& assign = static_cast<const IndexAssignStmt&>(stmt);
            HirExprPtr target = check_expr(*assign.target);
            const Type target_type = target->type;
            const bool target_is_list = target_type.is_valid() && !target_type.is_error() &&
                                        target_type.is_list();
            const Type element = target_is_list ? target_type.element_type() : Type::error();

            HirExprPtr index = check_expr(*assign.index, Type::int_type());
            if (target_type.is_valid() && !target_type.is_error() && !target_type.is_list()) {
                diagnostics_.error("T015", assign.target->span,
                                   "cannot assign to an element of type " + target_type.name() +
                                       "; only List supports index assignment");
            }
            if (index->type.is_valid() && !index->type.is_error() &&
                index->type != Type::int_type()) {
                diagnostics_.error("T016", assign.index->span,
                                   "list index must be Int, found " + index->type.name());
            }

            HirExprPtr value = check_expr(*assign.value, element);
            if (value->type.is_valid() && !value->type.is_error()) {
                if (target_is_list && value->type.is_unit()) {
                    diagnostics_.error("T011", assign.value->span,
                                       "cannot store a Void value in a list");
                } else if (target_is_list && value->type != element) {
                    diagnostics_.error("T001", assign.value->span,
                                       "list element type mismatch: expected " + element.name() +
                                           ", found " + value->type.name());
                }
            }
            out.push_back(std::make_unique<HirIndexAssign>(assign.span, std::move(target),
                                                           std::move(index), std::move(value)));
            return false;
        }
        case StmtKind::If: {
            const auto& branch = static_cast<const IfStmt&>(stmt);
            HirExprPtr cond = check_expr(*branch.cond, Type::bool_type());
            if (cond->type.is_valid() && !cond->type.is_error() && cond->type != Type::bool_type()) {
                diagnostics_.error("T007", branch.cond->span,
                                   "condition must be Bool, found " + cond->type.name());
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
            HirExprPtr cond = check_expr(*loop.cond, Type::bool_type());
            if (cond->type.is_valid() && !cond->type.is_error() && cond->type != Type::bool_type()) {
                diagnostics_.error("T007", loop.cond->span,
                                   "condition must be Bool, found " + cond->type.name());
            }
            auto hir_while = std::make_unique<HirWhile>(loop.span, std::move(cond));
            ++loop_depth_;
            check_block_into(*loop.body, hir_while->body);
            --loop_depth_;
            out.push_back(std::move(hir_while));
            return false;
        }
        case StmtKind::For: {
            const auto& loop = static_cast<const ForStmt&>(stmt);
            if (loop.is_range) {
                HirExprPtr start = check_expr(*loop.range_start, Type::int_type());
                HirExprPtr end = check_expr(*loop.range_end, Type::int_type());
                if (start->type.is_valid() && !start->type.is_error() &&
                    start->type != Type::int_type()) {
                    diagnostics_.error("T018", loop.range_start->span,
                                       "for range start must be Int, found " + start->type.name());
                }
                if (end->type.is_valid() && !end->type.is_error() &&
                    end->type != Type::int_type()) {
                    diagnostics_.error("T018", loop.range_end->span,
                                       "for range end must be Int, found " + end->type.name());
                }

                push_scope();
                const int loop_slot =
                    declare_local(loop.name, Type::int_type(), false, loop.name_span);
                const int end_slot = allocate_hidden_local(Type::int_type(), loop.span);
                auto hir_for = std::make_unique<HirFor>(loop.span, HirFor::Mode::Range, loop_slot);
                hir_for->start = std::move(start);
                hir_for->end = std::move(end);
                hir_for->end_slot = end_slot;
                ++loop_depth_;
                check_statements(loop.body->statements, hir_for->body);
                --loop_depth_;
                pop_scope();
                out.push_back(std::move(hir_for));
                return false;
            }

            HirExprPtr iterable = check_expr(*loop.iterable);
            const Type iterable_type = iterable->type;
            Type element = Type::error();
            const bool iterable_ok = iterable_type.is_valid() && !iterable_type.is_error();
            if (iterable_ok) {
                if (!iterable_type.is_list()) {
                    diagnostics_.error("T019", loop.iterable->span,
                                       "for-in expects a List, found " + iterable_type.name());
                } else {
                    element = iterable_type.element_type();
                }
            }

            push_scope();
            const int loop_slot = declare_local(loop.name, element, false, loop.name_span);
            const int iterable_slot = allocate_hidden_local(iterable_ok ? iterable_type : Type::error(),
                                                            loop.span);
            const int index_slot = allocate_hidden_local(Type::int_type(), loop.span);
            auto hir_for = std::make_unique<HirFor>(loop.span, HirFor::Mode::List, loop_slot);
            hir_for->start = std::move(iterable);
            hir_for->iterable_slot = iterable_slot;
            hir_for->index_slot = index_slot;
            ++loop_depth_;
            check_statements(loop.body->statements, hir_for->body);
            --loop_depth_;
            pop_scope();
            out.push_back(std::move(hir_for));
            return false;
        }
        case StmtKind::Break: {
            if (loop_depth_ == 0) {
                diagnostics_.error("T020", stmt.span, "'break' can only be used inside a loop");
            }
            out.push_back(std::make_unique<HirBreak>(stmt.span));
            return false;
        }
        case StmtKind::Continue: {
            if (loop_depth_ == 0) {
                diagnostics_.error("T020", stmt.span, "'continue' can only be used inside a loop");
            }
            out.push_back(std::make_unique<HirContinue>(stmt.span));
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
                                           current_return_type_.name());
                } else {
                    value = check_expr(*ret.value, current_return_type_);
                    if (value->type.is_valid() && !value->type.is_error()) {
                        if (value->type.is_unit()) {
                            diagnostics_.error("T008", ret.value->span,
                                               "cannot return a Void value from a function returning " +
                                                   current_return_type_.name());
                        } else if (value->type != current_return_type_) {
                            diagnostics_.error("T008", ret.value->span,
                                               "cannot return a value of type " + value->type.name() +
                                                   " from a function returning " +
                                                   current_return_type_.name());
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

HirExprPtr TypeChecker::check_expr(const Expr& expr, const Type& expected) {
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
        case ExprKind::ListLit:
            return check_list_literal(static_cast<const ListLitExpr&>(expr), expected);
        case ExprKind::Index:
            return check_index(static_cast<const IndexExpr&>(expr));
    }
    return std::make_unique<HirErrorExpr>(expr.span);
}

HirExprPtr TypeChecker::check_list_literal(const ListLitExpr& list, const Type& expected) {
    const bool expected_known = expected.is_valid() && !expected.is_error();
    const bool expected_is_list = expected_known && expected.is_list();
    const Type required = expected_is_list ? expected.element_type() : Type::error();
    const bool have_required = required.is_valid() && !required.is_error();

    if (list.elements.empty()) {
        if (expected_is_list) {
            return std::make_unique<HirListLit>(list.span, expected, std::vector<HirExprPtr>{});
        }
        if (expected_known) {
            diagnostics_.error("T014", list.span,
                               "an empty list literal cannot have type " + expected.name() +
                                   "; expected a List<T> type or an element");
        } else {
            diagnostics_.error("T014", list.span,
                               "cannot infer the type of an empty list; add an element or a List<T> annotation");
        }
        return std::make_unique<HirListLit>(list.span, Type::error(), std::vector<HirExprPtr>{});
    }

    std::vector<HirExprPtr> elements;
    elements.reserve(list.elements.size());
    Type inferred = have_required ? required : Type::error();
    bool have_type = have_required;
    bool had_error = false;

    for (const ExprPtr& element : list.elements) {
        HirExprPtr checked = check_expr(*element, have_type ? inferred : Type::error());
        if (checked->type.is_error()) {
            had_error = true;
        } else if (checked->type.is_unit()) {
            diagnostics_.error("T011", element->span, "cannot store a Void value in a list");
            had_error = true;
        } else if (!have_type) {
            inferred = checked->type;
            have_type = true;
        } else if (checked->type != inferred) {
            diagnostics_.error("T001", element->span,
                               "list element type mismatch: expected " + inferred.name() +
                                   ", found " + checked->type.name());
            if (!have_required) {
                had_error = true;
            }
        }
        elements.push_back(std::move(checked));
    }

    Type result = Type::error();
    if (expected_is_list) {
        result = expected;
    } else if (!had_error && have_type) {
        result = Type::list_of(inferred);
    }
    return std::make_unique<HirListLit>(list.span, result, std::move(elements));
}

HirExprPtr TypeChecker::check_index(const IndexExpr& index) {
    HirExprPtr target = check_expr(*index.target);
    const Type target_type = target->type;
    const bool target_is_list = target_type.is_valid() && !target_type.is_error() &&
                                target_type.is_list();
    if (target_type.is_valid() && !target_type.is_error() && !target_is_list) {
        diagnostics_.error("T015", index.target->span,
                           "cannot index a value of type " + target_type.name() +
                               "; only List supports indexing");
    }
    HirExprPtr idx = check_expr(*index.index, Type::int_type());
    if (idx->type.is_valid() && !idx->type.is_error() && idx->type != Type::int_type()) {
        diagnostics_.error("T016", index.index->span,
                           "list index must be Int, found " + idx->type.name());
    }
    Type result = target_is_list ? target_type.element_type() : Type::error();
    return std::make_unique<HirIndex>(index.span, result, std::move(target), std::move(idx));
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
                                   "unary '-' expects Int, found " + type.name());
            }
        } else {
            if (type == Type::bool_type()) {
                result = Type::bool_type();
            } else {
                diagnostics_.error("T005", unary.span,
                                   "operator '!' expects Bool, found " + type.name());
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
        const std::string operands = left.name() + " and " + right.name();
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
                if (left == right && left.is_equality_comparable()) {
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
    if (const std::optional<BuiltinKind> builtin = builtin_kind(call.callee)) {
        return check_builtin_call(call, *builtin);
    }

    auto args = std::vector<HirExprPtr>{};
    args.reserve(call.args.size());

    const auto found = function_index_.find(call.callee);
    if (found == function_index_.end()) {
        for (const ExprPtr& arg : call.args) {
            args.push_back(check_expr(*arg));
        }
        std::vector<std::string> candidates = function_names();
        candidates.push_back("print");
        candidates.push_back("println");
        candidates.push_back("toString");
        candidates.push_back("len");
        candidates.push_back("push");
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
    for (std::size_t i = 0; i < call.args.size(); ++i) {
        const Type expected = i < info.param_types.size() ? info.param_types[i] : Type::error();
        args.push_back(check_expr(*call.args[i], expected));
    }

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
                                       "' expects " + expected.name() + ", found " +
                                       actual.name());
            }
        }
    }

    auto hir_call = std::make_unique<HirCall>(call.span, info.return_type, call.callee);
    hir_call->is_builtin = false;
    hir_call->function_index = info.index;
    hir_call->args = std::move(args);
    return hir_call;
}

HirExprPtr TypeChecker::check_builtin_call(const CallExpr& call, BuiltinKind builtin) {
    auto hir_call = std::make_unique<HirCall>(call.span, Type::unit(), call.callee);
    hir_call->is_builtin = true;
    hir_call->builtin = builtin;

    switch (builtin) {
        case BuiltinKind::Print:
        case BuiltinKind::Println:
        case BuiltinKind::ToString: {
            for (const ExprPtr& arg : call.args) {
                hir_call->args.push_back(check_expr(*arg));
            }
            const std::size_t argc = hir_call->args.size();
            const bool is_print = builtin == BuiltinKind::Print;
            const bool is_to_string = builtin == BuiltinKind::ToString;
            const bool arity_ok =
                is_to_string ? argc == 1 : (is_print ? argc == 1 : (argc == 0 || argc == 1));
            if (!arity_ok) {
                const char* expectation = (is_to_string || is_print)
                                              ? " expects 1 argument, found "
                                              : " expects 0 or 1 arguments, found ";
                diagnostics_.error("T004", call.span,
                                   call.callee + expectation + std::to_string(argc));
            } else if (argc == 1) {
                const Type& type = hir_call->args[0]->type;
                if (type.is_valid() && !type.is_error() && !type.is_printable()) {
                    diagnostics_.error("T001", hir_call->args[0]->span,
                                       call.callee + " expects " + printable_types() + ", found " +
                                           type.name());
                }
            }
            if (is_to_string) {
                hir_call->type = Type::string_type();
            }
            return hir_call;
        }
        case BuiltinKind::Len: {
            for (const ExprPtr& arg : call.args) {
                hir_call->args.push_back(check_expr(*arg));
            }
            hir_call->type = Type::int_type();
            const std::size_t argc = hir_call->args.size();
            if (argc != 1) {
                diagnostics_.error("T004", call.span,
                                   "len expects 1 argument, found " + std::to_string(argc));
            } else {
                const Type& type = hir_call->args[0]->type;
                if (type.is_valid() && !type.is_error() && !type.is_list() &&
                    type != Type::string_type()) {
                    diagnostics_.error("T001", hir_call->args[0]->span,
                                       "len expects a List or String, found " + type.name());
                }
            }
            return hir_call;
        }
        case BuiltinKind::Push: {
            // Evaluate the first argument to learn the list's element type,
            // then check the pushed value against it (allowing `push(xs, [])`).
            Type expected_value = Type::error();
            for (std::size_t i = 0; i < call.args.size(); ++i) {
                if (i == 1) {
                    const Type& first = hir_call->args[0]->type;
                    if (first.is_valid() && !first.is_error() && first.is_list()) {
                        expected_value = first.element_type();
                    }
                }
                hir_call->args.push_back(check_expr(*call.args[i], i == 1 ? expected_value : Type::error()));
            }
            const std::size_t argc = hir_call->args.size();
            if (argc != 2) {
                diagnostics_.error("T004", call.span,
                                   "push expects 2 arguments, found " + std::to_string(argc));
            }
            const bool list_ok =
                !hir_call->args.empty() && hir_call->args[0]->type.is_valid() &&
                !hir_call->args[0]->type.is_error() && hir_call->args[0]->type.is_list();
            if (!hir_call->args.empty() && hir_call->args[0]->type.is_valid() &&
                !hir_call->args[0]->type.is_error() && !hir_call->args[0]->type.is_list()) {
                diagnostics_.error("T001", hir_call->args[0]->span,
                                   "push expects a List as its first argument, found " +
                                       hir_call->args[0]->type.name());
            }
            if (argc >= 2 && list_ok) {
                const Type& list_type = hir_call->args[0]->type;
                const Type& value_type = hir_call->args[1]->type;
                const Type element = list_type.element_type();
                if (value_type.is_valid() && !value_type.is_error()) {
                    if (value_type.is_unit()) {
                        diagnostics_.error("T011", hir_call->args[1]->span,
                                           "cannot push a Void value to a list");
                    } else if (value_type != element) {
                        diagnostics_.error("T001", hir_call->args[1]->span,
                                           "cannot push " + value_type.name() + " to " +
                                               list_type.name());
                    }
                }
            }
            return hir_call;
        }
    }
    return hir_call;
}

} // namespace vela
