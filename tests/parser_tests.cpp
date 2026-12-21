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
    const Parsed parsed = parse_source("Void main() {\n    println(\"Hello, Vela!\");\n}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.functions.size(), 1U);

    const FunctionDecl& main_fn = parsed.program.functions[0];
    CHECK_EQ(main_fn.name, std::string("main"));
    CHECK(main_fn.params.empty());
    CHECK(main_fn.return_type.has_value());
    CHECK_EQ(main_fn.return_type->name, std::string("Void"));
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
    CHECK_EQ(main_fn.span.begin, 0U);
}

TEST_CASE(parser_operator_precedence) {
    const Parsed parsed = parse_source("Int f() {\n    return 1 + 2 * 3 - 4;\n}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.functions.size(), 1U);
    CHECK_EQ(parsed.program.functions[0].return_type->name, std::string("Int"));

    const Expr& root = return_expr(parsed);
    CHECK_EQ(root.kind, ExprKind::Binary);
    const auto& sub = static_cast<const BinaryExpr&>(root);
    CHECK_EQ(sub.op, BinaryOp::Sub);

    const auto& add = static_cast<const BinaryExpr&>(*sub.lhs);
    CHECK_EQ(add.op, BinaryOp::Add);
    CHECK_EQ(static_cast<const IntLitExpr&>(*add.lhs).value, 1);
    const auto& mul = static_cast<const BinaryExpr&>(*add.rhs);
    CHECK_EQ(mul.op, BinaryOp::Mul);
    CHECK_EQ(static_cast<const IntLitExpr&>(*mul.lhs).value, 2);
    CHECK_EQ(static_cast<const IntLitExpr&>(*mul.rhs).value, 3);
    CHECK_EQ(static_cast<const IntLitExpr&>(*sub.rhs).value, 4);
}

TEST_CASE(parser_parentheses_override_precedence) {
    const Parsed parsed = parse_source("Int f() {\n    return (1 + 2) * 3;\n}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& mul = static_cast<const BinaryExpr&>(return_expr(parsed));
    CHECK_EQ(mul.op, BinaryOp::Mul);
    CHECK_EQ(static_cast<const BinaryExpr&>(*mul.lhs).op, BinaryOp::Add);
    CHECK_EQ(static_cast<const IntLitExpr&>(*mul.rhs).value, 3);
}

TEST_CASE(parser_unary_and_logical_precedence) {
    const Parsed parsed = parse_source("Bool f() {\n    return !false || true && !(1 < 2);\n}\n");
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

    const Parsed negated = parse_source("Int f() {\n    return -1 * 2;\n}\n");
    CHECK(negated.diagnostics.empty());
    const auto& mul = static_cast<const BinaryExpr&>(return_expr(negated));
    CHECK_EQ(mul.op, BinaryOp::Mul);
    CHECK_EQ(mul.lhs->kind, ExprKind::Unary);
    CHECK_EQ(static_cast<const UnaryExpr&>(*mul.lhs).op, UnaryOp::Neg);
    CHECK_EQ(static_cast<const IntLitExpr&>(*mul.rhs).value, 2);
}

TEST_CASE(parser_typed_declarations) {
    const Parsed parsed = parse_source(
        "Void main() {\n"
        "    final Int x = 1;\n"
        "    Int y = 2;\n"
        "    List<Int> values = [x, y];\n"
        "    var z = 3;\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& body = parsed.program.functions[0].body->statements;
    CHECK_EQ(body.size(), 4U);

    const auto& first = static_cast<const VarDeclStmt&>(*body[0]);
    CHECK_EQ(first.kind, StmtKind::VarDecl);
    CHECK(first.is_final);
    CHECK_EQ(first.name, std::string("x"));
    CHECK(first.type.has_value());
    CHECK_EQ(first.type->name, std::string("Int"));
    CHECK_EQ(static_cast<const IntLitExpr&>(*first.init).value, 1);

    const auto& second = static_cast<const VarDeclStmt&>(*body[1]);
    CHECK(!second.is_final);
    CHECK_EQ(second.name, std::string("y"));
    CHECK_EQ(second.type->name, std::string("Int"));

    const auto& third = static_cast<const VarDeclStmt&>(*body[2]);
    CHECK_EQ(third.type->name, std::string("List"));
    CHECK_EQ(third.type->args.size(), 1U);
    CHECK_EQ(third.init->kind, ExprKind::ListLit);
    CHECK_EQ(static_cast<const ListLitExpr&>(*third.init).elements.size(), 2U);

    // `var` is no longer a keyword; it is just a type name followed by a name.
    const auto& fourth = static_cast<const VarDeclStmt&>(*body[3]);
    CHECK_EQ(fourth.type->name, std::string("var"));
    CHECK_EQ(fourth.name, std::string("z"));
}

TEST_CASE(parser_if_else_if_chain) {
    const Parsed parsed = parse_source(
        "Void f(Bool a, Bool b) {\n"
        "    if (a) {\n"
        "        println(1);\n"
        "    } else if (b) {\n"
        "        println(2);\n"
        "    } else {\n"
        "        println(3);\n"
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

TEST_CASE(parser_while_nested_blocks_and_assignment) {
    const Parsed parsed = parse_source(
        "Void main() {\n"
        "    Int i = 0;\n"
        "    while (i < 3) {\n"
        "        {\n"
        "            i = i + 1;\n"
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
    const auto& assign = static_cast<const AssignStmt&>(*inner.statements[0]);
    CHECK_EQ(assign.name, std::string("i"));
    CHECK_EQ(assign.value->kind, ExprKind::Binary);
}

TEST_CASE(parser_typed_for_loops) {
    const Parsed parsed = parse_source(
        "Void main() {\n"
        "    for (Int i in 0..5) {\n"
        "        println(i);\n"
        "    }\n"
        "    for (Item item in items) {\n"
        "        println(item);\n"
        "    }\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& body = parsed.program.functions[0].body->statements;
    CHECK_EQ(body.size(), 2U);

    const auto& range_loop = static_cast<const ForStmt&>(*body[0]);
    CHECK_EQ(range_loop.kind, StmtKind::For);
    CHECK(range_loop.is_range);
    CHECK_EQ(range_loop.var_type.name, std::string("Int"));
    CHECK_EQ(range_loop.name, std::string("i"));
    CHECK_EQ(range_loop.range_end->kind, ExprKind::IntLit);
    CHECK(range_loop.iterable == nullptr);
    CHECK_EQ(range_loop.body->statements.size(), 1U);

    const auto& list_loop = static_cast<const ForStmt&>(*body[1]);
    CHECK(!list_loop.is_range);
    CHECK_EQ(list_loop.var_type.name, std::string("Item"));
    CHECK_EQ(list_loop.name, std::string("item"));
    CHECK_EQ(list_loop.iterable->kind, ExprKind::Name);
    CHECK(list_loop.range_start == nullptr);
    CHECK(list_loop.range_end == nullptr);
}

TEST_CASE(parser_for_errors) {
    {
        const Parsed parsed = parse_source("Void main() {\n    for i in 0..3 {\n    }\n}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P001"));
        CHECK(any_message_contains(parsed.diagnostics, "expected '(' after 'for'"));
    }
    {
        const Parsed parsed = parse_source("Void main() {\n    for (Int i of 0..3) {\n    }\n}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P001"));
        CHECK(any_message_contains(parsed.diagnostics, "expected 'in' after the loop variable"));
    }
    {
        // Loop variables require an explicit type.
        const Parsed parsed = parse_source("Void main() {\n    for (i in 0..3) {\n    }\n}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P001"));
        CHECK(any_message_contains(parsed.diagnostics, "expected a loop variable name"));
    }
}

TEST_CASE(parser_break_and_continue) {
    const Parsed parsed = parse_source(
        "Void main() {\n"
        "    while (true) {\n"
        "        break;\n"
        "        continue;\n"
        "    }\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& loop = static_cast<const WhileStmt&>(*parsed.program.functions[0].body->statements[0]);
    CHECK_EQ(loop.body->statements.size(), 2U);
    CHECK_EQ(loop.body->statements[0]->kind, StmtKind::Break);
    CHECK_EQ(loop.body->statements[1]->kind, StmtKind::Continue);
}

TEST_CASE(parser_calls_with_multiple_arguments) {
    const Parsed parsed = parse_source("Void main() {\n    print(\"a\", 1 + 2, helper());\n}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& statement = static_cast<const ExprStmt&>(*parsed.program.functions[0].body->statements[0]);
    const auto& call = static_cast<const CallExpr&>(*statement.expr);
    CHECK_EQ(call.callee, std::string("print"));
    CHECK_EQ(call.args.size(), 3U);
    CHECK_EQ(call.args[0]->kind, ExprKind::StringLit);
    CHECK_EQ(call.args[1]->kind, ExprKind::Binary);
    CHECK_EQ(call.args[2]->kind, ExprKind::Call);
}

TEST_CASE(parser_expressions_span_lines_and_semicolons_separate_statements) {
    const Parsed parsed = parse_source(
        "Void main() {\n"
        "    Int a = 1; Int b = 2;\n"
        "    Int c = a +\n"
        "        b;\n"
        "    println(\n"
        "        (\"a\" +\n"
        "         \"b\")\n"
        "    );\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& body = parsed.program.functions[0].body->statements;
    CHECK_EQ(body.size(), 4U);
    CHECK_EQ(static_cast<const VarDeclStmt&>(*body[0]).name, std::string("a"));
    CHECK_EQ(static_cast<const VarDeclStmt&>(*body[1]).name, std::string("b"));
    const auto& c_decl = static_cast<const VarDeclStmt&>(*body[2]);
    CHECK_EQ(c_decl.init->kind, ExprKind::Binary);
    const auto& call = static_cast<const CallExpr&>(*static_cast<const ExprStmt&>(*body[3]).expr);
    CHECK_EQ(call.args.size(), 1U);
    CHECK_EQ(call.args[0]->kind, ExprKind::Binary);
}

TEST_CASE(parser_return_with_and_without_value) {
    const Parsed parsed = parse_source(
        "Void a() {\n"
        "    return;\n"
        "}\n"
        "Int b() {\n"
        "    return 42;\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.functions.size(), 2U);
    const auto& a = static_cast<const ReturnStmt&>(*parsed.program.functions[0].body->statements[0]);
    CHECK(a.value == nullptr);
    const auto& b = static_cast<const ReturnStmt&>(*parsed.program.functions[1].body->statements[0]);
    CHECK(b.value != nullptr);
    CHECK_EQ(static_cast<const IntLitExpr&>(*b.value).value, 42);
}

TEST_CASE(parser_semicolon_required) {
    const Parsed parsed = parse_source("Void main() {\n    Int x = 1\n}\n");
    CHECK_EQ(parsed.diagnostics.error_count(), 1U);
    CHECK(has_diagnostic(parsed.diagnostics, "P006"));
    CHECK(any_message_contains(parsed.diagnostics, "expected ';' after statement"));
    CHECK_EQ(parsed.program.functions.size(), 1U);
    CHECK_EQ(parsed.program.functions[0].body->statements.size(), 1U);
}

TEST_CASE(parser_missing_semicolon_recovers) {
    const Parsed parsed = parse_source("Void main() {\n    Int x = 1 Int y = 2;\n}\n");
    CHECK_EQ(parsed.diagnostics.error_count(), 1U);
    CHECK(has_diagnostic(parsed.diagnostics, "P006"));
    CHECK_EQ(parsed.program.functions.size(), 1U);
    CHECK_EQ(parsed.program.functions[0].body->statements.size(), 2U);
}

TEST_CASE(parser_missing_closing_brace) {
    const Parsed parsed = parse_source("Void main() {\n    println(\"x\");\n");
    CHECK(has_diagnostic(parsed.diagnostics, "P003"));
    CHECK(any_message_contains(parsed.diagnostics, "expected '}' to close this block"));
    CHECK_EQ(parsed.program.functions.size(), 1U);
    CHECK_EQ(parsed.program.functions[0].body->statements.size(), 1U);
}

TEST_CASE(parser_top_level_error_recovery) {
    const Parsed parsed = parse_source("123\nVoid good() {\n    Int x = 1;\n}\n");
    CHECK_EQ(parsed.diagnostics.error_count(), 1U);
    CHECK(has_diagnostic(parsed.diagnostics, "P008"));
    CHECK_EQ(parsed.program.functions.size(), 1U);
    CHECK_EQ(parsed.program.functions[0].name, std::string("good"));
}

TEST_CASE(parser_reserved_keyword_diagnostics) {
    {
        const Parsed parsed = parse_source("Void main() {\n    module;\n}\n");
        CHECK_EQ(parsed.diagnostics.error_count(), 1U);
        CHECK(has_diagnostic(parsed.diagnostics, "P007"));
        CHECK(any_message_contains(parsed.diagnostics, "'module' is reserved for a future version of Vela"));
        CHECK(parsed.program.functions[0].body->statements.empty());
    }
    {
        const Parsed parsed = parse_source("module Thing;\nVoid main() {\n}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P007"));
        CHECK(any_message_contains(parsed.diagnostics, "'module' is reserved"));
        CHECK_EQ(parsed.program.functions.size(), 1U);
        CHECK_EQ(parsed.program.functions[0].name, std::string("main"));
    }
}

TEST_CASE(parser_invalid_expression_diagnostic) {
    const Parsed parsed = parse_source("Void main() {\n    Int x = + 1;\n    Int y = 2;\n}\n");
    CHECK(has_diagnostic(parsed.diagnostics, "P002"));
    CHECK(any_message_contains(parsed.diagnostics, "expected an expression"));
    CHECK_EQ(parsed.program.functions.size(), 1U);
    CHECK_EQ(parsed.program.functions[0].body->statements.size(), 1U);
    CHECK_EQ(static_cast<const VarDeclStmt&>(*parsed.program.functions[0].body->statements[0]).name,
             std::string("y"));
}

TEST_CASE(parser_list_types_literals_and_indexing) {
    const Parsed parsed = parse_source(
        "Int sum(List<Int> xs) {\n"
        "    return xs[0];\n"
        "}\n"
        "Void main() {\n"
        "    List<List<Int>> nested = [[1, 2], []];\n"
        "    List<Int> xs = [1, 2, 3,];\n"
        "    Int first = xs[0];\n"
        "    Int chain = nested[0][1];\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const FunctionDecl& sum_fn = parsed.program.functions[0];
    CHECK_EQ(sum_fn.params[0].type.name, std::string("List"));
    CHECK_EQ(sum_fn.params[0].type.args.size(), 1U);
    CHECK_EQ(sum_fn.params[0].type.args[0].name, std::string("Int"));
    const auto& sum_return = static_cast<const ReturnStmt&>(*sum_fn.body->statements[0]);
    CHECK_EQ(sum_return.value->kind, ExprKind::Index);

    const auto& main_body = parsed.program.functions[1].body->statements;
    CHECK_EQ(main_body.size(), 4U);
    const auto& nested_decl = static_cast<const VarDeclStmt&>(*main_body[0]);
    CHECK_EQ(nested_decl.type->name, std::string("List"));
    CHECK_EQ(nested_decl.type->args.size(), 1U);
    CHECK_EQ(nested_decl.type->args[0].name, std::string("List"));
    CHECK_EQ(nested_decl.type->args[0].args[0].name, std::string("Int"));
    const auto& nested_list = static_cast<const ListLitExpr&>(*nested_decl.init);
    CHECK_EQ(nested_list.elements.size(), 2U);
    CHECK(static_cast<const ListLitExpr&>(*nested_list.elements[1]).elements.empty());

    const auto& xs_decl = static_cast<const VarDeclStmt&>(*main_body[1]);
    CHECK_EQ(static_cast<const ListLitExpr&>(*xs_decl.init).elements.size(), 3U);

    const auto& chain_decl = static_cast<const VarDeclStmt&>(*main_body[3]);
    const auto& outer_index = static_cast<const IndexExpr&>(*chain_decl.init);
    CHECK_EQ(outer_index.target->kind, ExprKind::Index);
}

TEST_CASE(parser_member_access_chaining_this_and_trailing_commas) {
    const Parsed parsed = parse_source(
        "class Box {\n"
        "    Int value = 1;\n"
        "    Box self() {\n"
        "        return this;\n"
        "    }\n"
        "    Int get() {\n"
        "        return value;\n"
        "    }\n"
        "}\n"
        "Void main() {\n"
        "    Box b = Box();\n"
        "    println(b.self().get(),);\n"
        "    b.value = 5;\n"
        "    Box t = this;\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& self_method = parsed.program.classes[0].methods[0];
    const auto& ret = static_cast<const ReturnStmt&>(*self_method.body->statements[0]);
    CHECK_EQ(ret.value->kind, ExprKind::This);

    const auto& main_body = parsed.program.functions[0].body->statements;
    const auto& chain_call = static_cast<const CallExpr&>(*static_cast<const ExprStmt&>(*main_body[1]).expr);
    CHECK_EQ(chain_call.args.size(), 1U);
    CHECK_EQ(chain_call.args[0]->kind, ExprKind::MethodCall);
    const auto& outer_method = static_cast<const MethodCallExpr&>(*chain_call.args[0]);
    CHECK_EQ(outer_method.name, std::string("get"));
    CHECK_EQ(outer_method.receiver->kind, ExprKind::MethodCall);
    CHECK_EQ(main_body[2]->kind, StmtKind::MemberAssign);
    const auto& this_decl = static_cast<const VarDeclStmt&>(*main_body[3]);
    CHECK_EQ(this_decl.init->kind, ExprKind::This);
}

TEST_CASE(parser_index_and_member_assignment_targets) {
    {
        const Parsed parsed = parse_source(
            "Void main() {\n"
            "    xs[0] = 1;\n"
            "    nested[1][2] = 3;\n"
            "    point.x = 4;\n"
            "}\n");
        CHECK(parsed.diagnostics.empty());
        const auto& body = parsed.program.functions[0].body->statements;
        CHECK_EQ(body.size(), 3U);
        CHECK_EQ(body[0]->kind, StmtKind::IndexAssign);
        const auto& second = static_cast<const IndexAssignStmt&>(*body[1]);
        CHECK_EQ(second.target->kind, ExprKind::Index);
        CHECK_EQ(body[2]->kind, StmtKind::MemberAssign);
    }
    {
        const Parsed parsed = parse_source(
            "Void helper() {\n"
            "}\n"
            "Void main() {\n"
            "    helper() = 1;\n"
            "    Int y = 2;\n"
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
        "class Point(final Int x, Int y) {\n"
        "    String label = \"p\";\n"
        "    Int sum() {\n"
        "        return x + y;\n"
        "    }\n"
        "    Void reset() {\n"
        "        y = 0;\n"
        "    }\n"
        "}\n"
        "Void main() {\n"
        "    Point p = Point(1, 2);\n"
        "    println(p.x);\n"
        "    p.y = 5;\n"
        "    println(p.sum());\n"
        "    p.reset();\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.classes.size(), 1U);
    CHECK_EQ(parsed.program.functions.size(), 1U);

    const ClassDecl& point = parsed.program.classes[0];
    CHECK_EQ(point.name, std::string("Point"));
    CHECK_EQ(point.ctor_params.size(), 2U);
    CHECK_EQ(point.ctor_params[0].name, std::string("x"));
    CHECK(point.ctor_params[0].is_final);
    CHECK_EQ(point.ctor_params[0].type.name, std::string("Int"));
    CHECK_EQ(point.ctor_params[1].name, std::string("y"));
    CHECK(!point.ctor_params[1].is_final);
    CHECK_EQ(point.fields.size(), 1U);
    CHECK_EQ(point.fields[0].name, std::string("label"));
    CHECK_EQ(point.fields[0].type.name, std::string("String"));
    CHECK(!point.fields[0].is_final);
    CHECK_EQ(point.methods.size(), 2U);
    CHECK_EQ(point.methods[0].name, std::string("sum"));
    CHECK_EQ(point.methods[0].return_type->name, std::string("Int"));
    CHECK_EQ(point.methods[1].name, std::string("reset"));
    CHECK_EQ(point.methods[1].return_type->name, std::string("Void"));

    const auto& body = parsed.program.functions[0].body->statements;
    CHECK_EQ(body.size(), 5U);
    const auto& p_decl = static_cast<const VarDeclStmt&>(*body[0]);
    const auto& ctor = static_cast<const CallExpr&>(*p_decl.init);
    CHECK_EQ(ctor.callee, std::string("Point"));
    CHECK_EQ(ctor.args.size(), 2U);
    const auto& print_x = static_cast<const CallExpr&>(*static_cast<const ExprStmt&>(*body[1]).expr);
    CHECK_EQ(print_x.args[0]->kind, ExprKind::Member);
    CHECK_EQ(body[2]->kind, StmtKind::MemberAssign);
    const auto& print_sum = static_cast<const CallExpr&>(*static_cast<const ExprStmt&>(*body[3]).expr);
    CHECK_EQ(print_sum.args[0]->kind, ExprKind::MethodCall);
    CHECK_EQ(body[4]->kind, StmtKind::Expr);
}

TEST_CASE(parser_class_constructor_only_parameters_are_fields) {
    const Parsed parsed = parse_source(
        "class Plain(Int value) {\n"
        "    Int doubled = value * 2;\n"
        "}\n"
        "Void main() {\n"
        "    Plain p = Plain(3);\n"
        "    println(p.value);\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.classes[0].ctor_params.size(), 1U);
    CHECK(!parsed.program.classes[0].ctor_params[0].is_final);
}

TEST_CASE(parser_inheritance_and_implements_syntax) {
    const Parsed parsed = parse_source(
        "interface Named {\n"
        "    String name();\n"
        "}\n"
        "class Animal(final String name) implements Named {\n"
        "    String name() {\n"
        "        return name;\n"
        "    }\n"
        "}\n"
        "class Dog(String name, final String breed) extends Animal(name) {\n"
        "}\n"
        "class Puppy(String name) extends Dog(name, \"mixed\") {\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.interfaces.size(), 1U);
    CHECK_EQ(parsed.program.interfaces[0].methods.size(), 1U);
    CHECK_EQ(parsed.program.interfaces[0].methods[0].name, std::string("name"));
    CHECK_EQ(parsed.program.interfaces[0].methods[0].return_type->name, std::string("String"));

    CHECK_EQ(parsed.program.classes.size(), 3U);
    const ClassDecl& animal = parsed.program.classes[0];
    CHECK(!animal.has_parent);
    CHECK_EQ(animal.interfaces.size(), 1U);
    CHECK_EQ(animal.interfaces[0].name, std::string("Named"));
    const ClassDecl& dog = parsed.program.classes[1];
    CHECK(dog.has_parent);
    CHECK_EQ(dog.parent_name, std::string("Animal"));
    CHECK_EQ(dog.parent_args.size(), 1U);
    const ClassDecl& puppy = parsed.program.classes[2];
    CHECK_EQ(puppy.parent_name, std::string("Dog"));
    CHECK_EQ(puppy.parent_args.size(), 2U);
}

TEST_CASE(parser_interface_errors_recover) {
    const Parsed parsed = parse_source(
        "interface Broken {\n"
        "    Int good();\n"
        "    Int bad() {\n"
        "        return 1;\n"
        "    }\n"
        "    Int field = 1;\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK(has_diagnostic(parsed.diagnostics, "P001"));
    CHECK(any_message_contains(parsed.diagnostics, "expected '(' after method name"));
    CHECK_EQ(parsed.program.interfaces.size(), 1U);
    CHECK_EQ(parsed.program.interfaces[0].methods.size(), 2U);
    CHECK(parsed.program.interfaces[0].methods[0].body == nullptr);
    CHECK(parsed.program.interfaces[0].methods[1].body != nullptr);
    CHECK_EQ(parsed.program.functions.size(), 1U);
}

TEST_CASE(parser_class_member_errors_recover) {
    const Parsed parsed = parse_source(
        "class Broken {\n"
        "    final Int okay = 1;\n"
        "    Void good() {\n"
        "        println(okay);\n"
        "    }\n"
        "    nonsense;\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK(has_diagnostic(parsed.diagnostics, "P001"));
    CHECK(any_message_contains(parsed.diagnostics, "expected a member name"));
    CHECK_EQ(parsed.program.classes.size(), 1U);
    CHECK_EQ(parsed.program.classes[0].fields.size(), 1U);
    CHECK_EQ(parsed.program.classes[0].methods.size(), 1U);
    CHECK_EQ(parsed.program.functions.size(), 1U);
}

TEST_CASE(parser_record_declaration) {
    const Parsed parsed = parse_source(
        "record Point(Int x, Int y,);\n"
        "record Empty();\n"
        "Void main() {\n"
        "    Point p = Point(1, 2);\n"
        "    println(p.x);\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.records.size(), 2U);
    CHECK_EQ(parsed.program.records[0].name, std::string("Point"));
    CHECK_EQ(parsed.program.records[0].components.size(), 2U);
    CHECK_EQ(parsed.program.records[0].components[0].name, std::string("x"));
    CHECK_EQ(parsed.program.records[0].components[0].type.name, std::string("Int"));
    CHECK_EQ(parsed.program.records[0].components[1].name, std::string("y"));
    CHECK(parsed.program.records[1].components.empty());
    const auto& body = parsed.program.functions[0].body->statements;
    const auto& p_decl = static_cast<const VarDeclStmt&>(*body[0]);
    CHECK_EQ(p_decl.type->name, std::string("Point"));
    CHECK_EQ(p_decl.init->kind, ExprKind::Call);
}

TEST_CASE(parser_record_requires_semicolon) {
    const Parsed parsed = parse_source("record Point(Int x, Int y)\nVoid main() {\n}\n");
    CHECK(has_diagnostic(parsed.diagnostics, "P006"));
    CHECK(any_message_contains(parsed.diagnostics, "expected ';' after record declaration"));
}

TEST_CASE(parser_enum_and_match_syntax) {
    const Parsed parsed = parse_source(
        "enum Color {\n"
        "    Red,\n"
        "    Green,\n"
        "    Blue,\n"
        "}\n"
        "String name(Color c) {\n"
        "    return match (c) {\n"
        "        Color.Red => \"red\",\n"
        "        -1 => \"minus\",\n"
        "        true => \"yes\",\n"
        "        \"raw\" => \"string\",\n"
        "        _ => \"other\",\n"
        "    };\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.enums.size(), 1U);
    CHECK_EQ(parsed.program.enums[0].name, std::string("Color"));
    CHECK_EQ(parsed.program.enums[0].values.size(), 3U);
    CHECK_EQ(parsed.program.enums[0].values[0].name, std::string("Red"));
    CHECK_EQ(parsed.program.enums[0].values[2].name, std::string("Blue"));

    const auto& ret = static_cast<const ReturnStmt&>(*parsed.program.functions[0].body->statements[0]);
    CHECK_EQ(ret.value->kind, ExprKind::Match);
    const auto& match = static_cast<const MatchExpr&>(*ret.value);
    CHECK_EQ(match.scrutinee->kind, ExprKind::Name);
    CHECK_EQ(match.arms.size(), 5U);
    CHECK_EQ(match.arms[0].pattern.kind, PatternKind::EnumValue);
    CHECK_EQ(match.arms[0].pattern.enum_name, std::string("Color"));
    CHECK_EQ(match.arms[0].pattern.value_name, std::string("Red"));
    CHECK_EQ(match.arms[1].pattern.kind, PatternKind::IntLit);
    CHECK_EQ(match.arms[1].pattern.int_value, -1);
    CHECK_EQ(match.arms[2].pattern.kind, PatternKind::BoolLit);
    CHECK(match.arms[2].pattern.bool_value);
    CHECK_EQ(match.arms[3].pattern.kind, PatternKind::StringLit);
    CHECK_EQ(match.arms[3].pattern.string_value, std::string("raw"));
    CHECK_EQ(match.arms[4].pattern.kind, PatternKind::Wildcard);
}

TEST_CASE(parser_interpolated_string_desugars) {
    const std::string source =
        "Void main() {\n"
        "    println(\"x={x}, sum={1 + 2}\");\n"
        "}\n";
    const Parsed parsed = parse_source(source);
    CHECK(parsed.diagnostics.empty());
    const auto& statement = static_cast<const ExprStmt&>(*parsed.program.functions[0].body->statements[0]);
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

    const auto& left_add = static_cast<const BinaryExpr&>(*outer.lhs);
    CHECK_EQ(left_add.op, BinaryOp::Add);
    CHECK_EQ(left_add.rhs->kind, ExprKind::StringLit);
    CHECK_EQ(static_cast<const StringLitExpr&>(*left_add.rhs).value, std::string(", sum="));

    const auto& x_add = static_cast<const BinaryExpr&>(*left_add.lhs);
    CHECK_EQ(x_add.lhs->kind, ExprKind::StringLit);
    CHECK_EQ(static_cast<const StringLitExpr&>(*x_add.lhs).value, std::string("x="));
    const auto& x_call = static_cast<const CallExpr&>(*x_add.rhs);
    CHECK_EQ(x_call.callee, std::string("toString"));
    CHECK_EQ(x_call.args.size(), 1U);
    CHECK_EQ(x_call.args[0]->kind, ExprKind::Name);
    CHECK_EQ(static_cast<const NameExpr&>(*x_call.args[0]).name, std::string("x"));
    const auto expected_x_offset = static_cast<std::uint32_t>(source.find("{x}") + 1);
    CHECK_EQ(static_cast<const NameExpr&>(*x_call.args[0]).span.begin, expected_x_offset);
}

TEST_CASE(parser_interpolated_expression_errors) {
    {
        const Parsed parsed = parse_source("Void main() {\n    println(\"empty: {}\");\n}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P002"));
        CHECK(any_message_contains(parsed.diagnostics, "expected an expression"));
    }
    {
        const Parsed parsed = parse_source("Void main() {\n    println(\"a {1 2}\");\n}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P002"));
        CHECK(any_message_contains(parsed.diagnostics, "in string interpolation"));
    }
}
