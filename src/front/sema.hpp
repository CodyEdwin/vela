#pragma once

#include "common/diagnostic.hpp"
#include "common/source.hpp"
#include "front/ast.hpp"
#include "ir/hir.hpp"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace vela {

// Resolves names, checks types, and lowers the AST into typed HIR. On any
// error it records diagnostics and returns std::nullopt.
class TypeChecker {
public:
    TypeChecker(const SourceManager& sources, DiagnosticBag& diagnostics);

    std::optional<HirProgram> check(const Program& program, bool require_main = true);

private:
    struct FunctionInfo {
        std::string name;
        int index = -1;
        Type return_type = Type::unit();
        std::vector<Type> param_types;
        Span name_span;
        Span span;
    };

    struct LocalVar {
        int slot = -1;
        Type type = Type::error();
        bool is_mutable = false;
        std::string name;
        Span span;
    };

    void register_function(const FunctionDecl& decl);
    void check_program_main(bool require_main);
    HirFunction check_function(const FunctionDecl& decl, int function_index);

    std::optional<Type> resolve_type(const TypeRef& ref, bool allow_void);
    int declare_local(const std::string& name, Type type, bool is_mutable, Span span);
    int allocate_hidden_local(Type type, Span span);
    const LocalVar* lookup_local(const std::string& name) const;
    void push_scope();
    void pop_scope();

    bool check_statements(const std::vector<StmtPtr>& statements, std::vector<HirStmtPtr>& out);
    bool check_block_into(const BlockStmt& block, std::vector<HirStmtPtr>& out);
    bool check_stmt(const Stmt& stmt, std::vector<HirStmtPtr>& out);
    HirExprPtr check_expr(const Expr& expr, const Type& expected = Type::error());

    HirExprPtr check_call(const CallExpr& call);
    HirExprPtr check_builtin_call(const CallExpr& call, BuiltinKind builtin);
    HirExprPtr check_binary(const BinaryExpr& binary);
    HirExprPtr check_unary(const UnaryExpr& unary);
    HirExprPtr check_list_literal(const ListLitExpr& list, const Type& expected);
    HirExprPtr check_index(const IndexExpr& index);

    std::vector<std::string> visible_local_names() const;
    std::vector<std::string> function_names() const;

    const SourceManager& sources_;
    DiagnosticBag& diagnostics_;

    std::vector<FunctionInfo> functions_;
    std::unordered_map<std::string, int> function_index_;
    int main_index_ = -1;

    std::vector<std::unordered_map<std::string, LocalVar>> scopes_;
    std::vector<LocalInfo> locals_;
    int next_slot_ = 0;
    int loop_depth_ = 0;
    Type current_return_type_ = Type::unit();
};

} // namespace vela
