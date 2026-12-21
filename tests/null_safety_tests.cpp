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

} // namespace

TEST_CASE(parser_nullable_types_and_expressions) {
    const Parsed parsed = parse_source(
        "String? maybe(String? input, List<String?>? names) {\n"
        "    String? copy = input;\n"
        "    if (copy == null) {\n"
        "        return null;\n"
        "    }\n"
        "    println(copy!);\n"
        "    return copy!;\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const FunctionDecl& fn = parsed.program.functions[0];
    CHECK(fn.return_type.has_value());
    CHECK(fn.return_type->nullable);
    CHECK_EQ(fn.return_type->name, std::string("String"));
    CHECK(fn.params[0].type.nullable);
    CHECK(fn.params[1].type.nullable);
    CHECK_EQ(fn.params[1].type.name, std::string("List"));
    CHECK_EQ(fn.params[1].type.args.size(), 1U);
    CHECK(fn.params[1].type.args[0].nullable);
    const auto& body = fn.body->statements;
    CHECK_EQ(body.size(), 4U);
    const auto& decl = static_cast<const VarDeclStmt&>(*body[0]);
    CHECK(decl.type.has_value());
    CHECK(decl.type->nullable);
    const auto& branch = static_cast<const IfStmt&>(*body[1]);
    const auto& cond = static_cast<const BinaryExpr&>(*branch.cond);
    CHECK_EQ(cond.op, BinaryOp::Eq);
    CHECK_EQ(cond.rhs->kind, ExprKind::NullLit);
    const auto& then_return =
        static_cast<const ReturnStmt&>(*branch.then_block->statements[0]);
    CHECK_EQ(then_return.value->kind, ExprKind::NullLit);
    const auto& print_stmt = static_cast<const ExprStmt&>(*body[2]);
    const auto& print_call = static_cast<const CallExpr&>(*print_stmt.expr);
    CHECK_EQ(print_call.args[0]->kind, ExprKind::NonNull);
    const auto& ret = static_cast<const ReturnStmt&>(*body[3]);
    CHECK_EQ(ret.value->kind, ExprKind::NonNull);
}

TEST_CASE(parser_nullable_type_lookahead) {
    const Parsed parsed = parse_source(
        "Void main() {\n"
        "    String? name = \"vela\";\n"
        "    List<Int>? xs = null;\n"
        "    println(name!);\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const auto& body = parsed.program.functions[0].body->statements;
    CHECK_EQ(body.size(), 3U);
    const auto& name_decl = static_cast<const VarDeclStmt&>(*body[0]);
    CHECK_EQ(name_decl.name, std::string("name"));
    CHECK(name_decl.type->nullable);
    const auto& list_decl = static_cast<const VarDeclStmt&>(*body[1]);
    CHECK_EQ(list_decl.name, std::string("xs"));
    CHECK(list_decl.type->nullable);
    CHECK_EQ(list_decl.type->args.size(), 1U);
    CHECK(!list_decl.type->args[0].nullable);
}

TEST_CASE(sema_null_safety_accepts_valid_program) {
    const DiagnosticBag bag = analyze_source(
        "class User(final String name, final String? nickname) {\n"
        "    String describe() {\n"
        "        String? nick = nickname;\n"
        "        if (nick != null) {\n"
        "            return \"{name} aka {nick} ({len(nick)})\";\n"
        "        }\n"
        "        return \"{name} has no nickname\";\n"
        "    }\n"
        "    String nicknameOr(String fallback) {\n"
        "        if (nickname == null) {\n"
        "            return fallback;\n"
        "        }\n"
        "        return nickname!;\n"
        "    }\n"
        "}\n"
        "String? findName(Int id) {\n"
        "    if (id == 1) {\n"
        "        return \"one\";\n"
        "    }\n"
        "    return null;\n"
        "}\n"
        "String requireName(String? value) {\n"
        "    if (value == null) {\n"
        "        return \"missing\";\n"
        "    }\n"
        "    return \"name={value}\";\n"
        "}\n"
        "String shortCircuit(String? value) {\n"
        "    if (value != null && len(value) > 2) {\n"
        "        return \"long {value}\";\n"
        "    }\n"
        "    if (value == null || len(value) == 0) {\n"
        "        return \"empty\";\n"
        "    }\n"
        "    return \"short {value}\";\n"
        "}\n"
        "record Note(String text, String? tag);\n"
        "enum Color { Red, Green }\n"
        "Void main() {\n"
        "    String? maybe = null;\n"
        "    Bool a = maybe == null;\n"
        "    Bool b = maybe != null;\n"
        "    maybe = \"hello\";\n"
        "    String? s = findName(1);\n"
        "    println(s!);\n"
        "    println(requireName(s));\n"
        "    println(shortCircuit(s));\n"
        "    List<String?> names = [null, \"a\", \"bob\"];\n"
        "    List<String?> empty = [];\n"
        "    List<Int>? numbers = [];\n"
        "    if (numbers != null) {\n"
        "        push(numbers, 1);\n"
        "        println(len(numbers));\n"
        "    }\n"
        "    numbers = [1, 2];\n"
        "    println(numbers![0]);\n"
        "    for (String? item in names) {\n"
        "        if (item != null) {\n"
        "            println(len(item));\n"
        "        }\n"
        "    }\n"
        "    Note note = Note(\"n\", null);\n"
        "    println(note == Note(\"n\", null));\n"
        "    Color? color = Color.Red;\n"
        "    println(color == Color.Red);\n"
        "    println(color == null);\n"
        "    while (maybe == null) {\n"
        "        maybe = \"filled\";\n"
        "    }\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(sema_nullable_type_declaration_errors) {
    {
        const DiagnosticBag bag = analyze_source(
            "class Bad {\n"
            "    Int? badField = null;\n"
            "    Bool? badOther = null;\n"
            "}\n"
            "Void helper(Int? value) {\n"
            "}\n"
            "Bool? badReturn() {\n"
            "    return null;\n"
            "}\n"
            "Void main() {\n"
            "    Int? x = 1;\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T036"), 5U);
        CHECK(any_message_contains(bag, "type 'Int?' is invalid"));
        CHECK(any_message_contains(bag, "type 'Bool?' is invalid"));
    }
}

TEST_CASE(sema_nullable_value_usage_errors) {
    const DiagnosticBag bag = analyze_source(
        "class User(final String name) {\n"
        "    String describe() { return name; }\n"
        "}\n"
        "Void main() {\n"
        "    String? maybe = null;\n"
        "    List<Int>? xs = null;\n"
        "    User? u = null;\n"
        "    println(maybe);\n"
        "    println(len(maybe));\n"
        "    println(maybe[0]);\n"
        "    println(xs[0]);\n"
        "    xs[0] = 1;\n"
        "    println(u.name);\n"
        "    u.name = \"x\";\n"
        "    println(u.describe());\n"
        "    String s = maybe;\n"
        "    println(maybe == 1);\n"
        "    println(\"prefix \" + maybe);\n"
        "    println(null!);\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T037"), 7U);
    CHECK_EQ(count_code(bag, "T001"), 3U);
    CHECK_EQ(count_code(bag, "T005"), 2U);
    CHECK(any_message_contains(bag, "cannot index a nullable value of type String?"));
    CHECK(any_message_contains(bag, "cannot index a nullable value of type List<Int>?"));
    CHECK(any_message_contains(bag, "cannot assign to an element of nullable type List<Int>?"));
    CHECK(any_message_contains(bag, "cannot access field 'name' on nullable type User?"));
    CHECK(any_message_contains(bag, "cannot assign to field 'name' on nullable type User?"));
    CHECK(any_message_contains(bag, "cannot call method 'describe' on nullable type User?"));
    CHECK(any_message_contains(bag, "cannot apply '!' to null"));
    CHECK(any_message_contains(bag, "type mismatch: expected String, found String?"));
    CHECK(any_message_contains(bag, "operator '==' expects operands of the same type, found String? and Int"));
    CHECK(any_message_contains(bag, "operator '+' expects two Ints or two Strings, found String and String?"));
}

TEST_CASE(sema_null_narrowing_respects_assignments_and_scopes) {
    const DiagnosticBag bag = analyze_source(
        "String test(String? maybe) {\n"
        "    if (maybe != null) {\n"
        "        maybe = null;\n"
        "        println(len(maybe));\n"
        "    } else {\n"
        "        println(len(maybe));\n"
        "    }\n"
        "    if (maybe != null && len(maybe) > 0) {\n"
        "        return maybe;\n"
        "    }\n"
        "    return \"none\";\n"
        "}\n"
        "Void main() {\n"
        "    println(test(\"x\"));\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T001"), 2U);
    CHECK(any_message_contains(bag, "len expects a List or String, found String?"));
    CHECK_EQ(count_code(bag, "T008"), 0U);
}

TEST_CASE(sema_null_equality_and_narrowing_invalid_uses) {
    const DiagnosticBag bag = analyze_source(
        "class Box(Int value) {\n"
        "}\n"
        "Void main() {\n"
        "    Box? a = null;\n"
        "    Box? b = null;\n"
        "    println(a == b);\n"
        "    println(a == null);\n"
        "    println(null == null);\n"
        "    String? s = null;\n"
        "    if (s == null) {\n"
        "        println(s!);\n"
        "    }\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T005"), 1U);
    CHECK(any_message_contains(bag, "operator '==' expects operands of the same type, found Box? and Box?"));
}

TEST_CASE(vm_null_safety_narrowing_lists_records_and_enums) {
    const RunResult result = run_source(
        "class User(final String name, final String? nickname) {\n"
        "    String describe() {\n"
        "        String? nick = nickname;\n"
        "        if (nick != null) {\n"
        "            return \"{name} aka {nick} ({len(nick)})\";\n"
        "        }\n"
        "        return \"{name} has no nickname\";\n"
        "    }\n"
        "}\n"
        "String? findName(Int id) {\n"
        "    if (id == 1) {\n"
        "        return \"one\";\n"
        "    }\n"
        "    return null;\n"
        "}\n"
        "String requireName(String? value) {\n"
        "    if (value == null) {\n"
        "        return \"missing\";\n"
        "    }\n"
        "    return \"name={value}\";\n"
        "}\n"
        "String shortCircuit(String? value) {\n"
        "    if (value != null && len(value) > 2) {\n"
        "        return \"long {value}\";\n"
        "    }\n"
        "    if (value == null || len(value) == 0) {\n"
        "        return \"empty\";\n"
        "    }\n"
        "    return \"short {value}\";\n"
        "}\n"
        "record Note(String text, String? tag);\n"
        "enum Color { Red, Green }\n"
        "Void main() {\n"
        "    String? maybe = null;\n"
        "    println(maybe == null);\n"
        "    println(maybe != null);\n"
        "    maybe = \"hello\";\n"
        "    println(maybe != null);\n"
        "    println(maybe == null);\n"
        "    String? s = findName(1);\n"
        "    println(s!);\n"
        "    println(requireName(findName(1)));\n"
        "    println(requireName(findName(2)));\n"
        "    println(requireName(null));\n"
        "    println(s! == \"one\");\n"
        "    User a = User(\"ann\", null);\n"
        "    User b = User(\"bob\", \"bobby\");\n"
        "    println(a.describe());\n"
        "    println(b.describe());\n"
        "    List<String?> names = [null, \"a\", \"bob\"];\n"
        "    for (String? item in names) {\n"
        "        if (item != null) {\n"
        "            println(\"name {item} len={len(item)}\");\n"
        "        } else {\n"
        "            println(\"empty slot\");\n"
        "        }\n"
        "    }\n"
        "    println(names);\n"
        "    Note note = Note(\"n\", null);\n"
        "    println(note);\n"
        "    println(note == Note(\"n\", null));\n"
        "    println(note == Note(\"n\", \"x\"));\n"
        "    Color? color = Color.Red;\n"
        "    println(color == Color.Red);\n"
        "    println(color == null);\n"
        "    color = null;\n"
        "    println(color == Color.Red);\n"
        "    String? mutableValue = \"start\";\n"
        "    if (mutableValue != null) {\n"
        "        mutableValue = null;\n"
        "        println(mutableValue == null);\n"
        "    }\n"
        "    while (mutableValue == null) {\n"
        "        mutableValue = \"filled\";\n"
        "    }\n"
        "    println(mutableValue!);\n"
        "}\n");
    if (!result.compiled) {
        for (const Diagnostic& diagnostic : result.diagnostics) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("true\n"
                         "false\n"
                         "true\n"
                         "false\n"
                         "one\n"
                         "name=one\n"
                         "missing\n"
                         "missing\n"
                         "true\n"
                         "ann has no nickname\n"
                         "bob aka bobby (5)\n"
                         "empty slot\n"
                         "name a len=1\n"
                         "name bob len=3\n"
                         "[null, a, bob]\n"
                         "Note(n, null)\n"
                         "true\n"
                         "false\n"
                         "true\n"
                         "false\n"
                         "false\n"
                         "true\n"
                         "filled\n"));
}

TEST_CASE(vm_null_assertion_runtime_error) {
    const RunResult result = run_source(
        "String? maybeNull(Bool flag) {\n"
        "    if (flag) {\n"
        "        return null;\n"
        "    }\n"
        "    return \"value\";\n"
        "}\n"
        "Void main() {\n"
        "    String? a = maybeNull(true);\n"
        "    println(a == null);\n"
        "    println(\"before\");\n"
        "    println(a!);\n"
        "    println(\"after\");\n"
        "}\n");
    CHECK(result.compiled);
    CHECK(result.runtime_error);
    CHECK_EQ(result.error_code, std::string("R006"));
    CHECK_EQ(result.error_message, std::string("null assertion failed"));
    CHECK_EQ(result.output, std::string("true\nbefore\n"));
}
