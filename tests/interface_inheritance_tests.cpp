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

TEST_CASE(parser_interface_extends_list) {
    const Parsed parsed = parse_source(
        "interface Named {\n"
        "    String name();\n"
        "}\n"
        "interface Sized {\n"
        "    Int size();\n"
        "}\n"
        "interface Described extends Named, Sized {\n"
        "    String describe();\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.interfaces.size(), 3U);
    CHECK(parsed.program.interfaces[0].parents.empty());
    const auto& described = parsed.program.interfaces[2];
    CHECK_EQ(described.parents.size(), 2U);
    CHECK_EQ(described.parents[0].name, std::string("Named"));
    CHECK_EQ(described.parents[1].name, std::string("Sized"));
    CHECK_EQ(described.methods.size(), 1U);
    CHECK_EQ(described.methods[0].name, std::string("describe"));
}

TEST_CASE(sema_interface_inheritance_accepts_valid_program) {
    const DiagnosticBag bag = analyze_source(
        "interface Named {\n"
        "    String name();\n"
        "}\n"
        "interface Sized {\n"
        "    Int size();\n"
        "}\n"
        "interface Described extends Named, Sized {\n"
        "    String describe();\n"
        "}\n"
        "interface Empty { }\n"
        "interface ExtendsEmpty extends Empty { }\n"
        "class ImplEmpty implements ExtendsEmpty { }\n"
        "class Box(final String name, final Int size) implements Described {\n"
        "    String name() { return name; }\n"
        "    Int size() { return size; }\n"
        "    String describe() { return \"{name}:{size}\"; }\n"
        "}\n"
        "class Both implements Named, Described {\n"
        "    String name() { return \"both\"; }\n"
        "    Int size() { return 0; }\n"
        "    String describe() { return \"both\"; }\n"
        "}\n"
        "class OnlyNamed(final String name) implements Named {\n"
        "    String name() { return name; }\n"
        "}\n"
        "String showNamed(Named n) { return \"named {n.name()}\"; }\n"
        "String showSized(Sized s) { return \"size {s.size()}\"; }\n"
        "Void main() {\n"
        "    Box b = Box(\"box\", 3);\n"
        "    Described d = b;\n"
        "    Named n = d;\n"
        "    Sized s = b;\n"
        "    Empty e = ImplEmpty();\n"
        "    ExtendsEmpty ee = ImplEmpty();\n"
        "    println(b.describe());\n"
        "    println(showNamed(n));\n"
        "    println(showSized(s));\n"
        "    println(showNamed(OnlyNamed(\"plain\")));\n"
        "    List<Named> things = [b, OnlyNamed(\"list\")];\n"
        "    for (Named item in things) {\n"
        "        println(item.name());\n"
        "    }\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(sema_interface_extends_errors) {
    {
        const DiagnosticBag bag = analyze_source(
            "class K {\n"
            "}\n"
            "interface I {\n"
            "    Void f();\n"
            "}\n"
            "interface Bad extends Nope, K, I, I {\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T029"), 3U);
        CHECK(any_message_contains(bag, "unknown parent interface 'Nope'"));
        CHECK(any_message_contains(bag, "'K' is a class, not an interface; interface 'Bad' cannot extend it"));
        CHECK(any_message_contains(bag, "interface 'Bad' extends interface 'I' more than once"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "interface A extends B {\n"
            "}\n"
            "interface B extends A {\n"
            "}\n"
            "interface Self extends Self {\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T029"), 2U);
        CHECK(any_message_contains(bag, "cyclic interface inheritance involving 'A'"));
        CHECK(any_message_contains(bag, "interface 'Self' cannot extend itself"));
    }
}

TEST_CASE(sema_interface_method_conflicts_and_missing_implementations) {
    {
        const DiagnosticBag bag = analyze_source(
            "interface A {\n"
            "    Int f();\n"
            "    String same(Int x);\n"
            "}\n"
            "interface B {\n"
            "    Int f();\n"
            "    Bool same(Int x);\n"
            "}\n"
            "interface C extends A, B {\n"
            "}\n"
            "interface Own extends A {\n"
            "    String f();\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T030"), 2U);
        CHECK(any_message_contains(bag,
                                   "interface method 'C.same' conflicts with inherited method from 'B'"));
        CHECK(any_message_contains(bag,
                                   "interface method 'Own.f' conflicts with inherited method from 'A'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "interface Base {\n"
            "    Int f();\n"
            "}\n"
            "interface Derived extends Base {\n"
            "    Void g();\n"
            "}\n"
            "class Missing implements Derived {\n"
            "    Int f() { return 1; }\n"
            "}\n"
            "class Incomplete implements Derived {\n"
            "    Void g() { return; }\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T028"), 2U);
        CHECK(any_message_contains(bag,
                                   "class 'Missing' does not implement method 'g' required by interface 'Derived'"));
        CHECK(any_message_contains(bag,
                                   "class 'Incomplete' does not implement method 'f' required by interface 'Derived'"));
    }
}

TEST_CASE(vm_interface_inheritance_dispatch) {
    const RunResult result = run_source(
        "interface Named {\n"
        "    String name();\n"
        "}\n"
        "interface Sized {\n"
        "    Int size();\n"
        "}\n"
        "interface Described extends Named, Sized {\n"
        "    String describe();\n"
        "}\n"
        "class Box(final String name, final Int size) implements Described {\n"
        "    String name() { return name; }\n"
        "    Int size() { return size; }\n"
        "    String describe() { return \"{name}:{size}\"; }\n"
        "}\n"
        "class OnlyNamed(final String name) implements Named {\n"
        "    String name() { return name; }\n"
        "}\n"
        "String showNamed(Named n) {\n"
        "    return \"named {n.name()}\";\n"
        "}\n"
        "String showSized(Sized s) {\n"
        "    return \"size {s.size()}\";\n"
        "}\n"
        "Void main() {\n"
        "    Box b = Box(\"box\", 3);\n"
        "    println(b.describe());\n"
        "    Described d = b;\n"
        "    println(d.name());\n"
        "    println(d.size());\n"
        "    Named n = d;\n"
        "    Sized s = b;\n"
        "    println(showNamed(n));\n"
        "    println(showSized(s));\n"
        "    println(showNamed(OnlyNamed(\"only\")));\n"
        "    List<Named> things = [b, OnlyNamed(\"plain\")];\n"
        "    for (Named item in things) {\n"
        "        println(item.name());\n"
        "    }\n"
        "}\n");
    if (!result.compiled) {
        for (const Diagnostic& diagnostic : result.diagnostics) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("box:3\n"
                         "box\n"
                         "3\n"
                         "named box\n"
                         "size 3\n"
                         "named only\n"
                         "box\n"
                         "plain\n"));
}
