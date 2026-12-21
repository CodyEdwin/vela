#pragma once

#include "common/source.hpp"
#include "ir/builtins.hpp"
#include "ir/operators.hpp"
#include "ir/type.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace vela {

// ---------------------------------------------------------------- HIR nodes
// Typed, name-resolved intermediate representation produced by sema. Every
// variable reference is a resolved frame slot; every call is resolved to a
// function index or a builtin.

struct HirExpr;
using HirExprPtr = std::unique_ptr<HirExpr>;

enum class HirExprKind { Error, IntLit, BoolLit, StringLit, Local, Unary, Binary, Call };

struct HirExpr {
    HirExprKind kind;
    Type type;
    Span span;

    HirExpr(HirExprKind kind, Type type, Span span) : kind(kind), type(type), span(span) {}
    virtual ~HirExpr() = default;
    HirExpr(const HirExpr&) = delete;
    HirExpr& operator=(const HirExpr&) = delete;
};

struct HirErrorExpr final : HirExpr {
    explicit HirErrorExpr(Span span) : HirExpr(HirExprKind::Error, Type::error(), span) {}
};

struct HirIntLit final : HirExpr {
    std::int64_t value;
    HirIntLit(Span span, std::int64_t value) : HirExpr(HirExprKind::IntLit, Type::int_type(), span), value(value) {}
};

struct HirBoolLit final : HirExpr {
    bool value;
    HirBoolLit(Span span, bool value) : HirExpr(HirExprKind::BoolLit, Type::bool_type(), span), value(value) {}
};

struct HirStringLit final : HirExpr {
    std::string value;
    HirStringLit(Span span, std::string value)
        : HirExpr(HirExprKind::StringLit, Type::string_type(), span), value(std::move(value)) {}
};

struct HirLocal final : HirExpr {
    int slot;
    std::string name;
    HirLocal(Span span, Type type, int slot, std::string name)
        : HirExpr(HirExprKind::Local, type, span), slot(slot), name(std::move(name)) {}
};

struct HirUnary final : HirExpr {
    UnaryOp op;
    HirExprPtr operand;
    HirUnary(Span span, Type type, UnaryOp op, HirExprPtr operand)
        : HirExpr(HirExprKind::Unary, type, span), op(op), operand(std::move(operand)) {}
};

struct HirBinary final : HirExpr {
    BinaryOp op;
    HirExprPtr lhs;
    HirExprPtr rhs;
    HirBinary(Span span, Type type, BinaryOp op, HirExprPtr lhs, HirExprPtr rhs)
        : HirExpr(HirExprKind::Binary, type, span), op(op), lhs(std::move(lhs)), rhs(std::move(rhs)) {}
};

struct HirCall final : HirExpr {
    bool is_builtin = false;
    BuiltinKind builtin = BuiltinKind::Print;
    int function_index = -1;
    std::string callee;
    std::vector<HirExprPtr> args;

    HirCall(Span span, Type type, std::string callee)
        : HirExpr(HirExprKind::Call, type, span), callee(std::move(callee)) {}
};

// ------------------------------------------------------------- HIR statements

struct HirStmt;
using HirStmtPtr = std::unique_ptr<HirStmt>;

enum class HirStmtKind { VarDecl, Assign, If, While, Return, Expr };

struct HirStmt {
    HirStmtKind kind;
    Span span;

    HirStmt(HirStmtKind kind, Span span) : kind(kind), span(span) {}
    virtual ~HirStmt() = default;
    HirStmt(const HirStmt&) = delete;
    HirStmt& operator=(const HirStmt&) = delete;
};

struct HirVarDecl final : HirStmt {
    int slot;
    std::string name;
    Type type;
    HirExprPtr init;

    HirVarDecl(Span span, int slot, std::string name, Type type, HirExprPtr init)
        : HirStmt(HirStmtKind::VarDecl, span),
          slot(slot),
          name(std::move(name)),
          type(type),
          init(std::move(init)) {}
};

struct HirAssign final : HirStmt {
    int slot;
    std::string name;
    HirExprPtr value;

    HirAssign(Span span, int slot, std::string name, HirExprPtr value)
        : HirStmt(HirStmtKind::Assign, span), slot(slot), name(std::move(name)), value(std::move(value)) {}
};

struct HirIf final : HirStmt {
    HirExprPtr cond;
    std::vector<HirStmtPtr> then_body;
    std::vector<HirStmtPtr> else_body;
    bool has_else = false;

    HirIf(Span span, HirExprPtr cond, bool has_else)
        : HirStmt(HirStmtKind::If, span), cond(std::move(cond)), has_else(has_else) {}
};

struct HirWhile final : HirStmt {
    HirExprPtr cond;
    std::vector<HirStmtPtr> body;

    HirWhile(Span span, HirExprPtr cond) : HirStmt(HirStmtKind::While, span), cond(std::move(cond)) {}
};

struct HirReturn final : HirStmt {
    HirExprPtr value; // null for `return`

    HirReturn(Span span, HirExprPtr value) : HirStmt(HirStmtKind::Return, span), value(std::move(value)) {}
};

struct HirExprStmt final : HirStmt {
    HirExprPtr expr;

    HirExprStmt(Span span, HirExprPtr expr) : HirStmt(HirStmtKind::Expr, span), expr(std::move(expr)) {}
};

// ------------------------------------------------------------------ HIR unit

struct LocalInfo {
    std::string name;
    Type type;
    bool is_mutable = false;
    Span span;
};

struct HirParam {
    std::string name;
    Type type;
    Span span;
};

struct HirFunction {
    std::string name;
    Span name_span;
    Span span;
    Type return_type = Type::unit();
    std::vector<HirParam> params;
    std::vector<HirStmtPtr> body;
    int local_count = 0;
    std::vector<LocalInfo> locals; // indexed by slot, for debugging and tooling
};

struct HirProgram {
    std::vector<HirFunction> functions;
    int main_index = -1;
};

} // namespace vela
