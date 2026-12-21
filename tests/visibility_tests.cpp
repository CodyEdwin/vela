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

TEST_CASE(parser_visibility_modifiers) {
    const Parsed parsed = parse_source(
        "interface Named {\n"
        "    public String name();\n"
        "    private String hidden();\n"
        "}\n"
        "class Account(private Int balance, public final String owner) {\n"
        "    private Int hits = 0;\n"
        "    public Int getBalance() { return balance; }\n"
        "    private Void log() { return; }\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.interfaces[0].methods.size(), 2U);
    CHECK(!parsed.program.interfaces[0].methods[0].is_private);
    CHECK(parsed.program.interfaces[0].methods[1].is_private);
    const auto& ctor = parsed.program.classes[0].ctor_params;
    CHECK_EQ(ctor.size(), 2U);
    CHECK(ctor[0].is_private);
    CHECK(!ctor[0].is_final);
    CHECK(!ctor[1].is_private);
    CHECK(ctor[1].is_final);
    CHECK(parsed.program.classes[0].fields[0].is_private);
    CHECK(!parsed.program.classes[0].methods[0].is_private);
    CHECK(parsed.program.classes[0].methods[1].is_private);
}

TEST_CASE(parser_top_level_visibility_rejected) {
    const Parsed parsed = parse_source(
        "public Void helper() {\n"
        "}\n"
        "private Void other() {\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK_EQ(parsed.diagnostics.error_count(), 2U);
    CHECK_EQ(count_code(parsed.diagnostics, "P001"), 2U);
    CHECK(any_message_contains(parsed.diagnostics,
                               "'public' visibility is only allowed on class or interface members"));
    CHECK(any_message_contains(parsed.diagnostics,
                               "'private' visibility is only allowed on class or interface members"));
    CHECK_EQ(parsed.program.functions.size(), 3U);
    CHECK_EQ(parsed.program.functions[0].name, std::string("helper"));
    CHECK_EQ(parsed.program.functions[1].name, std::string("other"));
    CHECK_EQ(parsed.program.functions[2].name, std::string("main"));
}

TEST_CASE(parser_duplicate_visibility_modifier) {
    const Parsed parsed = parse_source(
        "class Bad {\n"
        "    private public Int x = 1;\n"
        "    Int ok = 2;\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK_EQ(parsed.diagnostics.error_count(), 1U);
    CHECK(any_message_contains(parsed.diagnostics, "duplicate visibility modifier on class member"));
    CHECK_EQ(parsed.program.classes[0].fields.size(), 1U);
    CHECK_EQ(parsed.program.classes[0].fields[0].name, std::string("ok"));
}

TEST_CASE(sema_visibility_accepts_valid_program) {
    const DiagnosticBag bag = analyze_source(
        "interface Named {\n"
        "    String name();\n"
        "}\n"
        "class Account(private Int balance, final String owner) implements Named {\n"
        "    private Int hits = 0;\n"
        "    String name() { return owner; }\n"
        "    Void deposit(Int amount) {\n"
        "        balance = balance + amount;\n"
        "        hits = hits + 1;\n"
        "        log();\n"
        "    }\n"
        "    private Void log() {\n"
        "        println(\"log {owner}: {balance} hits={hits}\");\n"
        "    }\n"
        "    Int getBalance() { return this.balance; }\n"
        "    Int getHits() { return hits; }\n"
        "}\n"
        "class Base {\n"
        "    private String secret() { return \"base\"; }\n"
        "    String describe() { return secret(); }\n"
        "    private Int x = 1;\n"
        "    Int getX() { return x; }\n"
        "}\n"
        "class Derived extends Base {\n"
        "    String secret() { return \"derived\"; }\n"
        "    Int x = 2;\n"
        "    Int getOwnX() { return x; }\n"
        "}\n"
        "Void main() {\n"
        "    Account a = Account(10, \"ann\");\n"
        "    a.deposit(5);\n"
        "    println(a.getBalance() + a.getHits());\n"
        "    Base b = Derived();\n"
        "    println(b.describe());\n"
        "    Derived d = Derived();\n"
        "    println(d.secret());\n"
        "    println(d.getX() + d.getOwnX());\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(sema_private_access_errors) {
    const DiagnosticBag bag = analyze_source(
        "interface Named {\n"
        "    String name();\n"
        "    private String hidden();\n"
        "}\n"
        "class Account(private Int balance, final String owner) implements Named {\n"
        "    private Int hits = 0;\n"
        "    String name() { return owner; }\n"
        "    private String secret() { return \"s\"; }\n"
        "    private Void touch() {\n"
        "        println(balance);\n"
        "    }\n"
        "}\n"
        "class Bad extends Account(1, \"bad\") {\n"
        "    Void peek() {\n"
        "        println(balance);\n"
        "        println(hits);\n"
        "        touch();\n"
        "    }\n"
        "    private String name() { return \"bad\"; }\n"
        "}\n"
        "class InterfaceFail implements Named {\n"
        "    private String name() { return \"x\"; }\n"
        "}\n"
        "Void main() {\n"
        "    Account a = Account(10, \"ann\");\n"
        "    println(a.balance);\n"
        "    a.balance = 5;\n"
        "    a.touch();\n"
        "    println(a.secret());\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T035"), 2U);
    CHECK_EQ(count_code(bag, "T034"), 7U);
    CHECK_EQ(count_code(bag, "T028"), 3U);
    CHECK(any_message_contains(bag, "interface method 'Named.hidden' cannot be private"));
    CHECK(any_message_contains(bag,
                               "method 'Bad.name' cannot reduce visibility of inherited method 'Account.name'"));
    CHECK(any_message_contains(bag, "class 'Account' does not implement method 'hidden' required by interface 'Named'"));
    CHECK(any_message_contains(bag, "class 'InterfaceFail' does not implement method 'name' required by interface 'Named'"));
    CHECK(any_message_contains(bag, "field 'balance' of class 'Account' is private"));
    CHECK(any_message_contains(bag, "field 'hits' of class 'Account' is private"));
    CHECK(any_message_contains(bag, "method 'Account.touch' is private"));
    CHECK(any_message_contains(bag, "method 'Account.secret' is private"));
    CHECK_EQ(count_code(bag, "T001"), 0U);
}

TEST_CASE(vm_visibility_and_private_dispatch) {
    const RunResult result = run_source(
        "interface Named {\n"
        "    String name();\n"
        "}\n"
        "class Account(private Int balance, final String owner) implements Named {\n"
        "    private Int hits = 0;\n"
        "    String name() { return owner; }\n"
        "    Void deposit(Int amount) {\n"
        "        balance = balance + amount;\n"
        "        hits = hits + 1;\n"
        "        log();\n"
        "    }\n"
        "    private Void log() {\n"
        "        println(\"log {owner}: {balance} hits={hits}\");\n"
        "    }\n"
        "    Int getBalance() { return this.balance; }\n"
        "    Int getHits() { return hits; }\n"
        "}\n"
        "class Base {\n"
        "    private String secret() { return \"base\"; }\n"
        "    String describe() { return secret(); }\n"
        "    private Int x = 1;\n"
        "    Int getX() { return x; }\n"
        "}\n"
        "class Derived extends Base {\n"
        "    String secret() { return \"derived\"; }\n"
        "    Int x = 2;\n"
        "    Int getOwnX() { return x; }\n"
        "}\n"
        "class Other {\n"
        "    private String secret() { return \"other\"; }\n"
        "    String call() { return secret(); }\n"
        "}\n"
        "Void main() {\n"
        "    Account a = Account(10, \"ann\");\n"
        "    a.deposit(5);\n"
        "    println(a.getBalance());\n"
        "    println(a.getHits());\n"
        "    Named n = a;\n"
        "    println(n.name());\n"
        "    Base b = Derived();\n"
        "    println(b.describe());\n"
        "    Derived d = Derived();\n"
        "    println(d.describe());\n"
        "    println(d.secret());\n"
        "    println(d.getX());\n"
        "    println(d.getOwnX());\n"
        "    Other o = Other();\n"
        "    println(o.call());\n"
        "}\n");
    if (!result.compiled) {
        for (const Diagnostic& diagnostic : result.diagnostics) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("log ann: 15 hits=1\n"
                         "15\n"
                         "1\n"
                         "ann\n"
                         "base\n"
                         "base\n"
                         "derived\n"
                         "1\n"
                         "2\n"
                         "other\n"));
}
