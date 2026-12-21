#pragma once

#include "common/source.hpp"
#include "ir/builtins.hpp"
#include "ir/operators.hpp"
#include "ir/type.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace vela {

// ---------------------------------------------------------------- HIR nodes
// Typed, name-resolved intermediate representation produced by sema. Every
// variable reference is a resolved frame slot; every call is resolved to a
// function index or a builtin.

struct HirExpr;
using HirExprPtr = std::unique_ptr<HirExpr>;

enum class HirExprKind {
    Error,
    IntLit,
    BoolLit,
    StringLit,
    NullLit,
    Local,
    Unary,
    Binary,
    Call,
    ListLit,
    Index,
    NewObject,
    FieldGet,
    EnumValue,
    Match,
    NonNull,
    Is,
    As,
    ResultConstruct,
    Try,
    Lambda,
    CallValue
};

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

struct HirNullLit final : HirExpr {
    explicit HirNullLit(Span span) : HirExpr(HirExprKind::NullLit, Type::null_type(), span) {}
};

struct HirNonNull final : HirExpr {
    HirExprPtr operand;
    HirNonNull(Span span, Type type, HirExprPtr operand)
        : HirExpr(HirExprKind::NonNull, type, span), operand(std::move(operand)) {}
};

struct HirIsTest final : HirExpr {
    HirExprPtr operand;
    int target_kind = 0; // 0 class/record, 1 interface, 2 enum
    int target_index = -1;
    HirIsTest(Span span, HirExprPtr operand, int target_kind, int target_index)
        : HirExpr(HirExprKind::Is, Type::bool_type(), span),
          operand(std::move(operand)),
          target_kind(target_kind),
          target_index(target_index) {}
};

struct HirLambda final : HirExpr {
    int function_index = -1;
    std::vector<int> capture_slots; // outer frame slots captured by value, in param order
    HirLambda(Span span, Type type, int function_index, std::vector<int> capture_slots)
        : HirExpr(HirExprKind::Lambda, type, span),
          function_index(function_index),
          capture_slots(std::move(capture_slots)) {}
};

struct HirCallValue final : HirExpr {
    HirExprPtr callee;
    std::vector<HirExprPtr> args;
    HirCallValue(Span span, Type type, HirExprPtr callee, std::vector<HirExprPtr> args)
        : HirExpr(HirExprKind::CallValue, type, span),
          callee(std::move(callee)),
          args(std::move(args)) {}
};

struct HirResultConstruct final : HirExpr {
    bool is_ok = true;
    HirExprPtr payload;
    HirResultConstruct(Span span, Type type, bool is_ok, HirExprPtr payload)
        : HirExpr(HirExprKind::ResultConstruct, type, span),
          is_ok(is_ok),
          payload(std::move(payload)) {}
};

struct HirTry final : HirExpr {
    HirExprPtr operand;
    HirTry(Span span, Type type, HirExprPtr operand)
        : HirExpr(HirExprKind::Try, type, span), operand(std::move(operand)) {}
};

struct HirAsCast final : HirExpr {
    HirExprPtr operand;
    int target_kind = 0;
    int target_index = -1;
    HirAsCast(Span span, Type result_type, HirExprPtr operand, int target_kind,
              int target_index)
        : HirExpr(HirExprKind::As, result_type, span),
          operand(std::move(operand)),
          target_kind(target_kind),
          target_index(target_index) {}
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
    bool virtual_dispatch = false; // interface method call via dynamic dispatch
    BuiltinKind builtin = BuiltinKind::Print;
    int function_index = -1;
    std::string callee;
    std::vector<HirExprPtr> args;

    HirCall(Span span, Type type, std::string callee)
        : HirExpr(HirExprKind::Call, type, span), callee(std::move(callee)) {}
};

struct HirListLit final : HirExpr {
    std::vector<HirExprPtr> elements;
    HirListLit(Span span, Type type, std::vector<HirExprPtr> elements)
        : HirExpr(HirExprKind::ListLit, type, span), elements(std::move(elements)) {}
};

struct HirIndex final : HirExpr {
    HirExprPtr target;
    HirExprPtr index;

    HirIndex(Span span, Type type, HirExprPtr target, HirExprPtr index)
        : HirExpr(HirExprKind::Index, type, span),
          target(std::move(target)),
          index(std::move(index)) {}
};

struct HirNewObject final : HirExpr {
    int class_index = -1;
    std::vector<HirExprPtr> args;

    HirNewObject(Span span, Type type, int class_index, std::vector<HirExprPtr> args)
        : HirExpr(HirExprKind::NewObject, type, span),
          class_index(class_index),
          args(std::move(args)) {}
};

struct HirFieldGet final : HirExpr {
    HirExprPtr receiver;
    int field_index = -1;
    std::string field_name;

    HirFieldGet(Span span, Type type, HirExprPtr receiver, int field_index, std::string field_name)
        : HirExpr(HirExprKind::FieldGet, type, span),
          receiver(std::move(receiver)),
          field_index(field_index),
          field_name(std::move(field_name)) {}
};

struct HirEnumValue final : HirExpr {
    int enum_index = -1;
    int value_index = -1;
    std::string enum_name;
    std::string value_name;

    HirEnumValue(Span span, Type type, int enum_index, int value_index, std::string enum_name,
                 std::string value_name)
        : HirExpr(HirExprKind::EnumValue, type, span),
          enum_index(enum_index),
          value_index(value_index),
          enum_name(std::move(enum_name)),
          value_name(std::move(value_name)) {}
};

struct HirPattern {
    enum class Kind {
        Wildcard,
        IntLit,
        BoolLit,
        StringLit,
        EnumValue,
        Type,
        Binding,
        ResultOk,
        ResultErr
    };

    Kind kind = Kind::Wildcard;
    Span span;
    std::int64_t int_value = 0;
    bool bool_value = false;
    std::string string_value;
    int enum_index = -1;
    int value_index = -1;
    bool is_interface = false; // Type pattern: target_index is an interface id
    int target_index = -1;     // Type pattern: class id or interface id
    int binding_slot = -1;     // Type/Binding pattern: local slot receiving the value
};

struct HirMatchArm {
    HirPattern pattern;
    HirExprPtr guard; // optional Bool guard evaluated after pattern/binding match
    HirExprPtr value;
    Span span;
};

struct HirMatch final : HirExpr {
    HirExprPtr scrutinee;
    std::vector<HirMatchArm> arms;
    int scrutinee_slot = -1;

    HirMatch(Span span, Type type, HirExprPtr scrutinee, int scrutinee_slot)
        : HirExpr(HirExprKind::Match, type, span),
          scrutinee(std::move(scrutinee)),
          scrutinee_slot(scrutinee_slot) {}
};

// ------------------------------------------------------------- HIR statements

struct HirStmt;
using HirStmtPtr = std::unique_ptr<HirStmt>;

enum class HirStmtKind {
    VarDecl,
    Assign,
    IndexAssign,
    FieldSet,
    If,
    While,
    For,
    Break,
    Continue,
    Return,
    Expr
};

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

struct HirIndexAssign final : HirStmt {
    HirExprPtr target;
    HirExprPtr index;
    HirExprPtr value;

    HirIndexAssign(Span span, HirExprPtr target, HirExprPtr index, HirExprPtr value)
        : HirStmt(HirStmtKind::IndexAssign, span),
          target(std::move(target)),
          index(std::move(index)),
          value(std::move(value)) {}
};

struct HirFieldSet final : HirStmt {
    HirExprPtr receiver;
    int field_index = -1;
    std::string field_name;
    HirExprPtr value;

    HirFieldSet(Span span, HirExprPtr receiver, int field_index, std::string field_name,
                HirExprPtr value)
        : HirStmt(HirStmtKind::FieldSet, span),
          receiver(std::move(receiver)),
          field_index(field_index),
          field_name(std::move(field_name)),
          value(std::move(value)) {}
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

// A for-in loop lowered to explicit slots:
//   Range: i = start; end_slot = end; while (i < end_slot) { body; i = i + 1 }
//   List:  iterable_slot = iterable; index_slot = 0;
//          while (index_slot < len(iterable_slot)) {
//              loop_slot = iterable_slot[index_slot]; body; index_slot = index_slot + 1
//          }
struct HirFor final : HirStmt {
    enum class Mode { Range, List };

    Mode mode = Mode::Range;
    int loop_slot = -1;
    int end_slot = -1;
    int iterable_slot = -1;
    int index_slot = -1;
    HirExprPtr start; // range start or list expression
    HirExprPtr end;   // range end (Range mode only)
    std::vector<HirStmtPtr> body;

    HirFor(Span span, Mode mode, int loop_slot)
        : HirStmt(HirStmtKind::For, span), mode(mode), loop_slot(loop_slot) {}
};

struct HirBreak final : HirStmt {
    explicit HirBreak(Span span) : HirStmt(HirStmtKind::Break, span) {}
};

struct HirContinue final : HirStmt {
    explicit HirContinue(Span span) : HirStmt(HirStmtKind::Continue, span) {}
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
    int capture_count = 0; // adapted function: leading params are captured closure values
    std::vector<LocalInfo> locals; // indexed by slot, for debugging and tooling
};

struct HirClassInfo {
    std::string name;
    bool is_record = false;
    int parent_index = -1;
    int field_count = 0; // total fields including inherited ones
    int ctor_arity = 0;  // own constructor parameters
    int ctor_function_index = -1;
    std::vector<int> interface_ids; // all interfaces implemented transitively (ids into interfaces_)
    // Own methods: (name, function index). Used to build virtual dispatch tables.
    std::vector<std::pair<std::string, int>> methods;
    // Interface default implementations inherited by this class when no class
    // method in its inheritance chain provides the method.
    std::vector<std::pair<std::string, int>> default_methods;
};

struct HirEnumInfo {
    std::string name;
    std::vector<std::string> values;
};

struct HirTest {
    std::string name;
    int function_index = -1;
    Span span;
};

struct HirProgram {
    std::vector<HirFunction> functions;
    std::vector<HirTest> tests;
    std::vector<HirClassInfo> classes;
    std::vector<HirEnumInfo> enums;
    std::vector<std::string> interface_methods;
    int interface_count = 0;
    int main_index = -1;
};

} // namespace vela
