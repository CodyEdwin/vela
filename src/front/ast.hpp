#pragma once

#include "common/source.hpp"
#include "ir/operators.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vela {

// ------------------------------------------------------------------ type refs

struct TypeRef {
    Span span;
    std::string name;
    std::vector<TypeRef> args; // e.g. List<Int> has one argument
    bool nullable = false;     // trailing '?' (e.g. String?)
};

struct PackageDecl {
    std::string name; // dotted package name, e.g. "com.example.app"
    std::vector<std::string> parts;
    Span span;
};

struct ImportDecl {
    std::vector<std::string> segments; // dotted path without trailing '*'
    bool wildcard = false;             // true for "import a.b.*;"
    Span span;
};

// ----------------------------------------------------------------- expressions

struct Expr;
using ExprPtr = std::unique_ptr<Expr>;

enum class ExprKind {
    IntLit,
    BoolLit,
    StringLit,
    NullLit,
    Name,
    This,
    Unary,
    Binary,
    Call,
    ListLit,
    Index,
    Member,
    MethodCall,
    Match,
    NonNull,
    Is,
    As,
    Try,
    Lambda,
    CallValue
};

struct Expr {
    ExprKind kind;
    Span span;

    Expr(ExprKind kind, Span span) : kind(kind), span(span) {}
    virtual ~Expr() = default;
    Expr(const Expr&) = delete;
    Expr& operator=(const Expr&) = delete;
};

struct IntLitExpr final : Expr {
    std::int64_t value;
    IntLitExpr(Span span, std::int64_t value) : Expr(ExprKind::IntLit, span), value(value) {}
};

struct BoolLitExpr final : Expr {
    bool value;
    BoolLitExpr(Span span, bool value) : Expr(ExprKind::BoolLit, span), value(value) {}
};

struct StringLitExpr final : Expr {
    std::string value;
    StringLitExpr(Span span, std::string value) : Expr(ExprKind::StringLit, span), value(std::move(value)) {}
};

struct NullLitExpr final : Expr {
    explicit NullLitExpr(Span span) : Expr(ExprKind::NullLit, span) {}
};

struct NonNullExpr final : Expr {
    ExprPtr operand;
    NonNullExpr(Span span, ExprPtr operand)
        : Expr(ExprKind::NonNull, span), operand(std::move(operand)) {}
};

struct TryExpr final : Expr {
    ExprPtr operand;
    TryExpr(Span span, ExprPtr operand)
        : Expr(ExprKind::Try, span), operand(std::move(operand)) {}
};

struct IsExpr final : Expr {
    ExprPtr operand;
    TypeRef type;
    IsExpr(Span span, ExprPtr operand, TypeRef type)
        : Expr(ExprKind::Is, span), operand(std::move(operand)), type(std::move(type)) {}
};

struct AsExpr final : Expr {
    ExprPtr operand;
    TypeRef type;
    AsExpr(Span span, ExprPtr operand, TypeRef type)
        : Expr(ExprKind::As, span), operand(std::move(operand)), type(std::move(type)) {}
};

struct NameExpr final : Expr {
    std::string name;
    NameExpr(Span span, std::string name) : Expr(ExprKind::Name, span), name(std::move(name)) {}
};

struct ThisExpr final : Expr {
    explicit ThisExpr(Span span) : Expr(ExprKind::This, span) {}
};

struct UnaryExpr final : Expr {
    UnaryOp op;
    ExprPtr operand;
    UnaryExpr(Span span, UnaryOp op, ExprPtr operand)
        : Expr(ExprKind::Unary, span), op(op), operand(std::move(operand)) {}
};

struct BinaryExpr final : Expr {
    BinaryOp op;
    ExprPtr lhs;
    ExprPtr rhs;
    BinaryExpr(Span span, BinaryOp op, ExprPtr lhs, ExprPtr rhs)
        : Expr(ExprKind::Binary, span), op(op), lhs(std::move(lhs)), rhs(std::move(rhs)) {}
};

struct CallExpr final : Expr {
    std::string callee;
    Span callee_span;
    std::vector<ExprPtr> args;
    CallExpr(Span span, std::string callee, Span callee_span)
        : Expr(ExprKind::Call, span), callee(std::move(callee)), callee_span(callee_span) {}
};

struct CallValueExpr final : Expr {
    ExprPtr target;
    std::vector<ExprPtr> args;
    CallValueExpr(Span span, ExprPtr target, std::vector<ExprPtr> args)
        : Expr(ExprKind::CallValue, span),
          target(std::move(target)),
          args(std::move(args)) {}
};

struct ListLitExpr final : Expr {
    std::vector<ExprPtr> elements;
    explicit ListLitExpr(Span span) : Expr(ExprKind::ListLit, span) {}
};

struct IndexExpr final : Expr {
    ExprPtr target;
    ExprPtr index;
    IndexExpr(Span span, ExprPtr target, ExprPtr index)
        : Expr(ExprKind::Index, span), target(std::move(target)), index(std::move(index)) {}
};

struct MemberExpr final : Expr {
    ExprPtr receiver;
    std::string name;
    Span name_span;
    MemberExpr(Span span, ExprPtr receiver, std::string name, Span name_span)
        : Expr(ExprKind::Member, span),
          receiver(std::move(receiver)),
          name(std::move(name)),
          name_span(name_span) {}
};

struct MethodCallExpr final : Expr {
    ExprPtr receiver;
    std::string name;
    Span name_span;
    std::vector<ExprPtr> args;
    MethodCallExpr(Span span, ExprPtr receiver, std::string name, Span name_span)
        : Expr(ExprKind::MethodCall, span),
          receiver(std::move(receiver)),
          name(std::move(name)),
          name_span(name_span) {}
};

enum class PatternKind { Wildcard, IntLit, BoolLit, StringLit, EnumValue, Type, Binding, ResultOk, ResultErr };

struct Pattern {
    PatternKind kind = PatternKind::Wildcard;
    Span span;
    std::int64_t int_value = 0;
    bool bool_value = false;
    std::string string_value;
    std::string enum_name;
    std::string value_name;
    std::string type_name;    // Type pattern: class/interface type
    std::string binding_name; // Type/Binding pattern: bound local (or "_")
};

struct MatchArm {
    Pattern pattern;
    ExprPtr guard; // optional `if expr` guard
    ExprPtr value;
    Span span;
};

struct MatchExpr final : Expr {
    ExprPtr scrutinee;
    std::vector<MatchArm> arms;
    explicit MatchExpr(Span span) : Expr(ExprKind::Match, span) {}
};

// ------------------------------------------------------------------ statements

struct Stmt;
using StmtPtr = std::unique_ptr<Stmt>;

enum class StmtKind {
    VarDecl,
    Assign,
    IndexAssign,
    MemberAssign,
    If,
    While,
    For,
    Break,
    Continue,
    Return,
    Expr,
    Block
};

struct Stmt {
    StmtKind kind;
    Span span;

    Stmt(StmtKind kind, Span span) : kind(kind), span(span) {}
    virtual ~Stmt() = default;
    Stmt(const Stmt&) = delete;
    Stmt& operator=(const Stmt&) = delete;
};

struct BlockStmt final : Stmt {
    std::vector<StmtPtr> statements;
    explicit BlockStmt(Span span) : Stmt(StmtKind::Block, span) {}
};

struct VarDeclStmt final : Stmt {
    bool is_final = false; // true = final (immutable), false = mutable
    std::string name;
    Span name_span;
    std::optional<TypeRef> type; // always present under the type-first syntax
    ExprPtr init;

    VarDeclStmt(Span span, bool is_final, std::string name, Span name_span)
        : Stmt(StmtKind::VarDecl, span), is_final(is_final), name(std::move(name)), name_span(name_span) {}
};

struct AssignStmt final : Stmt {
    std::string name;
    Span name_span;
    ExprPtr value;

    AssignStmt(Span span, std::string name, Span name_span, ExprPtr value)
        : Stmt(StmtKind::Assign, span), name(std::move(name)), name_span(name_span), value(std::move(value)) {}
};

struct IndexAssignStmt final : Stmt {
    ExprPtr target; // evaluates to a List value
    ExprPtr index;
    ExprPtr value;

    IndexAssignStmt(Span span, ExprPtr target, ExprPtr index, ExprPtr value)
        : Stmt(StmtKind::IndexAssign, span),
          target(std::move(target)),
          index(std::move(index)),
          value(std::move(value)) {}
};

struct MemberAssignStmt final : Stmt {
    ExprPtr receiver;
    std::string member;
    Span member_span;
    ExprPtr value;

    MemberAssignStmt(Span span, ExprPtr receiver, std::string member, Span member_span, ExprPtr value)
        : Stmt(StmtKind::MemberAssign, span),
          receiver(std::move(receiver)),
          member(std::move(member)),
          member_span(member_span),
          value(std::move(value)) {}
};

struct ForStmt final : Stmt {
    TypeRef var_type;
    std::string name;
    Span name_span;
    bool is_range = false;
    ExprPtr iterable;    // non-range: list expression
    ExprPtr range_start; // range: inclusive lower bound
    ExprPtr range_end;   // range: exclusive upper bound
    std::unique_ptr<BlockStmt> body;

    explicit ForStmt(Span span) : Stmt(StmtKind::For, span) {}
};

struct IfStmt final : Stmt {
    ExprPtr cond;
    std::unique_ptr<BlockStmt> then_block;
    StmtPtr else_branch; // null, BlockStmt, or IfStmt

    IfStmt(Span span, ExprPtr cond, std::unique_ptr<BlockStmt> then_block, StmtPtr else_branch)
        : Stmt(StmtKind::If, span),
          cond(std::move(cond)),
          then_block(std::move(then_block)),
          else_branch(std::move(else_branch)) {}
};

struct WhileStmt final : Stmt {
    ExprPtr cond;
    std::unique_ptr<BlockStmt> body;

    WhileStmt(Span span, ExprPtr cond, std::unique_ptr<BlockStmt> body)
        : Stmt(StmtKind::While, span), cond(std::move(cond)), body(std::move(body)) {}
};

struct BreakStmt final : Stmt {
    explicit BreakStmt(Span span) : Stmt(StmtKind::Break, span) {}
};

struct ContinueStmt final : Stmt {
    explicit ContinueStmt(Span span) : Stmt(StmtKind::Continue, span) {}
};

struct ReturnStmt final : Stmt {
    ExprPtr value; // null for `return`
    ReturnStmt(Span span, ExprPtr value) : Stmt(StmtKind::Return, span), value(std::move(value)) {}
};

struct ExprStmt final : Stmt {
    ExprPtr expr;
    ExprStmt(Span span, ExprPtr expr) : Stmt(StmtKind::Expr, span), expr(std::move(expr)) {}
};

// ------------------------------------------------------------------- functions

struct Param {
    std::string name;
    Span name_span;
    TypeRef type;
    Span span;
};

struct LambdaParam {
    std::string name;
    Span name_span;
    TypeRef type;
    Span span;
};

struct LambdaExpr final : Expr {
    std::vector<LambdaParam> params;
    std::unique_ptr<BlockStmt> body;

    explicit LambdaExpr(Span span) : Expr(ExprKind::Lambda, span) {}
};

struct TestDecl {
    std::string name;
    Span name_span;
    Span span;
    std::unique_ptr<BlockStmt> body;
};

struct FunctionDecl {
    std::string name;
    Span name_span;
    Span span;
    bool is_public = false;  // top-level public export; package-private by default
    bool is_private = false; // member visibility; methods are public by default
    std::vector<std::string> type_params; // top-level generic function type parameters
    std::vector<Param> params;
    std::optional<TypeRef> return_type; // absent means Void
    std::unique_ptr<BlockStmt> body;
};

struct ClassCtorParam {
    bool is_final = false; // final = immutable field, otherwise mutable field
    bool is_private = false;
    std::string name;
    Span name_span;
    TypeRef type;
    Span span;
};

struct ClassFieldDecl {
    Span span;
    bool is_final = false;
    bool is_private = false;
    std::string name;
    Span name_span;
    TypeRef type;
    ExprPtr init;
};

struct InterfaceRef {
    std::string name;
    Span span;
};

struct ClassDecl {
    std::string name;
    Span name_span;
    Span span;
    bool is_public = false;
    bool is_sealed = false;
    std::vector<InterfaceRef> permits;
    std::vector<ClassCtorParam> ctor_params;
    bool has_parent = false;
    std::string parent_name;
    Span parent_span;
    std::vector<ExprPtr> parent_args;
    std::vector<InterfaceRef> interfaces;
    std::vector<ClassFieldDecl> fields;
    std::vector<FunctionDecl> methods;
};

struct InterfaceMethodDecl {
    std::string name;
    Span name_span;
    Span span;
    bool is_private = false; // rejected by sema; interface methods are public
    std::vector<Param> params;
    std::optional<TypeRef> return_type;
    std::unique_ptr<BlockStmt> body; // present for default methods
};

struct InterfaceDecl {
    std::string name;
    Span name_span;
    Span span;
    bool is_public = false;
    bool is_sealed = false;
    std::vector<InterfaceRef> parents;
    std::vector<InterfaceRef> permits;
    std::vector<InterfaceMethodDecl> methods;
};

struct EnumValueDecl {
    std::string name;
    Span name_span;
    Span span;
};

struct EnumDecl {
    std::string name;
    Span name_span;
    Span span;
    bool is_public = false;
    std::vector<EnumValueDecl> values;
};

struct RecordComponent {
    std::string name;
    Span name_span;
    TypeRef type;
    Span span;
};

struct RecordDecl {
    std::string name;
    Span name_span;
    Span span;
    bool is_public = false;
    std::vector<RecordComponent> components;
};

struct Program {
    std::optional<PackageDecl> package;
    std::vector<ImportDecl> imports;
    std::vector<FunctionDecl> functions;
    std::vector<ClassDecl> classes;
    std::vector<InterfaceDecl> interfaces;
    std::vector<EnumDecl> enums;
    std::vector<RecordDecl> records;
    std::vector<TestDecl> tests;
};

} // namespace vela
