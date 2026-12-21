#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "front/ast.hpp"
#include "front/lexer.hpp"
#include "front/parser.hpp"

#include <string>

using namespace vela;
using namespace vela_test;

namespace {

struct Parsed {
    Program program;
    DiagnosticBag diagnostics;
};

Parsed parse_source(const std::string& source) {
    DiagnosticBag bag;
    Lexer lexer(0, source, bag);
    std::vector<Token> tokens = lexer.tokenize();
    Parser parser(tokens, bag);
    Program program = parser.parse_program();
    return Parsed{std::move(program), std::move(bag)};
}

const Expr& return_expr(const Parsed& parsed, std::size_t function_index = 0) {
    const FunctionDecl& function = parsed.program.functions[function_index];
    const Stmt& statement = *function.body->statements[0];
    const auto& ret = static_cast<const ReturnStmt&>(statement);
    return *ret.value;
}

} // namespace

TEST_CASE(parser_hello_world_structure) {
    const Parsed parsed = parse_source("fun main() {\n    println(\"Hello, Vela!\")\n}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.functions.size(), 1U);

    const FunctionDecl& main_fn = parsed.program.functions[0];
    CHECK_EQ(main_fn.name, std::string("main"));
    CHECK(main_fn.params.empty());
    CHECK(!main_fn.return_type.has_value());
    CHECK(main_fn.body != nullptr);
    CHECK_EQ(main_fn.body->statements.size(), 1U);

    const Stmt& statement = *main_fn.body->statements[0];
    CHECK_EQ(statement.kind, StmtKind::Expr);
    const auto& expr_stmt = static_cast<const ExprStmt&>(statement);
    CHECK_EQ(expr_stmt.expr->kind, ExprKind::Call);
    const auto& call = static_cast<const CallExpr&>(*expr_stmt.expr);
    CHECK_EQ(call.callee, std::string("println"));
    CHECK_EQ(call.args.size(), 1U);
    CHECK_EQ(call.args[0]->kind, ExprKind::StringLit);
    CHECK_EQ(static_cast<const StringLitExpr&>(*call.args[0]).value, std::string("Hello, Vela!"));
    CHECK_EQ(call.span.begin, static_cast<std::uint32_t>(std::string("fun main() {\n    ").size()));
    CHECK_EQ(main_fn.span.begin, 0U);
}

TEST_CASE(parser_operator_precedence) {
    const Parsed parsed = parse_source("fun f() -> Int {\n    return 1 + 2 * 3 - 4\n}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.functions.size(), 1U);
    CHECK_EQ(parsed.program.functions[0].return_type->name, std::string("Int"));

    const Expr& root = return_expr(parsed);
    CHECK_EQ(root.kind, ExprKind::Binary);
    const auto& sub = static_cast<const BinaryExpr&>(root);
    CHECK_EQ(sub.op, BinaryOp::Sub);

    CHECK_EQ(sub.lhs->kind, ExprKind::Binary);
    const auto& add = static_cast<const BinaryExpr&>(*sub.lhs);
    CHECK_EQ(add.op, BinaryOp::Add);
    CHECK_EQ(static_cast<const IntLitExpr&>(*add.lhs).value, 1);
    CHECK_EQ(add.rhs->kind, ExprKind::Binary);
    const auto& mul = static_cast<const BinaryExpr&>(*add.rhs);
    CHECK_EQ(mul.op, BinaryOp::Mul);
    CHECK_EQ(static_cast<const IntLitExpr&>(*mul.lhs).value, 2);
    CHECK_EQ(static_cast<const IntLitExpr&>(*mul.rhs).value, 3);
    CHECK_EQ(static_cast<const IntLitExpr&>(*sub.rhs).value, 4);
}

TEST_CASE(parser_parentheses_override_precedence) {
    const Parsed parsed = parse_source("fun f() -> Int {\n    return (1 + 2) * 3\n}\n");
    CHECK(parsed.diagnostics.empty());
    const Expr& root = return_expr(parsed);
    const auto& mul = static_cast<const BinaryExpr&>(root);
    CHECK_EQ(mul.op, BinaryOp::Mul);
    CHECK_EQ(mul.lhs->kind, ExprKind::Binary);
    CHECK_EQ(static_cast<const BinaryExpr&>(*mul.lhs).op, BinaryOp::Add);
    CHECK_EQ(static_cast<const IntLitExpr&>(*mul.rhs).value, 3);
    CHECK_EQ(mul.lhs->span.begin, static_cast<std::uint32_t>(std::string("fun f() -> Int {\n    return ").size()));
}

TEST_CASE(parser_unary_and_logical_precedence) {
    const Parsed parsed =
        parse_source("fun f() -> Bool {\n    return !false || true && !(1 < 2)\n}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& root = static_cast<const BinaryExpr&>(return_expr(parsed));
    CHECK_EQ(root.op, BinaryOp::Or);
    CHECK_EQ(root.lhs->kind, ExprKind::Unary);
    CHECK_EQ(static_cast<const UnaryExpr&>(*root.lhs).op, UnaryOp::Not);
    const auto& and_expr = static_cast<const BinaryExpr&>(*root.rhs);
    CHECK_EQ(and_expr.op, BinaryOp::And);
    CHECK_EQ(and_expr.rhs->kind, ExprKind::Unary);
    const auto& inner_not = static_cast<const UnaryExpr&>(*and_expr.rhs);
    CHECK_EQ(inner_not.op, UnaryOp::Not);
    CHECK_EQ(inner_not.operand->kind, ExprKind::Binary);
    CHECK_EQ(static_cast<const BinaryExpr&>(*inner_not.operand).op, BinaryOp::Lt);

    const Parsed negated = parse_source("fun f() -> Int {\n    return -1 * 2\n}\n");
    CHECK(negated.diagnostics.empty());
    const auto& mul = static_cast<const BinaryExpr&>(return_expr(negated));
    CHECK_EQ(mul.op, BinaryOp::Mul);
    CHECK_EQ(mul.lhs->kind, ExprKind::Unary);
    CHECK_EQ(static_cast<const UnaryExpr&>(*mul.lhs).op, UnaryOp::Neg);
    CHECK_EQ(static_cast<const IntLitExpr&>(*mul.rhs).value, 2);
}

TEST_CASE(parser_var_declarations) {
    const Parsed parsed = parse_source(
        "fun main() {\n"
        "    val x: Int = 1\n"
        "    var y = true\n"
        "    val s: String = \"a\" + \"b\"\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& body = parsed.program.functions[0].body->statements;
    CHECK_EQ(body.size(), 3U);

    const auto& first = static_cast<const VarDeclStmt&>(*body[0]);
    CHECK_EQ(first.kind, StmtKind::VarDecl);
    CHECK(!first.is_var);
    CHECK_EQ(first.name, std::string("x"));
    CHECK(first.type.has_value());
    CHECK_EQ(first.type->name, std::string("Int"));
    CHECK_EQ(static_cast<const IntLitExpr&>(*first.init).value, 1);

    const auto& second = static_cast<const VarDeclStmt&>(*body[1]);
    CHECK(second.is_var);
    CHECK_EQ(second.name, std::string("y"));
    CHECK(!second.type.has_value());
    CHECK_EQ(second.init->kind, ExprKind::BoolLit);
    CHECK(static_cast<const BoolLitExpr&>(*second.init).value);

    const auto& third = static_cast<const VarDeclStmt&>(*body[2]);
    CHECK_EQ(third.type->name, std::string("String"));
    CHECK_EQ(third.init->kind, ExprKind::Binary);
}

TEST_CASE(parser_if_else_if_chain) {
    const Parsed parsed = parse_source(
        "fun f(a: Bool, b: Bool) {\n"
        "    if (a) {\n"
        "        println(1)\n"
        "    } else if (b) {\n"
        "        println(2)\n"
        "    } else {\n"
        "        println(3)\n"
        "    }\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& statements = parsed.program.functions[0].body->statements;
    CHECK_EQ(statements.size(), 1U);
    CHECK_EQ(statements[0]->kind, StmtKind::If);

    const auto& outer = static_cast<const IfStmt&>(*statements[0]);
    CHECK_EQ(outer.cond->kind, ExprKind::Name);
    CHECK_EQ(outer.then_block->statements.size(), 1U);
    CHECK(outer.else_branch != nullptr);
    CHECK_EQ(outer.else_branch->kind, StmtKind::If);

    const auto& inner = static_cast<const IfStmt&>(*outer.else_branch);
    CHECK_EQ(inner.cond->kind, ExprKind::Name);
    CHECK_EQ(static_cast<const NameExpr&>(*inner.cond).name, std::string("b"));
    CHECK(inner.else_branch != nullptr);
    CHECK_EQ(inner.else_branch->kind, StmtKind::Block);
    CHECK_EQ(static_cast<const BlockStmt&>(*inner.else_branch).statements.size(), 1U);
}

TEST_CASE(parser_else_on_next_line) {
    const Parsed parsed = parse_source(
        "fun f(a: Bool) {\n"
        "    if (a) {\n"
        "        println(1)\n"
        "    }\n"
        "    else {\n"
        "        println(2)\n"
        "    }\n"
        "    println(3)\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& statements = parsed.program.functions[0].body->statements;
    CHECK_EQ(statements.size(), 2U);
    CHECK_EQ(statements[0]->kind, StmtKind::If);
    CHECK(static_cast<const IfStmt&>(*statements[0]).else_branch != nullptr);
    CHECK_EQ(statements[1]->kind, StmtKind::Expr);
}

TEST_CASE(parser_while_nested_blocks_and_assignment) {
    const Parsed parsed = parse_source(
        "fun main() {\n"
        "    var i = 0\n"
        "    while (i < 3) {\n"
        "        {\n"
        "            i = i + 1\n"
        "        }\n"
        "    }\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& statements = parsed.program.functions[0].body->statements;
    CHECK_EQ(statements.size(), 2U);
    const auto& loop = static_cast<const WhileStmt&>(*statements[1]);
    CHECK_EQ(loop.kind, StmtKind::While);
    CHECK_EQ(loop.cond->kind, ExprKind::Binary);
    CHECK_EQ(loop.body->statements.size(), 1U);
    CHECK_EQ(loop.body->statements[0]->kind, StmtKind::Block);
    const auto& inner = static_cast<const BlockStmt&>(*loop.body->statements[0]);
    CHECK_EQ(inner.statements.size(), 1U);
    CHECK_EQ(inner.statements[0]->kind, StmtKind::Assign);
    const auto& assign = static_cast<const AssignStmt&>(*inner.statements[0]);
    CHECK_EQ(assign.name, std::string("i"));
    CHECK_EQ(assign.value->kind, ExprKind::Binary);
}

TEST_CASE(parser_calls_with_multiple_arguments) {
    const Parsed parsed =
        parse_source("fun main() {\n    print(\"a\", 1 + 2, helper())\n}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& statement = static_cast<const ExprStmt&>(*parsed.program.functions[0].body->statements[0]);
    const auto& call = static_cast<const CallExpr&>(*statement.expr);
    CHECK_EQ(call.callee, std::string("print"));
    CHECK_EQ(call.args.size(), 3U);
    CHECK_EQ(call.args[0]->kind, ExprKind::StringLit);
    CHECK_EQ(call.args[1]->kind, ExprKind::Binary);
    CHECK_EQ(call.args[2]->kind, ExprKind::Call);
}

TEST_CASE(parser_newlines_inside_calls_and_parentheses) {
    const Parsed parsed = parse_source(
        "fun main() {\n"
        "    println(\n"
        "        (\"a\" +\n"
        "         \"b\")\n"
        "    )\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& statements = parsed.program.functions[0].body->statements;
    CHECK_EQ(statements.size(), 1U);
    const auto& call = static_cast<const CallExpr&>(*static_cast<const ExprStmt&>(*statements[0]).expr);
    CHECK_EQ(call.args.size(), 1U);
    CHECK_EQ(call.args[0]->kind, ExprKind::Binary);
}

TEST_CASE(parser_continuation_after_binary_operator) {
    const Parsed parsed = parse_source("fun main() {\n    val x = 1 +\n        2\n    val y = 3\n}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& statements = parsed.program.functions[0].body->statements;
    CHECK_EQ(statements.size(), 2U);
    const auto& first = static_cast<const VarDeclStmt&>(*statements[0]);
    CHECK_EQ(first.init->kind, ExprKind::Binary);
    const auto& second = static_cast<const VarDeclStmt&>(*statements[1]);
    CHECK_EQ(second.name, std::string("y"));
}

TEST_CASE(parser_return_with_and_without_value) {
    const Parsed parsed = parse_source(
        "fun a() {\n"
        "    return\n"
        "}\n"
        "fun b() {\n"
        "    return 42\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.functions.size(), 2U);
    const auto& a = static_cast<const ReturnStmt&>(*parsed.program.functions[0].body->statements[0]);
    CHECK(a.value == nullptr);
    const auto& b = static_cast<const ReturnStmt&>(*parsed.program.functions[1].body->statements[0]);
    CHECK(b.value != nullptr);
    CHECK_EQ(static_cast<const IntLitExpr&>(*b.value).value, 42);
}

TEST_CASE(parser_semicolon_diagnostic) {
    const Parsed parsed = parse_source("fun main() {\n    val x = 1;\n}\n");
    CHECK(has_diagnostic(parsed.diagnostics, "P006"));
    CHECK(any_message_contains(parsed.diagnostics, "semicolons are not used in Vela"));
    CHECK_EQ(parsed.diagnostics.error_count(), 1U);
    CHECK_EQ(parsed.program.functions.size(), 1U);
    CHECK_EQ(parsed.program.functions[0].body->statements.size(), 1U);
}

TEST_CASE(parser_missing_newline_recovers) {
    const Parsed parsed = parse_source("fun main() {\n    val x = 1 val y = 2\n}\n");
    CHECK_EQ(parsed.diagnostics.error_count(), 1U);
    CHECK(has_diagnostic(parsed.diagnostics, "P006"));
    CHECK_EQ(parsed.program.functions.size(), 1U);
    CHECK_EQ(parsed.program.functions[0].body->statements.size(), 2U);
}

TEST_CASE(parser_missing_closing_brace) {
    const Parsed parsed = parse_source("fun main() {\n    println(\"x\")\n");
    CHECK(has_diagnostic(parsed.diagnostics, "P003"));
    CHECK(any_message_contains(parsed.diagnostics, "expected '}' to close this block"));
    CHECK_EQ(parsed.program.functions.size(), 1U);
    CHECK_EQ(parsed.program.functions[0].body->statements.size(), 1U);
}

TEST_CASE(parser_top_level_error_recovery) {
    const Parsed parsed = parse_source("garbage\nfun good() {\n    val x = 1\n}\n");
    CHECK_EQ(parsed.diagnostics.error_count(), 1U);
    CHECK(has_diagnostic(parsed.diagnostics, "P008"));
    CHECK_EQ(parsed.program.functions.size(), 1U);
    CHECK_EQ(parsed.program.functions[0].name, std::string("good"));
}

TEST_CASE(parser_reserved_keyword_diagnostic) {
    const Parsed parsed = parse_source("fun main() {\n    class\n}\n");
    CHECK_EQ(parsed.diagnostics.error_count(), 1U);
    CHECK(has_diagnostic(parsed.diagnostics, "P007"));
    CHECK(any_message_contains(parsed.diagnostics, "'class' is reserved for a future version of Vela"));
    CHECK_EQ(parsed.program.functions.size(), 1U);
    CHECK(parsed.program.functions[0].body->statements.empty());
}

TEST_CASE(parser_reserved_top_level_keyword) {
    const Parsed parsed = parse_source("record Foo {\n}\nfun main() {\n}\n");
    CHECK_EQ(parsed.diagnostics.error_count(), 1U);
    CHECK(has_diagnostic(parsed.diagnostics, "P007"));
    CHECK(any_message_contains(parsed.diagnostics, "'record' is reserved for a future version of Vela"));
    CHECK_EQ(parsed.program.functions.size(), 1U);
    CHECK_EQ(parsed.program.functions[0].name, std::string("main"));
}

TEST_CASE(parser_invalid_expression_diagnostic) {
    const Parsed parsed = parse_source("fun main() {\n    val x = + 1\n    val y = 2\n}\n");
    CHECK(has_diagnostic(parsed.diagnostics, "P002"));
    CHECK(any_message_contains(parsed.diagnostics, "expected an expression"));
    CHECK_EQ(parsed.program.functions.size(), 1U);
    // The parser recovers at the newline and still sees the next statement.
    CHECK_EQ(parsed.program.functions[0].body->statements.size(), 1U);
    CHECK_EQ(static_cast<const VarDeclStmt&>(*parsed.program.functions[0].body->statements[0]).name,
             std::string("y"));
}

TEST_CASE(parser_interpolated_string_desugars) {
    const Parsed parsed = parse_source(
        "fun main() {\n"
        "    println(\"x={x}, sum={1 + 2}\")\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const std::string source = "fun main() {\n    println(\"x={x}, sum={1 + 2}\")\n}\n";
    const auto& statement =
        static_cast<const ExprStmt&>(*parsed.program.functions[0].body->statements[0]);
    const auto& call = static_cast<const CallExpr&>(*statement.expr);
    CHECK_EQ(call.callee, std::string("println"));
    CHECK_EQ(call.args.size(), 1U);

    // ((("x=" + toString(x)) + ", sum=") + toString(1 + 2))
    const auto& outer = static_cast<const BinaryExpr&>(*call.args[0]);
    CHECK_EQ(outer.op, BinaryOp::Add);
    CHECK_EQ(outer.rhs->kind, ExprKind::Call);
    const auto& sum_call = static_cast<const CallExpr&>(*outer.rhs);
    CHECK_EQ(sum_call.callee, std::string("toString"));
    CHECK_EQ(sum_call.args.size(), 1U);
    CHECK_EQ(sum_call.args[0]->kind, ExprKind::Binary);

    CHECK_EQ(outer.lhs->kind, ExprKind::Binary);
    const auto& left_add = static_cast<const BinaryExpr&>(*outer.lhs);
    CHECK_EQ(left_add.op, BinaryOp::Add);
    CHECK_EQ(left_add.rhs->kind, ExprKind::StringLit);
    CHECK_EQ(static_cast<const StringLitExpr&>(*left_add.rhs).value, std::string(", sum="));

    CHECK_EQ(left_add.lhs->kind, ExprKind::Binary);
    const auto& x_add = static_cast<const BinaryExpr&>(*left_add.lhs);
    CHECK_EQ(x_add.lhs->kind, ExprKind::StringLit);
    CHECK_EQ(static_cast<const StringLitExpr&>(*x_add.lhs).value, std::string("x="));
    CHECK_EQ(x_add.rhs->kind, ExprKind::Call);
    const auto& x_call = static_cast<const CallExpr&>(*x_add.rhs);
    CHECK_EQ(x_call.callee, std::string("toString"));
    CHECK_EQ(x_call.args.size(), 1U);
    CHECK_EQ(x_call.args[0]->kind, ExprKind::Name);
    CHECK_EQ(static_cast<const NameExpr&>(*x_call.args[0]).name, std::string("x"));
    const auto expected_x_offset = static_cast<std::uint32_t>(source.find("{x}") + 1);
    CHECK_EQ(static_cast<const NameExpr&>(*x_call.args[0]).span.begin, expected_x_offset);
}

TEST_CASE(parser_interpolated_single_expression) {
    const Parsed parsed = parse_source("fun main() {\n    println(\"{name}\")\n}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& call = static_cast<const CallExpr&>(*static_cast<const ExprStmt&>(
                                                         *parsed.program.functions[0].body->statements[0])
                                                         .expr);
    CHECK_EQ(call.args.size(), 1U);
    CHECK_EQ(call.args[0]->kind, ExprKind::Call);
    CHECK_EQ(static_cast<const CallExpr&>(*call.args[0]).callee, std::string("toString"));
}

TEST_CASE(parser_interpolated_expression_errors) {
    {
        const Parsed parsed = parse_source("fun main() {\n    println(\"empty: {}\")\n}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P002"));
        CHECK(any_message_contains(parsed.diagnostics, "expected an expression"));
    }
    {
        const Parsed parsed = parse_source("fun main() {\n    println(\"a {1 2}\")\n}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P002"));
        CHECK(any_message_contains(parsed.diagnostics, "in string interpolation"));
    }
}

TEST_CASE(parser_list_types_and_literals) {
    const Parsed parsed = parse_source(
        "fun sum(xs: List<Int>) -> Int {\n"
        "    return xs[0]\n"
        "}\n"
        "fun main() {\n"
        "    val nested: List<List<Int>> = [[1, 2], []]\n"
        "    val xs = [1, 2, 3,]\n"
        "    val first = xs[0]\n"
        "    val chain = nested[0][1]\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const FunctionDecl& sum_fn = parsed.program.functions[0];
    CHECK_EQ(sum_fn.params[0].type.name, std::string("List"));
    CHECK_EQ(sum_fn.params[0].type.args.size(), 1U);
    if (!sum_fn.params[0].type.args.empty()) {
        CHECK_EQ(sum_fn.params[0].type.args[0].name, std::string("Int"));
    }
    const auto& sum_return =
        static_cast<const ReturnStmt&>(*sum_fn.body->statements[0]);
    CHECK_EQ(sum_return.value->kind, ExprKind::Index);

    const auto& main_body = parsed.program.functions[1].body->statements;
    CHECK_EQ(main_body.size(), 4U);

    const auto& nested_decl = static_cast<const VarDeclStmt&>(*main_body[0]);
    CHECK(nested_decl.type.has_value());
    CHECK_EQ(nested_decl.type->name, std::string("List"));
    CHECK_EQ(nested_decl.type->args.size(), 1U);
    if (!nested_decl.type->args.empty()) {
        CHECK_EQ(nested_decl.type->args[0].name, std::string("List"));
        CHECK_EQ(nested_decl.type->args[0].args.size(), 1U);
        CHECK_EQ(nested_decl.type->args[0].args[0].name, std::string("Int"));
    }
    const auto& nested_list = static_cast<const ListLitExpr&>(*nested_decl.init);
    CHECK_EQ(nested_list.elements.size(), 2U);
    CHECK_EQ(nested_list.elements[0]->kind, ExprKind::ListLit);
    CHECK_EQ(nested_list.elements[1]->kind, ExprKind::ListLit);
    CHECK(static_cast<const ListLitExpr&>(*nested_list.elements[1]).elements.empty());

    const auto& xs_decl = static_cast<const VarDeclStmt&>(*main_body[1]);
    const auto& xs_list = static_cast<const ListLitExpr&>(*xs_decl.init);
    CHECK_EQ(xs_list.elements.size(), 3U);

    const auto& first_decl = static_cast<const VarDeclStmt&>(*main_body[2]);
    CHECK_EQ(first_decl.init->kind, ExprKind::Index);
    const auto& chain_decl = static_cast<const VarDeclStmt&>(*main_body[3]);
    CHECK_EQ(chain_decl.init->kind, ExprKind::Index);
    const auto& outer_index = static_cast<const IndexExpr&>(*chain_decl.init);
    CHECK_EQ(outer_index.target->kind, ExprKind::Index);
    CHECK_EQ(outer_index.index->kind, ExprKind::IntLit);
}

TEST_CASE(parser_for_loops) {
    const Parsed parsed = parse_source(
        "fun main() {\n"
        "    for (i in 0..5) {\n"
        "        println(i)\n"
        "    }\n"
        "    for (item in items) {\n"
        "        println(item)\n"
        "    }\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& body = parsed.program.functions[0].body->statements;
    CHECK_EQ(body.size(), 2U);

    const auto& range_loop = static_cast<const ForStmt&>(*body[0]);
    CHECK_EQ(range_loop.kind, StmtKind::For);
    CHECK(range_loop.is_range);
    CHECK_EQ(range_loop.name, std::string("i"));
    CHECK(range_loop.range_start != nullptr);
    CHECK_EQ(range_loop.range_end->kind, ExprKind::IntLit);
    CHECK(range_loop.iterable == nullptr);
    CHECK_EQ(range_loop.body->statements.size(), 1U);

    const auto& list_loop = static_cast<const ForStmt&>(*body[1]);
    CHECK(!list_loop.is_range);
    CHECK_EQ(list_loop.name, std::string("item"));
    CHECK(list_loop.iterable != nullptr);
    CHECK_EQ(list_loop.iterable->kind, ExprKind::Name);
    CHECK(list_loop.range_start == nullptr);
    CHECK(list_loop.range_end == nullptr);
}

TEST_CASE(parser_for_requires_in_and_parens) {
    {
        const Parsed parsed = parse_source("fun main() {\n    for x in 0..3 {\n    }\n}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P001"));
        CHECK(any_message_contains(parsed.diagnostics, "expected '(' after 'for'"));
    }
    {
        const Parsed parsed = parse_source("fun main() {\n    for (x of 0..3) {\n    }\n}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P001"));
        CHECK(any_message_contains(parsed.diagnostics, "expected 'in' after the loop variable"));
    }
}

TEST_CASE(parser_break_and_continue) {
    const Parsed parsed = parse_source(
        "fun main() {\n"
        "    while (true) {\n"
        "        break\n"
        "        continue\n"
        "    }\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& loop = static_cast<const WhileStmt&>(*parsed.program.functions[0].body->statements[0]);
    CHECK_EQ(loop.body->statements.size(), 2U);
    CHECK_EQ(loop.body->statements[0]->kind, StmtKind::Break);
    CHECK_EQ(loop.body->statements[1]->kind, StmtKind::Continue);
}

TEST_CASE(parser_index_assignment_and_invalid_target) {
    {
        const Parsed parsed = parse_source(
            "fun main() {\n"
            "    xs[0] = 1\n"
            "    nested[1][2] = 3\n"
            "}\n");
        CHECK(parsed.diagnostics.empty());
        const auto& body = parsed.program.functions[0].body->statements;
        CHECK_EQ(body.size(), 2U);
        CHECK_EQ(body[0]->kind, StmtKind::IndexAssign);
        const auto& first = static_cast<const IndexAssignStmt&>(*body[0]);
        CHECK_EQ(first.target->kind, ExprKind::Name);
        CHECK_EQ(first.value->kind, ExprKind::IntLit);
        const auto& second = static_cast<const IndexAssignStmt&>(*body[1]);
        CHECK_EQ(second.target->kind, ExprKind::Index);
    }
    {
        const Parsed parsed = parse_source(
            "fun helper() {\n"
            "}\n"
            "fun main() {\n"
            "    helper() = 1\n"
            "    val y = 2\n"
            "}\n");
        CHECK_EQ(parsed.diagnostics.error_count(), 1U);
        CHECK(has_diagnostic(parsed.diagnostics, "P009"));
        CHECK(any_message_contains(parsed.diagnostics, "invalid assignment target"));
        const auto& body = parsed.program.functions[1].body->statements;
        CHECK_EQ(body.size(), 2U);
        CHECK_EQ(static_cast<const VarDeclStmt&>(*body[1]).name, std::string("y"));
    }
}

TEST_CASE(parser_class_declaration) {
    const Parsed parsed = parse_source(
        "class Point(val x: Int, var y: Int) {\n"
        "    var label: String = \"p\"\n"
        "    fun sum() -> Int {\n"
        "        return x + y\n"
        "    }\n"
        "    fun reset() {\n"
        "        y = 0\n"
        "    }\n"
        "}\n"
        "fun main() {\n"
        "    val p = Point(1, 2)\n"
        "    println(p.x)\n"
        "    p.y = 5\n"
        "    println(p.sum())\n"
        "    p.reset()\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.classes.size(), 1U);
    CHECK_EQ(parsed.program.functions.size(), 1U);

    const ClassDecl& point = parsed.program.classes[0];
    CHECK_EQ(point.name, std::string("Point"));
    CHECK_EQ(point.ctor_params.size(), 2U);
    CHECK_EQ(point.ctor_params[0].name, std::string("x"));
    CHECK(!point.ctor_params[0].is_var);
    CHECK_EQ(point.ctor_params[0].type.name, std::string("Int"));
    CHECK_EQ(point.ctor_params[1].name, std::string("y"));
    CHECK(point.ctor_params[1].is_var);
    CHECK_EQ(point.fields.size(), 1U);
    CHECK_EQ(point.fields[0].name, std::string("label"));
    CHECK_EQ(point.fields[0].type.name, std::string("String"));
    CHECK_EQ(point.methods.size(), 2U);
    CHECK_EQ(point.methods[0].name, std::string("sum"));
    CHECK(point.methods[0].return_type.has_value());
    CHECK_EQ(point.methods[1].name, std::string("reset"));
    CHECK(!point.methods[1].return_type.has_value());

    const auto& body = parsed.program.functions[0].body->statements;
    CHECK_EQ(body.size(), 5U);
    const auto& p_decl = static_cast<const VarDeclStmt&>(*body[0]);
    const auto& ctor = static_cast<const CallExpr&>(*p_decl.init);
    CHECK_EQ(ctor.callee, std::string("Point"));
    CHECK_EQ(ctor.args.size(), 2U);

    const auto& print_x = static_cast<const ExprStmt&>(*body[1]);
    const auto& print_call = static_cast<const CallExpr&>(*print_x.expr);
    CHECK_EQ(print_call.args.size(), 1U);
    CHECK_EQ(print_call.args[0]->kind, ExprKind::Member);
    CHECK_EQ(static_cast<const MemberExpr&>(*print_call.args[0]).name, std::string("x"));

    CHECK_EQ(body[2]->kind, StmtKind::MemberAssign);
    const auto& member_assign = static_cast<const MemberAssignStmt&>(*body[2]);
    CHECK_EQ(member_assign.member, std::string("y"));
    CHECK_EQ(member_assign.receiver->kind, ExprKind::Name);

    const auto& print_sum = static_cast<const ExprStmt&>(*body[3]);
    const auto& sum_call = static_cast<const CallExpr&>(*print_sum.expr);
    CHECK_EQ(sum_call.args[0]->kind, ExprKind::MethodCall);
    const auto& method_call = static_cast<const MethodCallExpr&>(*sum_call.args[0]);
    CHECK_EQ(method_call.name, std::string("sum"));
    CHECK_EQ(method_call.receiver->kind, ExprKind::Name);

    CHECK_EQ(body[4]->kind, StmtKind::Expr);
    CHECK_EQ(static_cast<const ExprStmt&>(*body[4]).expr->kind, ExprKind::MethodCall);
}

TEST_CASE(parser_this_chaining_and_trailing_commas) {
    const Parsed parsed = parse_source(
        "class Box {\n"
        "    fun get() -> Box {\n"
        "        return this\n"
        "    }\n"
        "    fun value() -> Int {\n"
        "        return 1\n"
        "    }\n"
        "}\n"
        "fun main() {\n"
        "    val b = Box()\n"
        "    println(b.get().value())\n"
        "    println(b.get(),)\n"
        "    val t = this\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& get_method = parsed.program.classes[0].methods[0];
    const auto& ret = static_cast<const ReturnStmt&>(*get_method.body->statements[0]);
    CHECK_EQ(ret.value->kind, ExprKind::This);

    const auto& main_body = parsed.program.functions[0].body->statements;
    const auto& chain_stmt = static_cast<const ExprStmt&>(*main_body[1]);
    const auto& chain_call = static_cast<const CallExpr&>(*chain_stmt.expr);
    CHECK_EQ(chain_call.args[0]->kind, ExprKind::MethodCall);
    const auto& outer_method = static_cast<const MethodCallExpr&>(*chain_call.args[0]);
    CHECK_EQ(outer_method.name, std::string("value"));
    CHECK_EQ(outer_method.receiver->kind, ExprKind::MethodCall);

    const auto& trailing_call = static_cast<const ExprStmt&>(*main_body[2]);
    CHECK_EQ(static_cast<const CallExpr&>(*trailing_call.expr).args.size(), 1U);
    const auto& this_decl = static_cast<const VarDeclStmt&>(*main_body[3]);
    CHECK_EQ(this_decl.init->kind, ExprKind::This);
}

TEST_CASE(parser_class_member_errors_recover) {
    const Parsed parsed = parse_source(
        "class Broken {\n"
        "    val okay: Int = 1\n"
        "    fun good() {\n"
        "        println(okay)\n"
        "    }\n"
        "    nonsense\n"
        "}\n"
        "fun main() {\n"
        "    println(Broken())\n"
        "}\n");
    CHECK(has_diagnostic(parsed.diagnostics, "P001"));
    CHECK(any_message_contains(parsed.diagnostics, "expected a field or method declaration in class 'Broken'"));
    CHECK_EQ(parsed.program.classes.size(), 1U);
    CHECK_EQ(parsed.program.classes[0].fields.size(), 1U);
    CHECK_EQ(parsed.program.classes[0].methods.size(), 1U);
    CHECK_EQ(parsed.program.functions.size(), 1U);
}

TEST_CASE(parser_interface_and_implements) {
    const Parsed parsed = parse_source(
        "interface Shape {\n"
        "    fun area() -> Int\n"
        "    fun name() -> String\n"
        "    fun reset()\n"
        "}\n"
        "class Rect(val w: Int, val h: Int) implements Shape {\n"
        "    fun area() -> Int {\n"
        "        return w * h\n"
        "    }\n"
        "    fun name() -> String {\n"
        "        return \"rect\"\n"
        "    }\n"
        "    fun reset() {\n"
        "    }\n"
        "}\n"
        "class Empty implements A, B {\n"
        "}\n"
        "fun main() {\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.interfaces.size(), 1U);
    const InterfaceDecl& shape = parsed.program.interfaces[0];
    CHECK_EQ(shape.name, std::string("Shape"));
    CHECK_EQ(shape.methods.size(), 3U);
    CHECK_EQ(shape.methods[0].name, std::string("area"));
    CHECK(shape.methods[0].return_type.has_value());
    CHECK_EQ(shape.methods[0].return_type->name, std::string("Int"));
    CHECK_EQ(shape.methods[1].return_type->name, std::string("String"));
    CHECK(!shape.methods[2].return_type.has_value());

    CHECK_EQ(parsed.program.classes.size(), 2U);
    CHECK_EQ(parsed.program.classes[0].interfaces.size(), 1U);
    CHECK_EQ(parsed.program.classes[0].interfaces[0].name, std::string("Shape"));
    CHECK_EQ(parsed.program.classes[1].interfaces.size(), 2U);
    CHECK_EQ(parsed.program.classes[1].interfaces[1].name, std::string("B"));
}

TEST_CASE(parser_interface_errors_recover) {
    const Parsed parsed = parse_source(
        "interface Broken {\n"
        "    fun good() -> Int\n"
        "    fun bad() -> Int {\n"
        "        return 1\n"
        "    }\n"
        "    var field: Int = 1\n"
        "}\n"
        "fun main() {\n"
        "}\n");
    CHECK(has_diagnostic(parsed.diagnostics, "P001"));
    CHECK(any_message_contains(parsed.diagnostics, "interface methods cannot have a body"));
    CHECK(any_message_contains(parsed.diagnostics, "expected a method declaration in interface 'Broken'"));
    CHECK_EQ(parsed.program.interfaces.size(), 1U);
    CHECK_EQ(parsed.program.interfaces[0].methods.size(), 2U);
    CHECK_EQ(parsed.program.functions.size(), 1U);
}

TEST_CASE(parser_multiple_functions_on_separate_lines) {
    const Parsed parsed = parse_source(
        "fun a() -> Int {\n    return 1\n}\n"
        "\n"
        "// comment between functions\n"
        "fun b(x: String, y: Bool) -> Void {\n    return\n}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.functions.size(), 2U);
    CHECK_EQ(parsed.program.functions[1].params.size(), 2U);
    CHECK_EQ(parsed.program.functions[1].params[0].name, std::string("x"));
    CHECK_EQ(parsed.program.functions[1].params[0].type.name, std::string("String"));
    CHECK_EQ(parsed.program.functions[1].params[1].type.name, std::string("Bool"));
    CHECK(parsed.program.functions[1].return_type.has_value());
    CHECK_EQ(parsed.program.functions[1].return_type->name, std::string("Void"));
}
