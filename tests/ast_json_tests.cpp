#include "test_framework.hpp"

#include "front/ast.hpp"
#include "front/ast_json.hpp"
#include "front/lexer.hpp"
#include "front/parser.hpp"

#include <iostream>
#include <string>
#include <vector>

using namespace vela;

namespace {

Program parse_source(const std::string& source, SourceManager& sources, DiagnosticBag& bag,
                     FileId& file) {
    file = sources.add("sample.vela", source);
    Lexer lexer(file, sources.get(file).text, bag);
    std::vector<Token> tokens = lexer.tokenize();
    Parser parser(tokens, bag);
    return parser.parse_program();
}

std::string json_for(const std::string& source) {
    SourceManager sources;
    DiagnosticBag bag;
    FileId file = 0;
    Program program = parse_source(source, sources, bag, file);
    if (!bag.empty()) {
        for (const Diagnostic& diagnostic : bag.all()) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(!bag.has_errors());
    return ast_to_json(program, sources);
}

bool contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

std::size_t count_substring(const std::string& text, const std::string& needle) {
    std::size_t count = 0;
    std::size_t pos = 0;
    while ((pos = text.find(needle, pos)) != std::string::npos) {
        ++count;
        pos += needle.size();
    }
    return count;
}

bool json_shape_balanced(const std::string& text) {
    int braces = 0;
    int brackets = 0;
    bool in_string = false;
    bool escaped = false;
    for (const char ch : text) {
        if (in_string) {
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == '"') {
                in_string = false;
            }
            continue;
        }
        if (ch == '"') {
            in_string = true;
        } else if (ch == '{') {
            ++braces;
        } else if (ch == '}') {
            --braces;
            if (braces < 0) {
                return false;
            }
        } else if (ch == '[') {
            ++brackets;
        } else if (ch == ']') {
            --brackets;
            if (brackets < 0) {
                return false;
            }
        }
    }
    return !in_string && !escaped && braces == 0 && brackets == 0;
}

} // namespace

TEST_CASE(ast_json_program_sections_and_declarations) {
    const std::string json = json_for(
        "package sample.app;\n"
        "import sample.util.*;\n"
        "import sample.util.Helper;\n"
        "public class Box(final Int value) {\n"
        "    private Int hidden = 1;\n"
        "    public Int get() { return value + hidden; }\n"
        "}\n"
        "public interface Named {\n"
        "    String name();\n"
        "    String defaultName() { return \"x\"; }\n"
        "}\n"
        "public enum Color { Red, Blue, }\n"
        "public record Point(Int x, Int y);\n"
        "public Int add(Int a, Int b) { return a + b; }\n"
        "test \"sample test\" { assert(true); }\n");
    CHECK(json_shape_balanced(json));
    CHECK(json.rfind("{\n  \"kind\": \"Program\",", 0) == 0);
    CHECK(contains(json, "\"package\": {\n    \"kind\": \"PackageDecl\",\n    \"name\": \"sample.app\""));
    CHECK(contains(json, "\"name\": \"sample.util\""));
    CHECK(contains(json, "\"wildcard\": true"));
    CHECK(contains(json, "\"name\": \"sample.util.Helper\""));
    CHECK(contains(json, "\"Helper\""));
    CHECK_EQ(count_substring(json, "\"kind\": \"ClassDecl\""), 1U);
    CHECK(contains(json, "\"kind\": \"ClassCtorParam\""));
    CHECK(contains(json, "\"final\": true"));
    CHECK(contains(json, "\"kind\": \"ClassFieldDecl\""));
    CHECK(contains(json, "\"private\": true"));
    CHECK(contains(json, "\"kind\": \"InterfaceDecl\""));
    CHECK(contains(json, "\"kind\": \"InterfaceMethodDecl\""));
    CHECK(contains(json, "\"body\": null"));
    CHECK(contains(json, "\"kind\": \"EnumDecl\""));
    CHECK(contains(json, "\"kind\": \"EnumValueDecl\""));
    CHECK(contains(json, "\"kind\": \"RecordDecl\""));
    CHECK(contains(json, "\"kind\": \"RecordComponent\""));
    CHECK(contains(json, "\"kind\": \"FunctionDecl\""));
    CHECK(contains(json, "\"name\": \"add\""));
    CHECK(contains(json, "\"public\": true"));
    CHECK(contains(json, "\"kind\": \"TestDecl\""));
    CHECK(contains(json, "\"name\": \"sample test\""));
}

TEST_CASE(ast_json_types_inheritance_and_sealed_metadata) {
    const std::string json = json_for(
        "sealed interface Shape permits Circle, Rect {\n"
        "}\n"
        "sealed class Expr permits Num {\n"
        "}\n"
        "class Num(final Int value) extends Expr() { }\n"
        "class Circle(final Int radius) implements Shape { }\n"
        "class Rect(final Int w, final Int h) implements Shape { }\n"
        "class Generic(final List<Result<Int, String>?>? value) extends Expr() implements Shape {\n"
        "    Func<Int, String> make() { return (Int x) { return \"v\"; }; }\n"
        "}\n"
        "Bool choose(Func<Int, Int> f, Box b) { return f is Func<Int, Int> && b is Box; }\n");
    CHECK(json_shape_balanced(json));
    CHECK(contains(json, "\"sealed\": true"));
    CHECK(contains(json, "\"kind\": \"InterfaceRef\""));
    CHECK(contains(json, "\"name\": \"Circle\""));
    CHECK(contains(json, "\"kind\": \"ParentRef\""));
    CHECK(contains(json, "\"name\": \"Expr\""));
    CHECK(contains(json, "\"name\": \"List\""));
    CHECK(contains(json, "\"name\": \"Result\""));
    CHECK(contains(json, "\"nullable\": true"));
    CHECK(contains(json, "\"name\": \"Func\""));
    CHECK(contains(json, "\"kind\": \"LambdaExpr\""));
    CHECK(contains(json, "\"kind\": \"LambdaParam\""));
}

TEST_CASE(ast_json_all_statement_forms) {
    const std::string json = json_for(
        "Void demo(Int n, List<Int> xs, Box box) {\n"
        "    final Int a = 1;\n"
        "    Int b = 2;\n"
        "    a = b;\n"
        "    xs[0] = b;\n"
        "    box.value = b;\n"
        "    if (b > 0) { b = b - 1; } else if (b < 0) { b = 0; } else { b = 1; }\n"
        "    while (b < 10) { b = b + 1; break; continue; }\n"
        "    for (Int i in 0..5) { b = b + i; }\n"
        "    for (Int v in xs) { b = b + v; }\n"
        "    { Int nested = 3; }\n"
        "    println(b);\n"
        "    return;\n"
        "}\n"
        "Void main() { }\n");
    CHECK(json_shape_balanced(json));
    for (const char* kind : {"BlockStmt", "VarDeclStmt", "AssignStmt", "IndexAssignStmt",
                             "MemberAssignStmt", "IfStmt", "WhileStmt", "ForStmt", "BreakStmt",
                             "ContinueStmt", "ReturnStmt", "ExprStmt"}) {
        CHECK(contains(json, std::string("\"kind\": \"") + kind + "\""));
    }
    CHECK(contains(json, "\"isRange\": true"));
    CHECK(contains(json, "\"isRange\": false"));
    CHECK(contains(json, "\"rangeStart\": {"));
    CHECK(contains(json, "\"iterable\": {"));
    CHECK(contains(json, "\"elseBranch\": {"));
    CHECK(contains(json, "\"final\": true"));
    CHECK(contains(json, "\"value\": null"));
}

TEST_CASE(ast_json_all_expression_forms_and_operators) {
    const std::string json = json_for(
        "Void demo(Int a, Int b) {\n"
        "    Int x = -a + b * 2 / 1 % 3;\n"
        "    Bool ok = !(a < b) && a <= b || a > b && a >= b || a == b && a != 0;\n"
        "    String s = \"quote\\\" slash\\\\ newline\\n tab\\t\";\n"
        "    Int? maybe = null;\n"
        "    Int y = maybe!;\n"
        "    List<Int> values = [1, 2, 3];\n"
        "    Int first = values[0];\n"
        "    Box box = Box(a);\n"
        "    Int field = box.value;\n"
        "    Int call = box.method(a, b);\n"
        "    Func<Int, Int> f = (Int p) { return p; };\n"
        "    Int indirect = f(a)(b);\n"
        "    Bool truth = true && false;\n"
        "    Bool test = values is List<Int>;\n"
        "    List<Int> cast = values as List<Int>;\n"
        "    demo(a);\n"
        "    this.demo(a, b);\n"
        "    this.field = 1;\n"
        "}\n"
        "Void main() { }\n");
    CHECK(json_shape_balanced(json));
    for (const char* kind : {"IntLitExpr", "BoolLitExpr", "StringLitExpr", "NullLitExpr",
                             "NameExpr", "ThisExpr", "UnaryExpr", "BinaryExpr", "CallExpr",
                             "CallValueExpr", "ListLitExpr", "IndexExpr", "MemberExpr",
                             "MethodCallExpr", "NonNullExpr", "IsExpr", "AsExpr",
                             "LambdaExpr"}) {
        CHECK(contains(json, std::string("\"kind\": \"") + kind + "\""));
    }
    CHECK(contains(json, "\"op\": \"-\""));
    CHECK(contains(json, "\"opName\": \"Neg\""));
    CHECK(contains(json, "\"op\": \"+\""));
    CHECK(contains(json, "\"opName\": \"Add\""));
    CHECK(contains(json, "\"op\": \"&&\""));
    CHECK(contains(json, "\"opName\": \"And\""));
    CHECK(contains(json, "\"op\": \"||\""));
    CHECK(contains(json, "\"opName\": \"Or\""));
    CHECK(contains(json, "\"value\": \"quote\\\" slash\\\\ newline\\n tab\\t\""));
    CHECK(contains(json, "\"name\": \"method\""));
    CHECK(contains(json, "\"callee\": \"demo\""));
}

TEST_CASE(ast_json_patterns_guards_try_and_nested_match) {
    const std::string json = json_for(
        "String classify(Int n, Color c, Result<Int, String> r, Object o) {\n"
        "    return match (n) {\n"
        "        0 if n == 0 => \"zero\",\n"
        "        -1 => \"minus\",\n"
        "        true => \"truthy\",\n"
        "        \"text\" => \"string\",\n"
        "        Color.Red => \"red\",\n"
        "        Object x => \"bound:{x}\",\n"
        "        _ => match (r) {\n"
        "            Ok(v) => \"ok:{v}\",\n"
        "            Err(e) if e != \"\" => \"err:{e}\",\n"
        "            Err(_) => \"empty\",\n"
        "        },\n"
        "    };\n"
        "}\n"
        "String bind(Int n) {\n"
        "    return match (n) {\n"
        "        value => \"v:{value}\",\n"
        "    };\n"
        "}\n"
        "Void main() { }\n");
    CHECK(json_shape_balanced(json));
    CHECK(contains(json, "\"kind\": \"MatchExpr\""));
    CHECK(contains(json, "\"kind\": \"MatchArm\""));
    CHECK(contains(json, "\"kind\": \"Pattern\""));
    for (const char* kind : {"Wildcard", "IntLit", "StringLit", "EnumValue", "Type", "Binding",
                             "ResultOk", "ResultErr"}) {
        CHECK(contains(json, std::string("\"patternKind\": \"") + kind + "\""));
    }
    CHECK(contains(json, "\"enumName\": \"Color\""));
    CHECK(contains(json, "\"valueName\": \"Red\""));
    CHECK(contains(json, "\"typeName\": \"Object\""));
    CHECK(contains(json, "\"bindingName\": \"x\""));
    CHECK(contains(json, "\"bindingName\": \"v\""));
    CHECK(contains(json, "\"bindingName\": \"_\""));
    CHECK(contains(json, "\"guard\": {"));
    CHECK(contains(json, "\"guard\": null"));
}

TEST_CASE(ast_json_try_expression_and_control_flow_shapes) {
    const std::string json = json_for(
        "Result<Int, String> parse(Int n) { return Ok(n); }\n"
        "Result<Int, String> run(Int n) {\n"
        "    Int a = parse(n)?;\n"
        "    return Ok(a);\n"
        "}\n"
        "Void main() { }\n");
    CHECK(json_shape_balanced(json));
    CHECK(contains(json, "\"kind\": \"TryExpr\""));
    CHECK(contains(json, "\"kind\": \"CallExpr\""));
    CHECK(contains(json, "\"returnType\": {"));
}

TEST_CASE(ast_json_spans_are_precise_and_invalid_spans_are_null) {
    SourceManager sources;
    DiagnosticBag bag;
    FileId file = 0;
    Program program = parse_source("Void main() {\n    Int x = 42;\n}\n", sources, bag, file);
    CHECK(bag.empty());
    const std::string json = ast_to_json(program, sources);
    CHECK(json_shape_balanced(json));
    CHECK(contains(json,
                   "\"file\": \"sample.vela\",\n"
                   "          \"start\": {\n"
                   "            \"offset\": 0,\n"
                   "            \"line\": 1,\n"
                   "            \"column\": 1\n"
                   "          },"));
    CHECK(contains(json,
                   "\"kind\": \"IntLitExpr\",\n"
                   "              \"value\": 42,\n"
                   "              \"span\": {\n"
                   "                \"file\": \"sample.vela\",\n"
                   "                \"start\": {\n"
                   "                  \"offset\": 26,\n"
                   "                  \"line\": 2,\n"
                   "                  \"column\": 13\n"
                   "                },"));
    // AST nodes with invalid spans render null.
    Program empty;
    FunctionDecl fn;
    fn.name = "f";
    fn.return_type = TypeRef{};
    fn.body = std::make_unique<BlockStmt>(Span{});
    empty.functions.push_back(std::move(fn));
    const std::string empty_json = ast_to_json(empty, sources);
    CHECK(contains(empty_json, "\"span\": null"));
    CHECK(json_shape_balanced(empty_json));
}

TEST_CASE(ast_json_is_deterministic_and_escapes_strings) {
    SourceManager sources;
    DiagnosticBag bag;
    FileId file = 0;
    Program program = parse_source(
        "test \"tab\\t quote\\\" slash\\\\ newline\\n\" {\n"
        "    String s = \"a\\\"b\\\\c\\nd\";\n"
        "}\n"
        "Void main() { }\n",
        sources, bag, file);
    CHECK(bag.empty());
    const std::string first = ast_to_json(program, sources);
    const std::string second = ast_to_json(program, sources);
    CHECK_EQ(first, second);
    CHECK(json_shape_balanced(first));
    CHECK(contains(first, "\"name\": \"tab\\t quote\\\" slash\\\\ newline\\n\""));
    CHECK(contains(first, "\"value\": \"a\\\"b\\\\c\\nd\""));
    CHECK(!contains(first, "\"kind\": \"Program\"\n}"));
}
