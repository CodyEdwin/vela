#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "front/ast.hpp"
#include "front/lexer.hpp"
#include "front/parser.hpp"
#include "middle/pipeline.hpp"
#include "vm/vm.hpp"

#include <sstream>
#include <string>
#include <utility>
#include <vector>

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

DiagnosticBag analyze_units(std::vector<std::pair<std::string, std::string>> files,
                            std::size_t entry = 0) {
    SourceManager sources;
    DiagnosticBag bag;
    std::vector<CompilationUnit> units;
    for (const auto& [name, text] : files) {
        const FileId file = sources.add(name, text);
        Lexer lexer(file, sources.get(file).text, bag);
        std::vector<Token> tokens = lexer.tokenize();
        if (bag.has_errors()) {
            break;
        }
        Parser parser(tokens, bag);
        Program program = parser.parse_program();
        units.push_back(CompilationUnit{file, std::move(program)});
        if (bag.has_errors()) {
            break;
        }
    }
    if (!bag.has_errors()) {
        (void)compile_units(sources, units, entry, bag, true);
    }
    return bag;
}

RunResult run_units(std::vector<std::pair<std::string, std::string>> files,
                    std::size_t entry = 0) {
    SourceManager sources;
    DiagnosticBag bag;
    std::vector<CompilationUnit> units;
    for (const auto& [name, text] : files) {
        const FileId file = sources.add(name, text);
        Lexer lexer(file, sources.get(file).text, bag);
        std::vector<Token> tokens = lexer.tokenize();
        if (bag.has_errors()) {
            break;
        }
        Parser parser(tokens, bag);
        Program program = parser.parse_program();
        units.push_back(CompilationUnit{file, std::move(program)});
        if (bag.has_errors()) {
            break;
        }
    }
    RunResult result;
    if (bag.has_errors()) {
        result.diagnostics = bag.all();
        return result;
    }
    CompiledProgram compiled = compile_units(sources, units, entry, bag, true);
    result.diagnostics = bag.all();
    if (!compiled.ok()) {
        return result;
    }
    std::ostringstream output;
    Vm vm(*compiled.bytecode, output);
    auto run = vm.run();
    result.output = output.str();
    if (!run) {
        result.runtime_error = true;
        result.error_code = run.error().code;
        result.error_message = run.error().message;
    } else {
        result.compiled = true;
    }
    return result;
}

} // namespace

TEST_CASE(parser_top_level_public_modifiers) {
    const Parsed parsed = parse_source(
        "public class A {\n"
        "}\n"
        "public interface B {\n"
        "}\n"
        "public enum C {\n"
        "    One,\n"
        "}\n"
        "public record D(Int x);\n"
        "public sealed class E permits F {\n"
        "}\n"
        "class F extends E {\n"
        "}\n"
        "public sealed interface G permits H {\n"
        "}\n"
        "class H implements G {\n"
        "}\n"
        "public Void helper() {\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.classes.size(), 4U);
    CHECK(parsed.program.classes[0].is_public);
    CHECK_EQ(parsed.program.classes[1].name, std::string("E"));
    CHECK(parsed.program.classes[1].is_public);
    CHECK(parsed.program.classes[1].is_sealed);
    CHECK_EQ(parsed.program.classes[2].name, std::string("F"));
    CHECK(!parsed.program.classes[2].is_public);
    CHECK(parsed.program.interfaces[0].is_public);
    CHECK(parsed.program.interfaces[1].is_public);
    CHECK(parsed.program.interfaces[1].is_sealed);
    CHECK(parsed.program.enums[0].is_public);
    CHECK(parsed.program.records[0].is_public);
    CHECK_EQ(parsed.program.functions.size(), 2U);
    CHECK(parsed.program.functions[0].is_public);
    CHECK_EQ(parsed.program.functions[0].name, std::string("helper"));
    CHECK(!parsed.program.functions[1].is_public);
}

TEST_CASE(parser_top_level_visibility_errors) {
    {
        const Parsed parsed = parse_source(
            "private class Hidden {\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(parsed.diagnostics.error_count(), 1U);
        CHECK_EQ(count_code(parsed.diagnostics, "P001"), 1U);
        CHECK(any_message_contains(
            parsed.diagnostics,
            "'private' is not allowed on top-level declarations; top-level declarations are "
            "package-private by default (use 'public' to export)"));
    }
    {
        const Parsed parsed = parse_source(
            "public 123\n"
            "Void main() {\n"
            "}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P001"));
        CHECK(any_message_contains(parsed.diagnostics,
                                   "expected a top-level declaration after 'public'"));
    }
    {
        // Explicit public on class/interface members remains valid.
        const Parsed parsed = parse_source(
            "public class Box {\n"
            "    public Int value = 1;\n"
            "    public Int get() { return value; }\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK(parsed.diagnostics.empty());
        CHECK(parsed.program.classes[0].is_public);
    }
}

TEST_CASE(sema_top_level_visibility_valid_same_package_and_public_exports) {
    const RunResult result = run_units({
        {"lib.vela",
         "package p.lib;\n"
         "class Hidden(final Int value) {\n"
         "    Int get() { return value; }\n"
         "}\n"
         "Int secret() { return 7; }\n"
         "public class Open(final String name) {\n"
         "    String name() { return name; }\n"
         "}\n"
         "public interface Named {\n"
         "    String label();\n"
         "}\n"
         "public enum Kind {\n"
         "    A,\n"
         "    B,\n"
         "}\n"
         "public record Pair(Int a, Int b);\n"
         "public Int api() { return 42; }\n"
         "public String samePackage() {\n"
         "    Hidden h = Hidden(3);\n"
         "    return \"hidden={h.get()} secret={secret()}\";\n"
         "}\n"},
        {"lib_extra.vela",
         "package p.lib;\n"
         "String helper() {\n"
         "    Hidden h = Hidden(5);\n"
         "    return \"helper={h.get()}\";\n"
         "}\n"},
        {"main.vela",
         "package p.app;\n"
         "import p.lib.Open;\n"
         "import p.lib.Named;\n"
         "import p.lib.Kind;\n"
         "import p.lib.Pair;\n"
         "import p.lib.api;\n"
         "import p.lib.samePackage;\n"
         "class AppNamed implements Named {\n"
         "    String label() { return \"app\"; }\n"
         "}\n"
         "String show(Named n) { return n.label(); }\n"
         "Void main() {\n"
         "    Open o = Open(\"open\");\n"
         "    println(o.name());\n"
         "    println(api());\n"
         "    println(samePackage());\n"
         "    println(Kind.B);\n"
         "    println(Pair(1, 2));\n"
         "    println(show(AppNamed()));\n"
         "    p.lib.Open qualified = Open(\"q\");\n"
         "    println(qualified.name());\n"
         "}\n"},
    }, 2);
    if (!result.compiled && !result.runtime_error) {
        for (const Diagnostic& diagnostic : result.diagnostics) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("open\n"
                         "42\n"
                         "hidden=3 secret=7\n"
                         "p.lib.Kind.B\n"
                         "p.lib.Pair(1, 2)\n"
                         "app\n"
                         "q\n"));
}

TEST_CASE(sema_top_level_visibility_errors_across_packages) {
    {
        const DiagnosticBag bag = analyze_units({
            {"lib.vela",
             "package p.lib;\n"
             "class Hidden {\n"
             "}\n"},
            {"main.vela",
             "package p.app;\n"
             "import p.lib.Hidden;\n"
             "Void main() {\n"
             "}\n"},
        }, 1);
        CHECK_EQ(count_code(bag, "M005"), 1U);
        CHECK(any_message_contains(
            bag, "declaration 'Hidden' in package 'p.lib' is not public and cannot be imported"));
    }
    {
        const DiagnosticBag bag = analyze_units({
            {"lib.vela",
             "package p.lib;\n"
             "Int secret() { return 1; }\n"},
            {"main.vela",
             "package p.app;\n"
             "import p.lib.secret;\n"
             "Void main() {\n"
             "}\n"},
        }, 1);
        CHECK_EQ(count_code(bag, "M005"), 1U);
        CHECK(any_message_contains(
            bag, "declaration 'secret' in package 'p.lib' is not public and cannot be imported"));
    }
    {
        const DiagnosticBag bag = analyze_units({
            {"lib.vela",
             "package p.lib;\n"
             "class Hidden {\n"
             "}\n"},
            {"main.vela",
             "package p.app;\n"
             "import p.lib.*;\n"
             "Void main() {\n"
             "    Hidden? value = null;\n"
             "}\n"},
        }, 1);
        CHECK_EQ(count_code(bag, "M005"), 1U);
        CHECK(any_message_contains(bag, "declaration 'Hidden' in package 'p.lib' is not public"));
    }
    {
        const DiagnosticBag bag = analyze_units({
            {"lib.vela",
             "package p.lib;\n"
             "class Hidden {\n"
             "}\n"},
            {"main.vela",
             "package p.app;\n"
             "Void main() {\n"
             "    p.lib.Hidden? value = null;\n"
             "}\n"},
        }, 1);
        CHECK_EQ(count_code(bag, "M005"), 1U);
        CHECK(any_message_contains(bag, "declaration 'Hidden' in package 'p.lib' is not public"));
    }
    {
        const DiagnosticBag bag = analyze_units({
            {"lib.vela",
             "package p.lib;\n"
             "class Hidden {\n"
             "}\n"},
            {"main.vela",
             "package p.app;\n"
             "class Child extends p.lib.Hidden {\n"
             "}\n"
             "Void main() {\n"
             "}\n"},
        }, 1);
        CHECK_EQ(count_code(bag, "M005"), 1U);
        CHECK(any_message_contains(bag, "declaration 'Hidden' in package 'p.lib' is not public"));
    }
    {
        // Package-private declarations are still accessible from another file
        // in the same package (no M005).
        const DiagnosticBag bag = analyze_units({
            {"one.vela",
             "package p.same;\n"
             "class Helper {\n"
             "    Int get() { return 3; }\n"
             "}\n"},
            {"two.vela",
             "package p.same;\n"
             "Void main() {\n"
             "    Helper h = Helper();\n"
             "    println(h.get());\n"
             "}\n"},
        }, 1);
        CHECK(bag.empty());
    }
}
