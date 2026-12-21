#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "format/bytecode_codec.hpp"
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
    if (!bag.has_errors()) {
        CompiledProgram compiled = compile_units(sources, units, entry, bag, true);
        result.diagnostics = bag.all();
        if (compiled.ok()) {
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
        }
    } else {
        result.diagnostics = bag.all();
    }
    return result;
}

} // namespace

TEST_CASE(parser_interface_default_methods) {
    const Parsed parsed = parse_source(
        "interface Greeter {\n"
        "    String name();\n"
        "    String greet() {\n"
        "        return \"hello {name()}\";\n"
        "    }\n"
        "    Int plus(Int a, Int b) { return a + b; }\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.interfaces.size(), 1U);
    const auto& methods = parsed.program.interfaces[0].methods;
    CHECK_EQ(methods.size(), 3U);
    CHECK(methods[0].body == nullptr);
    CHECK_EQ(methods[0].name, std::string("name"));
    CHECK(methods[1].body != nullptr);
    CHECK_EQ(methods[1].body->statements.size(), 1U);
    CHECK_EQ(methods[1].name, std::string("greet"));
    CHECK(methods[2].body != nullptr);
    CHECK_EQ(methods[2].params.size(), 2U);
}

TEST_CASE(sema_default_methods_accept_valid_program) {
    const DiagnosticBag bag = analyze_source(
        "Int helper(Int a, Int b) {\n"
        "    return a * 10 + b;\n"
        "}\n"
        "interface Greeter {\n"
        "    String name();\n"
        "    String greet() {\n"
        "        return \"hello {name()}\";\n"
        "    }\n"
        "    String excited() {\n"
        "        return this.greet() + \"!\";\n"
        "    }\n"
        "    Int score(Int bonus) {\n"
        "        return helper(bonus, 1);\n"
        "    }\n"
        "}\n"
        "class Person(final String name) implements Greeter {\n"
        "    String name() { return name; }\n"
        "    String both() {\n"
        "        return greet() + \"/\" + excited() + \"/\" + name();\n"
        "    }\n"
        "}\n"
        "class Shouter(final String name) implements Greeter {\n"
        "    String name() { return name; }\n"
        "    String greet() { return \"HI {name()}\"; }\n"
        "}\n"
        "class Quiet(final String name) implements Greeter {\n"
        "    String name() { return name; }\n"
        "    String excited() { return \"quiet:{name()}\"; }\n"
        "}\n"
        "interface Base {\n"
        "    String label();\n"
        "    String tag() { return \"base:{label()}\"; }\n"
        "}\n"
        "interface Left {\n"
        "    String tag() { return \"left\"; }\n"
        "}\n"
        "interface Right {\n"
        "    String tag() { return \"right\"; }\n"
        "}\n"
        "interface Child extends Base {\n"
        "    String tag() { return \"child:{label()}\"; }\n"
        "}\n"
        "interface Diamond extends Base, Child {\n"
        "}\n"
        "class Override implements Left, Right {\n"
        "    String tag() { return \"explicit\"; }\n"
        "}\n"
        "Void main() {\n"
        "    Greeter g = Person(\"ann\");\n"
        "    println(g.greet());\n"
        "    println(g.excited());\n"
        "    println(g.score(4));\n"
        "    println(match (g) {\n"
        "        Person p => p.both(),\n"
        "        _ => \"other\",\n"
        "    });\n"
        "    Override o = Override();\n"
        "    println(o.tag());\n"
        "}\n");
    if (!bag.empty()) {
        for (const Diagnostic& diagnostic : bag.all()) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(bag.empty());
}

TEST_CASE(sema_default_method_conflicts_and_errors) {
    {
        const DiagnosticBag bag = analyze_source(
            "interface I {\n"
            "    String d() { return \"i\"; }\n"
            "}\n"
            "interface J {\n"
            "    String d() { return \"j\"; }\n"
            "}\n"
            "interface K extends I, J {\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T039"), 1U);
        CHECK(any_message_contains(
            bag, "interface 'K' inherits conflicting default methods for 'd' from 'I' and 'J'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "interface I {\n"
            "    String d() { return \"i\"; }\n"
            "}\n"
            "interface J {\n"
            "    String d() { return \"j\"; }\n"
            "}\n"
            "interface K extends I, J {\n"
            "    String d() { return \"k\"; }\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK(bag.empty());
    }
    {
        const DiagnosticBag bag = analyze_source(
            "interface I {\n"
            "    String d();\n"
            "}\n"
            "interface J {\n"
            "    String d() { return \"j\"; }\n"
            "}\n"
            "interface K extends I, J {\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T039"), 1U);
        CHECK(any_message_contains(
            bag, "interface 'K' inherits abstract and default declarations for 'd'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "interface I {\n"
            "    String d();\n"
            "}\n"
            "interface J {\n"
            "    String d() { return \"j\"; }\n"
            "}\n"
            "interface K extends I, J {\n"
            "    String d();\n"
            "}\n"
            "class C implements K {\n"
            "    String d() { return \"c\"; }\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK(bag.empty());
    }
    {
        const DiagnosticBag bag = analyze_source(
            "interface I {\n"
            "    String d() { return \"i\"; }\n"
            "}\n"
            "interface J {\n"
            "    String d() { return \"j\"; }\n"
            "}\n"
            "class C implements I, J {\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T039"), 1U);
        CHECK(count_code(bag, "T028") == 0U);
        CHECK(any_message_contains(
            bag, "class 'C' inherits conflicting default methods for 'd' from 'I' and 'J'"));
        CHECK(any_message_contains(bag, "override 'd' in 'C'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "interface I {\n"
            "    String d() { return \"i\"; }\n"
            "}\n"
            "interface J {\n"
            "    String d() { return \"j\"; }\n"
            "}\n"
            "class C implements I, J {\n"
            "    String d() { return \"c\"; }\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK(bag.empty());
    }
    {
        const DiagnosticBag bag = analyze_source(
            "interface I {\n"
            "    String d();\n"
            "}\n"
            "interface J {\n"
            "    String d() { return \"j\"; }\n"
            "}\n"
            "class C implements I, J {\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T039"), 1U);
        CHECK(any_message_contains(
            bag, "class 'C' inherits abstract and default declarations for 'd'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "interface I {\n"
            "    String d() { return \"i\"; }\n"
            "}\n"
            "class C implements I {\n"
            "    Int d() { return 1; }\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T028"), 1U);
        CHECK(any_message_contains(bag, "does not match the signature required by interface 'I.d'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "interface I {\n"
            "    Int f() {\n"
            "        if (true) {\n"
            "            return 1;\n"
            "        }\n"
            "    }\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T008"), 1U);
        CHECK(any_message_contains(bag, "must return a value of type Int on all paths"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "interface I {\n"
            "    private String d() { return \"i\"; }\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T035"), 1U);
    }
}

TEST_CASE(vm_interface_default_methods_dispatch) {
    const RunResult result = run_source(
        "interface Greeter {\n"
        "    String name();\n"
        "    String greet() { return \"hello {name()}\"; }\n"
        "    String excited() { return this.greet() + \"!\"; }\n"
        "}\n"
        "class Person(final String name) implements Greeter {\n"
        "    String name() { return name; }\n"
        "    String both() { return greet() + \"/\" + excited() + \"/\" + name(); }\n"
        "}\n"
        "class Shouter(final String name) implements Greeter {\n"
        "    String name() { return name; }\n"
        "    String greet() { return \"HI {name()}\"; }\n"
        "}\n"
        "class Quiet(final String name) implements Greeter {\n"
        "    String name() { return name; }\n"
        "    String excited() { return \"quiet:{name()}\"; }\n"
        "}\n"
        "interface Base {\n"
        "    String label();\n"
        "    String tag() { return \"base:{label()}\"; }\n"
        "}\n"
        "interface Left {\n"
        "    String tag() { return \"left\"; }\n"
        "}\n"
        "interface Right {\n"
        "    String tag() { return \"right\"; }\n"
        "}\n"
        "interface Child extends Base {\n"
        "    String tag() { return \"child:{label()}\"; }\n"
        "}\n"
        "interface Diamond extends Base, Child {\n"
        "}\n"
        "class ChildImpl(final String label) implements Diamond {\n"
        "    String label() { return label; }\n"
        "}\n"
        "class ExplicitImpl implements Left, Right {\n"
        "    String tag() { return \"explicit\"; }\n"
        "}\n"
        "String show(Greeter g) { return g.greet(); }\n"
        "Void main() {\n"
        "    Greeter p = Person(\"ann\");\n"
        "    println(p.greet());\n"
        "    println(p.excited());\n"
        "    println(show(p));\n"
        "    Person person = Person(\"pat\");\n"
        "    println(person.both());\n"
        "    Greeter s = Shouter(\"bob\");\n"
        "    println(s.greet());\n"
        "    println(s.excited());\n"
        "    Greeter q = Quiet(\"cy\");\n"
        "    println(q.excited());\n"
        "    Child child = ChildImpl(\"kid\");\n"
        "    println(child.tag());\n"
        "    Diamond diamond = ChildImpl(\"dia\");\n"
        "    println(diamond.tag());\n"
        "    ExplicitImpl e = ExplicitImpl();\n"
        "    println(e.tag());\n"
        "}\n");
    if (!result.compiled && !result.runtime_error) {
        for (const Diagnostic& diagnostic : result.diagnostics) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("hello ann\n"
                         "hello ann!\n"
                         "hello ann\n"
                         "hello pat/hello pat!/pat\n"
                         "HI bob\n"
                         "HI bob!\n"
                         "quiet:cy\n"
                         "child:kid\n"
                         "child:dia\n"
                         "explicit\n"));
}

TEST_CASE(vm_default_methods_across_packages) {
    const RunResult result = run_units({
        {"base.vela",
         "package p.base;\n"
         "public interface Greeter {\n"
         "    String name();\n"
         "    String greet() { return \"hello {name()}\"; }\n"
         "    String excited() { return this.greet() + \"!\"; }\n"
         "}\n"
         "public String welcome(Greeter g) { return g.greet(); }\n"},
        {"impl.vela",
         "package p.impl;\n"
         "import p.base.Greeter;\n"
         "public class Person(final String name) implements Greeter {\n"
         "    String name() { return name; }\n"
         "    String both() { return excited(); }\n"
         "}\n"},
        {"main.vela",
         "package p.main;\n"
         "import p.base.Greeter;\n"
         "import p.base.welcome;\n"
         "import p.impl.Person;\n"
         "Void main() {\n"
         "    Greeter g = Person(\"ann\");\n"
         "    println(welcome(g));\n"
         "    println(g.excited());\n"
         "    println(Person(\"bob\").both());\n"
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
             std::string("hello ann\n"
                         "hello ann!\n"
                         "hello bob!\n"));
}

TEST_CASE(format_codec_round_trips_default_methods) {
    const std::string source =
        "interface Greeter {\n"
        "    String name();\n"
        "    String greet() { return \"hello {name()}\"; }\n"
        "}\n"
        "class Person(final String name) implements Greeter {\n"
        "    String name() { return name; }\n"
        "}\n"
        "Void main() {\n"
        "    Greeter g = Person(\"vela\");\n"
        "    println(g.greet());\n"
        "}\n";
    SourceManager sources;
    const FileId file = sources.add("defaults.vela", source);
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, true);
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }
    CompiledArtifact artifact;
    artifact.program = *compiled.bytecode;
    artifact.sources.push_back(SourceSnapshot{"defaults.vela", sources.get(file).text});
    std::string encoded;
    std::string error;
    CHECK(encode_artifact(artifact, encoded, error));
    std::optional<CompiledArtifact> decoded = decode_artifact(encoded, error);
    CHECK(decoded.has_value());
    if (!decoded) {
        return;
    }
    std::ostringstream output;
    Vm vm(decoded->program, output);
    auto run = vm.run();
    CHECK(run.has_value());
    CHECK_EQ(output.str(), std::string("hello vela\n"));
}
