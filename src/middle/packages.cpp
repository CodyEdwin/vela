#include "middle/packages.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace vela {

namespace {

enum class SymbolKind { Type, Function };
enum class TypeSymbolKind { Class, Interface, Enum, Record };

struct Symbol {
    SymbolKind kind = SymbolKind::Function;
    std::string qualified;
    bool is_public = false;
};

struct PackageSymbols {
    std::unordered_map<std::string, Symbol> symbols;
};

struct UnitScope {
    std::string package;
    std::unordered_map<std::string, Symbol> single_imports;
    std::unordered_map<std::string, std::string> single_import_packages;
    std::vector<std::string> wildcard_packages;
};

bool is_builtin_type_name(std::string_view name) {
    return name == "Int" || name == "Bool" || name == "String" || name == "Void" ||
           name == "List" || name == "Result" || name == "Func";
}

bool is_builtin_function(std::string_view name) {
    return name == "print" || name == "println" || name == "toString" || name == "len" ||
           name == "push" || name == "panic" || name == "assert" || name == "Ok" ||
           name == "Err";
}

std::string join_parts(const std::vector<std::string>& parts, std::size_t count) {
    std::string out;
    for (std::size_t i = 0; i < count; ++i) {
        if (i != 0) {
            out += ".";
        }
        out += parts[i];
    }
    return out;
}

std::string join_all(const std::vector<std::string>& parts) {
    return join_parts(parts, parts.size());
}

std::string qualify(const std::string& package, const std::string& name) {
    return package.empty() ? name : package + "." + name;
}

class Resolver {
public:
    Resolver(std::vector<CompilationUnit>& units, std::size_t entry_unit,
             DiagnosticBag& diagnostics)
        : units_(units), entry_unit_(entry_unit), diagnostics_(diagnostics) {}

    PackageResolveResult run() {
        PackageResolveResult result;
        if (!units_.empty() && entry_unit_ < units_.size() && units_[entry_unit_].program.package) {
            result.entry_main_name = units_[entry_unit_].program.package->name + ".main";
        } else {
            result.entry_main_name = "main";
        }

        collect_symbols_and_rename();
        build_scopes();
        resolve_inheritance();
        build_type_metadata();
        rewrite_units();
        result.program = merge_units();
        return result;
    }

private:
    struct RewriteContext {
        std::size_t unit = 0;
        std::string current_class;
        std::string current_interface;
        bool in_initializer = false;
        const std::unordered_set<std::string>* type_params = nullptr;
        std::vector<std::unordered_set<std::string>> scopes;
    };

    void collect_symbols_and_rename() {
        for (std::size_t i = 0; i < units_.size(); ++i) {
            Program& program = units_[i].program;
            const std::string pkg = program.package ? program.package->name : "";
            PackageSymbols& table = packages_[pkg];

            const auto register_type = [&](const std::string& simple, Span name_span,
                                           const char* what, bool is_public) -> std::string {
                const std::string qualified = qualify(pkg, simple);
                if (!pkg.empty() &&
                    (is_builtin_type_name(simple) || is_builtin_function(simple))) {
                    diagnostics_.error("T009", name_span,
                                       std::string(what) + " name '" + qualified +
                                           "' conflicts with a built-in name");
                }
                if (table.symbols.find(simple) == table.symbols.end()) {
                    table.symbols.emplace(simple, Symbol{SymbolKind::Type, qualified, is_public});
                }
                return qualified;
            };

            for (EnumDecl& decl : program.enums) {
                const std::string simple = decl.name;
                decl.name = register_type(simple, decl.name_span, "enum", decl.is_public);
                type_kinds_[decl.name] = TypeSymbolKind::Enum;
            }
            for (InterfaceDecl& decl : program.interfaces) {
                const std::string simple = decl.name;
                decl.name = register_type(simple, decl.name_span, "interface", decl.is_public);
                type_kinds_[decl.name] = TypeSymbolKind::Interface;
            }
            for (ClassDecl& decl : program.classes) {
                const std::string simple = decl.name;
                decl.name = register_type(simple, decl.name_span, "class", decl.is_public);
                type_kinds_[decl.name] = TypeSymbolKind::Class;
            }
            for (RecordDecl& decl : program.records) {
                const std::string simple = decl.name;
                decl.name = register_type(simple, decl.name_span, "record", decl.is_public);
                type_kinds_[decl.name] = TypeSymbolKind::Record;
            }
            for (FunctionDecl& decl : program.functions) {
                const std::string simple = decl.name;
                if (!pkg.empty() && is_builtin_function(simple)) {
                    diagnostics_.error("T009", decl.name_span,
                                       "function name '" + qualify(pkg, simple) +
                                           "' is reserved for a builtin");
                }
                if (table.symbols.find(simple) == table.symbols.end()) {
                    table.symbols.emplace(
                        simple, Symbol{SymbolKind::Function, qualify(pkg, simple), decl.is_public});
                }
                decl.name = qualify(pkg, simple);
            }
        }
    }

    void build_scopes() {
        scopes_.resize(units_.size());
        for (std::size_t i = 0; i < units_.size(); ++i) {
            Program& program = units_[i].program;
            UnitScope& scope = scopes_[i];
            scope.package = program.package ? program.package->name : "";

            for (const ImportDecl& import : program.imports) {
                if (import.segments.empty()) {
                    continue;
                }
                if (import.wildcard) {
                    const std::string package = join_all(import.segments);
                    if (packages_.find(package) == packages_.end()) {
                        diagnostics_.error("M001", import.span,
                                           "unknown package '" + package + "' in import");
                        continue;
                    }
                    if (std::find(scope.wildcard_packages.begin(), scope.wildcard_packages.end(),
                                  package) == scope.wildcard_packages.end()) {
                        scope.wildcard_packages.push_back(package);
                    }
                    continue;
                }
                if (import.segments.size() < 2) {
                    diagnostics_.error("M001", import.span,
                                       "invalid import '" + join_all(import.segments) +
                                           "': expected 'package.Name' or 'package.*'");
                    continue;
                }
                const std::string package = join_parts(import.segments, import.segments.size() - 1);
                const std::string member = import.segments.back();
                const auto package_found = packages_.find(package);
                if (package_found == packages_.end()) {
                    diagnostics_.error("M001", import.span,
                                       "cannot import '" + join_all(import.segments) +
                                           "': unknown package '" + package + "'");
                    continue;
                }
                const auto symbol_found = package_found->second.symbols.find(member);
                if (symbol_found == package_found->second.symbols.end()) {
                    diagnostics_.error("M001", import.span,
                                       "package '" + package + "' has no declaration '" + member + "'");
                    continue;
                }
                const Symbol& symbol = symbol_found->second;
                if (!symbol.is_public && scope.package != package) {
                    diagnostics_.error("M005", import.span,
                                       "declaration '" + member + "' in package '" + package +
                                           "' is not public and cannot be imported");
                    continue;
                }
                const auto existing = scope.single_imports.find(member);
                if (existing != scope.single_imports.end() &&
                    existing->second.qualified != symbol.qualified) {
                    const std::string previous_package = scope.single_import_packages[member];
                    diagnostics_.error("M002", import.span,
                                       "import of '" + member + "' from '" + package +
                                           "' conflicts with import from '" + previous_package + "'");
                    continue;
                }
                const auto own_package = packages_.find(scope.package);
                if (own_package != packages_.end()) {
                    const auto own = own_package->second.symbols.find(member);
                    if (own != own_package->second.symbols.end() &&
                        own->second.qualified != symbol.qualified) {
                        diagnostics_.error("M002", import.span,
                                           "imported declaration '" + member +
                                               "' conflicts with declaration in package '" +
                                               scope.package + "'");
                        continue;
                    }
                }
                scope.single_imports[member] = symbol;
                scope.single_import_packages[member] = package;
            }
        }
    }

    std::optional<Symbol> resolve_symbol(std::size_t unit, const std::string& name, Span span) {
        if (unit >= scopes_.size()) {
            return std::nullopt;
        }
        if (name.find('.') != std::string::npos) {
            const std::size_t dot = name.rfind('.');
            const std::string package = name.substr(0, dot);
            const std::string member = name.substr(dot + 1);
            const auto package_found = packages_.find(package);
            if (package_found != packages_.end()) {
                const auto symbol_found = package_found->second.symbols.find(member);
                if (symbol_found != package_found->second.symbols.end() &&
                    symbol_found->second.qualified == name) {
                    if (!symbol_found->second.is_public && unit < scopes_.size() &&
                        scopes_[unit].package != package) {
                        diagnostics_.error("M005", span,
                                           "declaration '" + member + "' in package '" + package +
                                               "' is not public");
                        return std::nullopt;
                    }
                    return symbol_found->second;
                }
            }
            return std::nullopt;
        }

        const UnitScope& scope = scopes_[unit];
        const auto own_package = packages_.find(scope.package);
        if (own_package != packages_.end()) {
            const auto found = own_package->second.symbols.find(name);
            if (found != own_package->second.symbols.end()) {
                return found->second;
            }
        }
        const auto single = scope.single_imports.find(name);
        if (single != scope.single_imports.end()) {
            return single->second;
        }

        std::optional<Symbol> match;
        std::string match_package;
        std::optional<Symbol> private_match;
        std::string private_package;
        for (const std::string& package : scope.wildcard_packages) {
            const auto package_found = packages_.find(package);
            if (package_found == packages_.end()) {
                continue;
            }
            const auto found = package_found->second.symbols.find(name);
            if (found == package_found->second.symbols.end()) {
                continue;
            }
            if (!found->second.is_public && scope.package != package) {
                if (!private_match) {
                    private_match = found->second;
                    private_package = package;
                }
                continue;
            }
            if (match && match->qualified != found->second.qualified) {
                diagnostics_.error("M002", span,
                                   "reference to '" + name + "' is ambiguous between packages '" +
                                       match_package + "' and '" + package + "'");
                return std::nullopt;
            }
            if (!match) {
                match = found->second;
                match_package = package;
            }
        }
        if (!match && private_match) {
            diagnostics_.error("M005", span,
                               "declaration '" + name + "' in package '" + private_package +
                                   "' is not public");
            return std::nullopt;
        }
        return match;
    }

    void resolve_inheritance() {
        for (std::size_t i = 0; i < units_.size(); ++i) {
            Program& program = units_[i].program;
            for (ClassDecl& decl : program.classes) {
                class_meta_[decl.name] = &decl;
                if (decl.has_parent && !decl.parent_name.empty()) {
                    const std::optional<Symbol> parent =
                        resolve_symbol(i, decl.parent_name, decl.parent_span);
                    if (parent && parent->kind == SymbolKind::Type) {
                        decl.parent_name = parent->qualified;
                        class_parents_[decl.name] = parent->qualified;
                    }
                }
                for (InterfaceRef& ref : decl.interfaces) {
                    const std::optional<Symbol> symbol =
                        resolve_symbol(i, ref.name, ref.span);
                    if (symbol && symbol->kind == SymbolKind::Type) {
                        ref.name = symbol->qualified;
                    }
                }
                for (InterfaceRef& permit : decl.permits) {
                    const std::optional<Symbol> symbol =
                        resolve_symbol(i, permit.name, permit.span);
                    if (symbol && symbol->kind == SymbolKind::Type) {
                        permit.name = symbol->qualified;
                    }
                }
            }
            for (InterfaceDecl& decl : program.interfaces) {
                interface_meta_[decl.name] = &decl;
                for (InterfaceRef& parent : decl.parents) {
                    const std::optional<Symbol> symbol =
                        resolve_symbol(i, parent.name, parent.span);
                    if (symbol && symbol->kind == SymbolKind::Type) {
                        parent.name = symbol->qualified;
                    }
                    interface_parents_[decl.name].push_back(parent.name);
                }
                for (InterfaceRef& permit : decl.permits) {
                    const std::optional<Symbol> symbol =
                        resolve_symbol(i, permit.name, permit.span);
                    if (symbol && symbol->kind == SymbolKind::Type) {
                        permit.name = symbol->qualified;
                    }
                }
            }
        }
    }

    void build_type_metadata() {
        for (const auto& entry : interface_meta_) {
            compute_interface_methods(entry.first);
        }
        for (std::size_t i = 0; i < units_.size(); ++i) {
            for (ClassDecl& decl : units_[i].program.classes) {
                compute_class_info(decl.name);
            }
        }
    }

    void compute_interface_methods(const std::string& name) {
        if (interface_info_state_.find(name) != interface_info_state_.end()) {
            return;
        }
        const auto found = interface_meta_.find(name);
        if (found == interface_meta_.end()) {
            return;
        }
        interface_info_state_[name] = 1;
        std::unordered_set<std::string>& methods = interface_methods_[name];
        for (const InterfaceMethodDecl& method : found->second->methods) {
            methods.insert(method.name);
        }
        const auto parents = interface_parents_.find(name);
        if (parents != interface_parents_.end()) {
            for (const std::string& parent : parents->second) {
                if (parent != name && interface_meta_.find(parent) != interface_meta_.end()) {
                    compute_interface_methods(parent);
                    const auto parent_methods = interface_methods_.find(parent);
                    if (parent_methods != interface_methods_.end()) {
                        methods.insert(parent_methods->second.begin(), parent_methods->second.end());
                    }
                }
            }
        }
        interface_info_state_[name] = 2;
    }

    void compute_class_info(const std::string& name) {
        const auto state = class_info_state_.find(name);
        if (state != class_info_state_.end()) {
            return; // computed or currently visiting (cycle diagnosed by sema)
        }
        const auto found = class_meta_.find(name);
        if (found == class_meta_.end()) {
            return;
        }
        class_info_state_[name] = 1;
        ClassDecl& decl = *found->second;
        std::unordered_set<std::string>& methods = class_methods_[name];
        std::unordered_set<std::string>& fields = class_fields_[name];
        for (const FunctionDecl& method : decl.methods) {
            methods.insert(method.name);
        }
        for (const ClassCtorParam& param : decl.ctor_params) {
            fields.insert(param.name);
        }
        for (const ClassFieldDecl& field : decl.fields) {
            fields.insert(field.name);
        }
        const auto parent = class_parents_.find(name);
        if (parent != class_parents_.end() && parent->second != name &&
            class_meta_.find(parent->second) != class_meta_.end()) {
            compute_class_info(parent->second);
            const auto parent_methods = class_methods_.find(parent->second);
            if (parent_methods != class_methods_.end()) {
                methods.insert(parent_methods->second.begin(), parent_methods->second.end());
            }
            const auto parent_fields = class_fields_.find(parent->second);
            if (parent_fields != class_fields_.end()) {
                fields.insert(parent_fields->second.begin(), parent_fields->second.end());
            }
        }
        for (const InterfaceRef& implemented : decl.interfaces) {
            const auto iface_methods = interface_methods_.find(implemented.name);
            if (iface_methods != interface_methods_.end()) {
                methods.insert(iface_methods->second.begin(), iface_methods->second.end());
            }
        }
        class_info_state_[name] = 2;
    }

    bool is_shadowed(const RewriteContext& ctx, const std::string& name) const {
        for (auto scope = ctx.scopes.rbegin(); scope != ctx.scopes.rend(); ++scope) {
            if (scope->find(name) != scope->end()) {
                return true;
            }
        }
        if (!ctx.current_class.empty()) {
            const auto fields = class_fields_.find(ctx.current_class);
            if (fields != class_fields_.end() && fields->second.find(name) != fields->second.end()) {
                return true;
            }
        }
        return false;
    }

    void rewrite_type_ref(std::size_t unit, TypeRef& ref,
                          const std::unordered_set<std::string>* type_params = nullptr) {
        if (type_params != nullptr && type_params->find(ref.name) != type_params->end()) {
            return;
        }
        if (!is_builtin_type_name(ref.name)) {
            const std::optional<Symbol> symbol = resolve_symbol(unit, ref.name, ref.span);
            if (symbol && symbol->kind == SymbolKind::Type) {
                ref.name = symbol->qualified;
            }
        }
        for (TypeRef& arg : ref.args) {
            rewrite_type_ref(unit, arg, type_params);
        }
    }

    void rewrite_block(RewriteContext& ctx, BlockStmt& block) {
        ctx.scopes.emplace_back();
        for (StmtPtr& statement : block.statements) {
            rewrite_stmt(ctx, *statement);
        }
        ctx.scopes.pop_back();
    }

    void rewrite_stmt(RewriteContext& ctx, Stmt& stmt) {
        switch (stmt.kind) {
            case StmtKind::Block:
                rewrite_block(ctx, static_cast<BlockStmt&>(stmt));
                break;
            case StmtKind::VarDecl: {
                auto& decl = static_cast<VarDeclStmt&>(stmt);
                if (decl.type) {
                    rewrite_type_ref(ctx.unit, *decl.type, ctx.type_params);
                }
                if (decl.init) {
                    rewrite_expr(ctx, *decl.init);
                }
                if (!ctx.scopes.empty()) {
                    ctx.scopes.back().insert(decl.name);
                }
                break;
            }
            case StmtKind::Assign:
                rewrite_expr(ctx, *static_cast<AssignStmt&>(stmt).value);
                break;
            case StmtKind::IndexAssign: {
                auto& assign = static_cast<IndexAssignStmt&>(stmt);
                rewrite_expr(ctx, *assign.target);
                rewrite_expr(ctx, *assign.index);
                rewrite_expr(ctx, *assign.value);
                break;
            }
            case StmtKind::MemberAssign: {
                auto& assign = static_cast<MemberAssignStmt&>(stmt);
                rewrite_expr(ctx, *assign.receiver);
                rewrite_expr(ctx, *assign.value);
                break;
            }
            case StmtKind::If: {
                auto& branch = static_cast<IfStmt&>(stmt);
                rewrite_expr(ctx, *branch.cond);
                rewrite_block(ctx, *branch.then_block);
                if (branch.else_branch) {
                    rewrite_stmt(ctx, *branch.else_branch);
                }
                break;
            }
            case StmtKind::While: {
                auto& loop = static_cast<WhileStmt&>(stmt);
                rewrite_expr(ctx, *loop.cond);
                rewrite_block(ctx, *loop.body);
                break;
            }
            case StmtKind::For: {
                auto& loop = static_cast<ForStmt&>(stmt);
                rewrite_type_ref(ctx.unit, loop.var_type, ctx.type_params);
                if (loop.is_range) {
                    rewrite_expr(ctx, *loop.range_start);
                    rewrite_expr(ctx, *loop.range_end);
                } else {
                    rewrite_expr(ctx, *loop.iterable);
                }
                ctx.scopes.emplace_back();
                ctx.scopes.back().insert(loop.name);
                rewrite_block(ctx, *loop.body);
                ctx.scopes.pop_back();
                break;
            }
            case StmtKind::Return: {
                auto& ret = static_cast<ReturnStmt&>(stmt);
                if (ret.value) {
                    rewrite_expr(ctx, *ret.value);
                }
                break;
            }
            case StmtKind::Expr:
                rewrite_expr(ctx, *static_cast<ExprStmt&>(stmt).expr);
                break;
            case StmtKind::Break:
            case StmtKind::Continue:
                break;
        }
    }

    void rewrite_expr(RewriteContext& ctx, Expr& expr) {
        switch (expr.kind) {
            case ExprKind::Name: {
                auto& name = static_cast<NameExpr&>(expr);
                if (!is_shadowed(ctx, name.name)) {
                    const std::optional<Symbol> symbol =
                        resolve_symbol(ctx.unit, name.name, name.span);
                    if (symbol && symbol->kind == SymbolKind::Function) {
                        name.name = symbol->qualified;
                    }
                }
                break;
            }
            case ExprKind::This:
            case ExprKind::IntLit:
            case ExprKind::BoolLit:
            case ExprKind::StringLit:
            case ExprKind::NullLit:
                break;
            case ExprKind::NonNull:
                rewrite_expr(ctx, *static_cast<NonNullExpr&>(expr).operand);
                break;
            case ExprKind::Is: {
                auto& is_expr = static_cast<IsExpr&>(expr);
                rewrite_expr(ctx, *is_expr.operand);
                rewrite_type_ref(ctx.unit, is_expr.type, ctx.type_params);
                break;
            }
            case ExprKind::As: {
                auto& as_expr = static_cast<AsExpr&>(expr);
                rewrite_expr(ctx, *as_expr.operand);
                rewrite_type_ref(ctx.unit, as_expr.type, ctx.type_params);
                break;
            }
            case ExprKind::Try:
                rewrite_expr(ctx, *static_cast<TryExpr&>(expr).operand);
                break;
            case ExprKind::CallValue: {
                auto& call = static_cast<CallValueExpr&>(expr);
                rewrite_expr(ctx, *call.target);
                for (ExprPtr& arg : call.args) {
                    rewrite_expr(ctx, *arg);
                }
                break;
            }
            case ExprKind::Lambda: {
                auto& lambda = static_cast<LambdaExpr&>(expr);
                ctx.scopes.emplace_back();
                for (LambdaParam& param : lambda.params) {
                    rewrite_type_ref(ctx.unit, param.type, ctx.type_params);
                    ctx.scopes.back().insert(param.name);
                }
                if (lambda.body) {
                    rewrite_block(ctx, *lambda.body);
                }
                ctx.scopes.pop_back();
                break;
            }
            case ExprKind::Unary:
                rewrite_expr(ctx, *static_cast<UnaryExpr&>(expr).operand);
                break;
            case ExprKind::Binary: {
                auto& binary = static_cast<BinaryExpr&>(expr);
                rewrite_expr(ctx, *binary.lhs);
                rewrite_expr(ctx, *binary.rhs);
                break;
            }
            case ExprKind::Call: {
                auto& call = static_cast<CallExpr&>(expr);
                bool keep_method = false;
                if (!ctx.in_initializer && !ctx.current_class.empty()) {
                    const auto methods = class_methods_.find(ctx.current_class);
                    if (methods != class_methods_.end() &&
                        methods->second.find(call.callee) != methods->second.end()) {
                        keep_method = true;
                    }
                } else if (!ctx.current_interface.empty()) {
                    const auto methods = interface_methods_.find(ctx.current_interface);
                    if (methods != interface_methods_.end() &&
                        methods->second.find(call.callee) != methods->second.end()) {
                        keep_method = true;
                    }
                }
                if (!keep_method && !is_builtin_function(call.callee)) {
                    const std::optional<Symbol> symbol =
                        resolve_symbol(ctx.unit, call.callee, call.callee_span);
                    if (symbol) {
                        call.callee = symbol->qualified;
                    }
                }
                for (ExprPtr& arg : call.args) {
                    rewrite_expr(ctx, *arg);
                }
                break;
            }
            case ExprKind::ListLit: {
                auto& list = static_cast<ListLitExpr&>(expr);
                for (ExprPtr& element : list.elements) {
                    rewrite_expr(ctx, *element);
                }
                break;
            }
            case ExprKind::Index: {
                auto& index = static_cast<IndexExpr&>(expr);
                rewrite_expr(ctx, *index.target);
                rewrite_expr(ctx, *index.index);
                break;
            }
            case ExprKind::Member: {
                auto& member = static_cast<MemberExpr&>(expr);
                if (member.receiver->kind == ExprKind::Name) {
                    auto& receiver = static_cast<NameExpr&>(*member.receiver);
                    if (!is_shadowed(ctx, receiver.name)) {
                        const std::optional<Symbol> symbol =
                            resolve_symbol(ctx.unit, receiver.name, receiver.span);
                        if (symbol && symbol->kind == SymbolKind::Type) {
                            const auto kind = type_kinds_.find(symbol->qualified);
                            if (kind != type_kinds_.end() &&
                                kind->second == TypeSymbolKind::Enum) {
                                receiver.name = symbol->qualified;
                            }
                        }
                    }
                }
                rewrite_expr(ctx, *member.receiver);
                break;
            }
            case ExprKind::MethodCall: {
                auto& call = static_cast<MethodCallExpr&>(expr);
                rewrite_expr(ctx, *call.receiver);
                for (ExprPtr& arg : call.args) {
                    rewrite_expr(ctx, *arg);
                }
                break;
            }
            case ExprKind::Match: {
                auto& match = static_cast<MatchExpr&>(expr);
                rewrite_expr(ctx, *match.scrutinee);
                for (MatchArm& arm : match.arms) {
                    if (arm.pattern.kind == PatternKind::EnumValue) {
                        const std::optional<Symbol> symbol =
                            resolve_symbol(ctx.unit, arm.pattern.enum_name, arm.pattern.span);
                        if (symbol && symbol->kind == SymbolKind::Type) {
                            const auto kind = type_kinds_.find(symbol->qualified);
                            if (kind != type_kinds_.end() &&
                                kind->second == TypeSymbolKind::Enum) {
                                arm.pattern.enum_name = symbol->qualified;
                            }
                        }
                    } else if (arm.pattern.kind == PatternKind::Type) {
                        const std::optional<Symbol> symbol =
                            resolve_symbol(ctx.unit, arm.pattern.type_name, arm.pattern.span);
                        if (symbol && symbol->kind == SymbolKind::Type) {
                            arm.pattern.type_name = symbol->qualified;
                        }
                    }
                    ctx.scopes.emplace_back();
                    if ((arm.pattern.kind == PatternKind::Type ||
                         arm.pattern.kind == PatternKind::Binding ||
                         arm.pattern.kind == PatternKind::ResultOk ||
                         arm.pattern.kind == PatternKind::ResultErr) &&
                        !arm.pattern.binding_name.empty() && arm.pattern.binding_name != "_") {
                        ctx.scopes.back().insert(arm.pattern.binding_name);
                    }
                    if (arm.guard) {
                        rewrite_expr(ctx, *arm.guard);
                    }
                    if (arm.value) {
                        rewrite_expr(ctx, *arm.value);
                    }
                    ctx.scopes.pop_back();
                }
                break;
            }
        }
    }

    void rewrite_function(RewriteContext& ctx, FunctionDecl& fn) {
        std::unordered_set<std::string> type_param_names;
        if (!fn.type_params.empty()) {
            type_param_names.insert(fn.type_params.begin(), fn.type_params.end());
            ctx.type_params = &type_param_names;
        } else {
            ctx.type_params = nullptr;
        }
        if (fn.return_type) {
            rewrite_type_ref(ctx.unit, *fn.return_type, ctx.type_params);
        }
        for (Param& param : fn.params) {
            rewrite_type_ref(ctx.unit, param.type, ctx.type_params);
        }
        ctx.scopes.emplace_back();
        for (const Param& param : fn.params) {
            ctx.scopes.back().insert(param.name);
        }
        if (fn.body) {
            rewrite_block(ctx, *fn.body);
        }
        ctx.scopes.pop_back();
        ctx.type_params = nullptr;
    }

    void rewrite_units() {
        for (std::size_t i = 0; i < units_.size(); ++i) {
            Program& program = units_[i].program;

            for (FunctionDecl& fn : program.functions) {
                RewriteContext ctx;
                ctx.unit = i;
                rewrite_function(ctx, fn);
            }
            for (ClassDecl& cls : program.classes) {
                for (ClassCtorParam& param : cls.ctor_params) {
                    rewrite_type_ref(i, param.type);
                }
                RewriteContext init_ctx;
                init_ctx.unit = i;
                init_ctx.current_class = cls.name;
                init_ctx.in_initializer = true;
                init_ctx.scopes.emplace_back();
                for (const ClassCtorParam& param : cls.ctor_params) {
                    init_ctx.scopes.back().insert(param.name);
                }
                for (ExprPtr& arg : cls.parent_args) {
                    rewrite_expr(init_ctx, *arg);
                }
                for (ClassFieldDecl& field : cls.fields) {
                    rewrite_type_ref(i, field.type);
                    rewrite_expr(init_ctx, *field.init);
                }
                for (FunctionDecl& method : cls.methods) {
                    RewriteContext ctx;
                    ctx.unit = i;
                    ctx.current_class = cls.name;
                    rewrite_function(ctx, method);
                }
            }
            for (InterfaceDecl& decl : program.interfaces) {
                for (InterfaceMethodDecl& method : decl.methods) {
                    if (method.return_type) {
                        rewrite_type_ref(i, *method.return_type);
                    }
                    for (Param& param : method.params) {
                        rewrite_type_ref(i, param.type);
                    }
                    if (method.body) {
                        RewriteContext ctx;
                        ctx.unit = i;
                        ctx.current_interface = decl.name;
                        ctx.scopes.emplace_back();
                        for (const Param& param : method.params) {
                            ctx.scopes.back().insert(param.name);
                        }
                        rewrite_block(ctx, *method.body);
                    }
                }
            }
            for (RecordDecl& decl : program.records) {
                for (RecordComponent& component : decl.components) {
                    rewrite_type_ref(i, component.type);
                }
            }
            for (TestDecl& test : program.tests) {
                RewriteContext ctx;
                ctx.unit = i;
                if (test.body) {
                    rewrite_block(ctx, *test.body);
                }
            }
        }
    }

    Program merge_units() {
        Program merged;
        for (CompilationUnit& unit : units_) {
            Program& program = unit.program;
            for (FunctionDecl& fn : program.functions) {
                merged.functions.push_back(std::move(fn));
            }
            for (ClassDecl& cls : program.classes) {
                merged.classes.push_back(std::move(cls));
            }
            for (InterfaceDecl& iface : program.interfaces) {
                merged.interfaces.push_back(std::move(iface));
            }
            for (EnumDecl& enum_decl : program.enums) {
                merged.enums.push_back(std::move(enum_decl));
            }
            for (RecordDecl& record : program.records) {
                merged.records.push_back(std::move(record));
            }
            for (TestDecl& test : program.tests) {
                merged.tests.push_back(std::move(test));
            }
        }
        return merged;
    }

    std::vector<CompilationUnit>& units_;
    std::size_t entry_unit_ = 0;
    DiagnosticBag& diagnostics_;

    std::unordered_map<std::string, PackageSymbols> packages_;
    std::unordered_map<std::string, TypeSymbolKind> type_kinds_;
    std::vector<UnitScope> scopes_;

    std::unordered_map<std::string, ClassDecl*> class_meta_;
    std::unordered_map<std::string, InterfaceDecl*> interface_meta_;
    std::unordered_map<std::string, std::vector<std::string>> interface_parents_;
    std::unordered_map<std::string, std::unordered_set<std::string>> interface_methods_;
    std::unordered_map<std::string, int> interface_info_state_;
    std::unordered_map<std::string, std::string> class_parents_;
    std::unordered_map<std::string, int> class_info_state_;
    std::unordered_map<std::string, std::unordered_set<std::string>> class_methods_;
    std::unordered_map<std::string, std::unordered_set<std::string>> class_fields_;
};

} // namespace

PackageResolveResult resolve_packages(std::vector<CompilationUnit>& units, std::size_t entry_unit,
                                      const SourceManager& sources, DiagnosticBag& diagnostics) {
    (void)sources;
    Resolver resolver(units, entry_unit, diagnostics);
    return resolver.run();
}

} // namespace vela
