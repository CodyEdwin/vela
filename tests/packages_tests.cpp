#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "front/ast.hpp"
#include "front/lexer.hpp"
#include "front/parser.hpp"
#include "middle/pipeline.hpp"

#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace vela;
using namespace vela_test;

namespace {

DiagnosticBag parse_units(SourceManager& sources, std::vector<std::pair<std::string, std::string>>& files,
                          std::vector<CompilationUnit>& units) {
    DiagnosticBag bag;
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
    return bag;
}

DiagnosticBag analyze_units(std::vector<std::pair<std::string, std::string>> files,
                            std::size_t entry = 0) {
    SourceManager sources;
    std::vector<CompilationUnit> units;
    DiagnosticBag bag = parse_units(sources, files, units);
    if (bag.has_errors()) {
        return bag;
    }
    (void)compile_units(sources, units, entry, bag, true);
    return bag;
}

RunResult run_units(std::vector<std::pair<std::string, std::string>> files,
                    std::size_t entry = 0) {
    SourceManager sources;
    std::vector<CompilationUnit> units;
    DiagnosticBag bag = parse_units(sources, files, units);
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

struct ParsedSingle {
    Program program;
    DiagnosticBag diagnostics;
};

ParsedSingle parse_single(const std::string& source) {
    DiagnosticBag bag;
    Lexer lexer(0, source, bag);
    std::vector<Token> tokens = lexer.tokenize();
    Parser parser(tokens, bag);
    Program program = parser.parse_program();
    return ParsedSingle{std::move(program), std::move(bag)};
}

} // namespace

TEST_CASE(parser_package_and_import_syntax) {
    const ParsedSingle parsed = parse_single(
        "// leading comment\n"
        "package com.example.app;\n"
        "import com.example.util.Helper;\n"
        "import com.example.util.*;\n"
        "com.example.util.Point? pick(com.example.util.Point input) {\n"
        "    return input;\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK(parsed.program.package.has_value());
    CHECK_EQ(parsed.program.package->name, std::string("com.example.app"));
    CHECK_EQ(parsed.program.package->parts.size(), 3U);
    CHECK_EQ(parsed.program.package->parts[2], std::string("app"));
    CHECK_EQ(parsed.program.imports.size(), 2U);
    CHECK(!parsed.program.imports[0].wildcard);
    CHECK_EQ(parsed.program.imports[0].segments.size(), 4U);
    CHECK_EQ(parsed.program.imports[0].segments[3], std::string("Helper"));
    CHECK(parsed.program.imports[1].wildcard);
    CHECK_EQ(parsed.program.imports[1].segments.size(), 3U);
    const FunctionDecl& fn = parsed.program.functions[0];
    CHECK(fn.return_type.has_value());
    CHECK_EQ(fn.return_type->name, std::string("com.example.util.Point"));
    CHECK(fn.return_type->nullable);
    CHECK_EQ(fn.params[0].type.name, std::string("com.example.util.Point"));
}

TEST_CASE(parser_package_and_import_errors) {
    {
        const ParsedSingle parsed = parse_single(
            "Void main() {\n"
            "}\n"
            "package late.pkg;\n");
        CHECK_EQ(count_code(parsed.diagnostics, "P001"), 1U);
        CHECK(any_message_contains(parsed.diagnostics,
                                   "package declaration must be the first declaration in the file"));
    }
    {
        const ParsedSingle parsed = parse_single(
            "package p;\n"
            "Void main() {\n"
            "}\n"
            "import p.Other;\n");
        CHECK_EQ(count_code(parsed.diagnostics, "P001"), 1U);
        CHECK(any_message_contains(parsed.diagnostics,
                                   "import declarations must appear before other declarations"));
    }
    {
        const ParsedSingle parsed = parse_single("package a.b\nVoid main() {\n}\n");
        CHECK_EQ(count_code(parsed.diagnostics, "P006"), 1U);
        CHECK(any_message_contains(parsed.diagnostics, "expected ';' after package declaration"));
    }
    {
        const ParsedSingle parsed = parse_single("import a.b.C\nVoid main() {\n}\n");
        CHECK_EQ(count_code(parsed.diagnostics, "P006"), 1U);
        CHECK(any_message_contains(parsed.diagnostics, "expected ';' after import declaration"));
    }
    {
        const ParsedSingle parsed = parse_single("package ;\nVoid main() {\n}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P001"));
        CHECK(any_message_contains(parsed.diagnostics, "expected a package name after 'package'"));
    }
}

TEST_CASE(sema_import_resolution_errors) {
    {
        const DiagnosticBag bag = analyze_units({
            {"pa.vela",
             "package p.a;\n"
             "public class Thing { }\n"
             "public class Tool { }\n"
             "public Int value() { return 1; }\n"},
            {"pb.vela",
             "package p.b;\n"
             "public class Thing { }\n"
             "public class Tool { }\n"
             "public Int value() { return 2; }\n"},
            {"main.vela",
             "package p.main;\n"
             "import p.a.Thing;\n"
             "import p.b.Thing;\n"
             "import p.a.*;\n"
             "import p.b.*;\n"
             "Void main() {\n"
             "    Tool? t = null;\n"
             "}\n"},
        }, 2);
        CHECK_EQ(count_code(bag, "M002"), 2U);
        CHECK(any_message_contains(bag,
                                   "import of 'Thing' from 'p.b' conflicts with import from 'p.a'"));
        CHECK(any_message_contains(bag,
                                   "reference to 'Tool' is ambiguous between packages 'p.a' and 'p.b'"));
    }
    {
        const DiagnosticBag bag = analyze_units({
            {"pa.vela", "package p.a;\npublic class Thing { }\n"},
            {"own.vela",
             "package p.own;\n"
             "import p.a.Thing;\n"
             "class Thing { }\n"
             "Void main() {\n"
             "}\n"},
        }, 1);
        CHECK_EQ(count_code(bag, "M002"), 1U);
        CHECK(any_message_contains(bag,
                                   "imported declaration 'Thing' conflicts with declaration in package 'p.own'"));
    }
    {
        const DiagnosticBag bag = analyze_units({
            {"pa.vela", "package p.a;\npublic class Thing { }\n"},
            {"main.vela",
             "package p.main;\n"
             "import missing.pkg.Nope;\n"
             "import p.a.Nope;\n"
             "import Single;\n"
             "Void main() {\n"
             "}\n"},
        }, 1);
        CHECK_EQ(count_code(bag, "M001"), 3U);
        CHECK(any_message_contains(bag, "cannot import 'missing.pkg.Nope': unknown package 'missing.pkg'"));
        CHECK(any_message_contains(bag, "package 'p.a' has no declaration 'Nope'"));
        CHECK(any_message_contains(bag, "invalid import 'Single'"));
    }
    {
        const DiagnosticBag bag = analyze_units({
            {"bad.vela",
             "package p.bad;\n"
             "class Int { }\n"
             "Void print() {\n"
             "}\n"
             "Void main() {\n"
             "}\n"},
        });
        CHECK_EQ(count_code(bag, "T009"), 2U);
        CHECK(any_message_contains(bag, "class name 'p.bad.Int' conflicts with a built-in name"));
        CHECK(any_message_contains(bag, "function name 'p.bad.print' is reserved for a builtin"));
    }
}

TEST_CASE(sema_import_precedence_and_cross_package_names) {
    {
        const DiagnosticBag bag = analyze_units({
            {"pa.vela", "package p.a;\npublic class Tool { Int id() { return 1; } }\n"},
            {"pb.vela", "package p.b;\npublic class Tool { Int id() { return 2; } }\n"},
            {"main.vela",
             "package p.main;\n"
             "import p.b.Tool;\n"
             "import p.a.*;\n"
             "import p.b.*;\n"
             "Void main() {\n"
             "    Tool t = Tool();\n"
             "    println(t.id());\n"
             "}\n"},
        }, 2);
        CHECK(bag.empty());
    }
    {
        // Same simple names in different packages are distinct declarations.
        const DiagnosticBag bag = analyze_units({
            {"pa.vela", "package p.a;\npublic class Thing { }\n"},
            {"pb.vela", "package p.b;\npublic class Thing { }\n"},
            {"main.vela",
             "package p.main;\n"
             "import p.a.Thing;\n"
             "Void main() {\n"
             "    p.b.Thing? other = null;\n"
             "    Thing t = Thing();\n"
             "}\n"},
        }, 2);
        CHECK(bag.empty());
    }
    {
        // Duplicate declarations across files of the same package are rejected.
        const DiagnosticBag bag = analyze_units({
            {"one.vela", "package p.same;\nclass Thing { }\n"},
            {"two.vela", "package p.same;\nclass Thing { }\n"},
            {"main.vela", "package p.same;\nVoid main() {\n}\n"},
        }, 2);
        CHECK_EQ(count_code(bag, "T009"), 1U);
        CHECK(any_message_contains(bag, "duplicate class 'p.same.Thing'"));
    }
    {
        // Wildcard imports are only ambiguous when the name is actually used.
        const DiagnosticBag bag = analyze_units({
            {"pa.vela", "package p.a;\npublic class OnlyA { }\n"},
            {"pb.vela", "package p.b;\npublic class OnlyB { }\n"},
            {"main.vela",
             "package p.main;\n"
             "import p.a.*;\n"
             "import p.b.*;\n"
             "Void main() {\n"
             "    OnlyA a = OnlyA();\n"
             "    OnlyB b = OnlyB();\n"
             "}\n"},
        }, 2);
        CHECK(bag.empty());
    }
}

TEST_CASE(sema_fully_qualified_extends_and_implements) {
    const DiagnosticBag bag = analyze_units({
        {"base.vela",
         "package p.base;\n"
         "public interface Greeter {\n"
         "    String greet();\n"
         "}\n"
         "public class Base {\n"
         "    String greet() { return \"base\"; }\n"
         "}\n"},
        {"main.vela",
         "package p.app;\n"
         "class Child extends p.base.Base implements p.base.Greeter {\n"
         "    String greet() { return \"child\"; }\n"
         "}\n"
         "Void main() {\n"
         "    p.base.Greeter g = Child();\n"
         "    println(g.greet());\n"
         "}\n"},
    }, 1);
    CHECK(bag.empty());
}

TEST_CASE(sema_sealed_types_across_packages) {
    {
        const RunResult result = run_units({
            {"base.vela",
             "package p.base;\n"
             "public sealed interface Shape permits p.impl.Circle {\n"
             "}\n"},
            {"impl.vela",
             "package p.impl;\n"
             "import p.base.Shape;\n"
             "public class Circle(final Int radius) implements Shape {\n"
             "}\n"},
            {"main.vela",
             "package p.main;\n"
             "import p.base.Shape;\n"
             "import p.impl.Circle;\n"
             "String describe(Shape shape) {\n"
             "    return match (shape) {\n"
             "        Circle c => \"circle {c.radius}\"\n"
             "    };\n"
             "}\n"
             "Void main() {\n"
             "    println(describe(Circle(4)));\n"
             "}\n"},
        }, 2);
        CHECK(result.compiled);
        CHECK(!result.runtime_error);
        CHECK_EQ(result.output, std::string("circle 4\n"));
    }
    {
        const DiagnosticBag bag = analyze_units({
            {"base.vela",
             "package p.base;\n"
             "public sealed class Base {\n"
             "}\n"},
            {"sub.vela",
             "package p.sub;\n"
             "import p.base.Base;\n"
             "class Sub extends Base {\n"
             "}\n"},
            {"main.vela",
             "package p.main;\n"
             "Void main() {\n"
             "}\n"},
        }, 2);
        CHECK_EQ(count_code(bag, "T038"), 1U);
        CHECK(any_message_contains(bag,
                                   "class 'p.sub.Sub' extends sealed class 'p.base.Base' from another package; list it in 'permits'"));
    }
}

TEST_CASE(vm_packages_imports_inheritance_and_entry_selection) {
    const RunResult result = run_units({
        {"util.vela",
         "package com.example.util;\n"
         "public enum Level {\n"
         "    Low,\n"
         "    High,\n"
         "}\n"
         "public record Pair(Int a, Int b);\n"
         "public interface Greeter {\n"
         "    String greet();\n"
         "}\n"
         "public class Base(final String label) implements Greeter {\n"
         "    String greet() { return \"base:{label}\"; }\n"
         "}\n"
         "public class Counter(private Int value) {\n"
         "    Void bump() { value = value + 1; }\n"
         "    Int get() { return value; }\n"
         "}\n"
         "public Int add(Int a, Int b) {\n"
         "    return a + b;\n"
         "}\n"
         "Void main() {\n"
         "    println(\"utility main must not run\");\n"
         "}\n"},
        {"extra.vela",
         "package com.example.app;\n"
         "String banner(String text) {\n"
         "    return \"[\" + text + \"]\";\n"
         "}\n"},
        {"main.vela",
         "package com.example.app;\n"
         "import com.example.util.*;\n"
         "class Friendly(final String who) extends Base(who) {\n"
         "    String greet() { return \"hi {who}\"; }\n"
         "}\n"
         "String show(Greeter g) {\n"
         "    return g.greet();\n"
         "}\n"
         "Void main() {\n"
         "    println(add(2, 3));\n"
         "    Counter c = Counter(5);\n"
         "    c.bump();\n"
         "    println(c.get());\n"
         "    println(Level.High);\n"
         "    Pair p = Pair(1, 2);\n"
         "    println(p == Pair(1, 2));\n"
         "    Friendly f = Friendly(\"vela\");\n"
         "    Base b = f;\n"
         "    println(show(f));\n"
         "    println(b.greet());\n"
         "    println(banner(\"ok\"));\n"
         "    com.example.util.Counter other = Counter(9);\n"
         "    println(other.get());\n"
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
             std::string("5\n"
                         "6\n"
                         "com.example.util.Level.High\n"
                         "true\n"
                         "hi vela\n"
                         "hi vela\n"
                         "[ok]\n"
                         "9\n"));
}

TEST_CASE(vm_default_package_imports_packaged_library) {
    const RunResult result = run_units({
        {"lib.vela",
         "package a.b.lib;\n"
         "public class Box(private Int value) {\n"
         "    Int get() { return value; }\n"
         "}\n"
         "public enum Color { Red, Blue }\n"
         "public Int twice(Int n) { return n * 2; }\n"},
        {"main.vela",
         "import a.b.lib.Box;\n"
         "import a.b.lib.twice;\n"
         "import a.b.lib.Color;\n"
         "Void main() {\n"
         "    Box b = Box(21);\n"
         "    println(twice(b.get()));\n"
         "    println(Color.Blue);\n"
         "}\n"},
    }, 1);
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("42\n"
                         "a.b.lib.Color.Blue\n"));
}
