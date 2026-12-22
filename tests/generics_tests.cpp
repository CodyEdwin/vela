#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "format/bytecode_codec.hpp"
#include "front/ast.hpp"
#include "front/ast_json.hpp"
#include "front/lexer.hpp"
#include "front/parser.hpp"
#include "middle/pipeline.hpp"
#include "vm/vm.hpp"

#include <iostream>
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

void dump_diagnostics(const DiagnosticBag& bag) {
    for (const Diagnostic& diagnostic : bag.all()) {
        std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
    }
}

void dump_diagnostics(const std::vector<Diagnostic>& diagnostics) {
    for (const Diagnostic& diagnostic : diagnostics) {
        std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
    }
}

bool has_function_name(const HirProgram& hir, const std::string& name) {
    for (const HirFunction& function : hir.functions) {
        if (function.name == name) {
            return true;
        }
    }
    return false;
}

std::size_t count_function_name(const HirProgram& hir, const std::string& name) {
    std::size_t count = 0;
    for (const HirFunction& function : hir.functions) {
        if (function.name == name) {
            ++count;
        }
    }
    return count;
}

const HirFunction* find_function(const HirProgram& hir, const std::string& name) {
    for (const HirFunction& function : hir.functions) {
        if (function.name == name) {
            return &function;
        }
    }
    return nullptr;
}

void run_main_and_check(const BytecodeProgram& bytecode, const std::string& expected) {
    std::ostringstream output;
    Vm vm(bytecode, output);
    auto run = vm.run();
    CHECK(run.has_value());
    CHECK_EQ(output.str(), expected);
}

void run_test_and_check(const BytecodeProgram& program, std::size_t test_index, bool expect_pass) {
    CHECK(test_index < program.tests.size());
    if (test_index >= program.tests.size()) {
        return;
    }
    BytecodeProgram single = program;
    single.main_index = program.tests[test_index].function_index;
    std::ostringstream output;
    Vm vm(single, output);
    auto run = vm.run();
    if (expect_pass) {
        CHECK(run.has_value());
    } else {
        CHECK(!run.has_value());
    }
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

TEST_CASE(parser_generic_function_declarations) {
    const Parsed parsed = parse_source(
        "T identity<T>(T value) { return value; }\n"
        "R combine<A, B, R>(A a, B b, R c) { return c; }\n"
        "List<T> grouped<T>(List<T> values, T fallback) { return values; }\n"
        "Void main() { }\n");
    if (!parsed.diagnostics.empty()) {
        dump_diagnostics(parsed.diagnostics);
    }
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.functions.size(), 4U);
    const FunctionDecl& identity = parsed.program.functions[0];
    CHECK_EQ(identity.name, std::string("identity"));
    CHECK_EQ(identity.type_params.size(), 1U);
    CHECK_EQ(identity.type_params[0], std::string("T"));
    CHECK_EQ(identity.params.size(), 1U);
    CHECK_EQ(identity.params[0].type.name, std::string("T"));
    const FunctionDecl& combine = parsed.program.functions[1];
    CHECK_EQ(combine.type_params.size(), 3U);
    CHECK_EQ(combine.type_params[0], std::string("A"));
    CHECK_EQ(combine.type_params[1], std::string("B"));
    CHECK_EQ(combine.type_params[2], std::string("R"));
    CHECK_EQ(combine.return_type->name, std::string("R"));
    const FunctionDecl& grouped = parsed.program.functions[2];
    CHECK_EQ(grouped.type_params.size(), 1U);
    CHECK_EQ(grouped.return_type->name, std::string("List"));
    CHECK_EQ(grouped.return_type->args.size(), 1U);
    CHECK_EQ(grouped.return_type->args[0].name, std::string("T"));
    CHECK(parsed.program.functions[3].type_params.empty());
}

TEST_CASE(parser_generic_function_errors) {
    {
        const Parsed parsed = parse_source(
            "T f<>(T x) { return x; }\n"
            "Void main() { }\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P004"));
        CHECK(any_message_contains(parsed.diagnostics,
                                   "expected a type parameter name after '<'"));
    }
    {
        const Parsed parsed = parse_source(
            "T f<T,>(T x) { return x; }\n"
            "Void main() { }\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P004"));
    }
    {
        const Parsed parsed = parse_source(
            "T f<T U>(T x) { return x; }\n"
            "Void main() { }\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P001"));
        CHECK(any_message_contains(parsed.diagnostics,
                                   "expected ',' or '>' after type parameter"));
    }
    {
        const Parsed parsed = parse_source(
            "T f<T>(T x { return x; }\n"
            "Void main() { }\n");
        CHECK(parsed.diagnostics.has_errors());
    }
}

TEST_CASE(ast_json_serializes_generic_type_params) {
    const Parsed parsed = parse_source(
        "R combine<A, B, R>(A a, B b, R c) { return c; }\n"
        "Void main() { }\n");
    CHECK(parsed.diagnostics.empty());
    SourceManager sources;
    const FileId file = sources.add("generics.vela",
        "R combine<A, B, R>(A a, B b, R c) { return c; }\n"
        "Void main() { }\n");
    (void)file;
    const std::string json = ast_to_json(parsed.program, sources);
    CHECK(json.find("\"typeParams\": [") != std::string::npos);
    CHECK(json.find("\"A\"") != std::string::npos);
    CHECK(json.find("\"B\"") != std::string::npos);
    CHECK(json.find("\"R\"") != std::string::npos);
    CHECK(json.find("\"name\": \"combine\"") != std::string::npos);
    CHECK(json.find("\"typeParams\": []") != std::string::npos);
}

TEST_CASE(sema_generic_monomorphization_and_caching) {
    const std::string source = R"(
class Animal(final String name) { }

T identity<T>(T value) {
    return value;
}

T identityTwice<T>(T value) {
    return identity(identity(value));
}

Void main() {
    println(identity(1));
    println(identity(2));
    println(identity("a"));
    println(identity("b"));
    println(identityTwice(true));
    Animal animal = Animal("x");
    Animal same = identity(animal);
    println(same.name);
}
)";
    SourceManager sources;
    const FileId file = sources.add("generics.vela", source);
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, true);
    if (!compiled.ok()) {
        dump_diagnostics(bag);
    }
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }
    CHECK(compiled.hir.has_value());
    const HirProgram& hir = *compiled.hir;
    CHECK(has_function_name(hir, "<generic:identity>"));
    CHECK(has_function_name(hir, "<generic:identityTwice>"));
    CHECK_EQ(count_function_name(hir, "identity<Int>"), 1U);
    CHECK_EQ(count_function_name(hir, "identity<String>"), 1U);
    CHECK_EQ(count_function_name(hir, "identity<Bool>"), 1U);
    CHECK_EQ(count_function_name(hir, "identity<Animal>"), 1U);
    CHECK_EQ(count_function_name(hir, "identityTwice<Bool>"), 1U);
    const HirFunction* identity_int = find_function(hir, "identity<Int>");
    CHECK(identity_int != nullptr);
    if (identity_int != nullptr) {
        CHECK_EQ(identity_int->params.size(), 1U);
        CHECK_EQ(identity_int->return_type.name(), std::string("Int"));
        CHECK_EQ(identity_int->params[0].type.name(), std::string("Int"));
    }
    const HirFunction* identity_string = find_function(hir, "identity<String>");
    CHECK(identity_string != nullptr);
    if (identity_string != nullptr) {
        CHECK_EQ(identity_string->return_type.name(), std::string("String"));
    }
    const HirFunction* placeholder = find_function(hir, "<generic:identity>");
    CHECK(placeholder != nullptr);
    if (placeholder != nullptr) {
        CHECK(placeholder->params.empty());
        CHECK_EQ(placeholder->return_type.name(), std::string("Void"));
    }
}

TEST_CASE(vm_generic_functions_across_types_and_recursion) {
    const std::string source = R"(
interface Named {
    String label();
}

class Animal(final String name) { }

class Dog(String name, final String breed) extends Animal(name) implements Named {
    String label() { return "dog:{breed}"; }
}

enum Color {
    Red,
    Blue,
}

record Point(Int x, Int y);

T identity<T>(T value) {
    return value;
}

T choose<T>(Bool flag, T a, T b) {
    if (flag) {
        return a;
    }
    return b;
}

T recursiveId<T>(T value, Int count) {
    if (count <= 0) {
        return value;
    }
    return recursiveId(value, count - 1);
}

String printable<T>(T value) {
    return toString(value);
}

Void main() {
    println(identity(42));
    println(identity("hi"));
    println(identity(true));
    println(identity(Color.Red));
    println(identity(Point(3, 4)));
    Named named = Dog("rex", "lab");
    Named copy = identity(named);
    println(copy.label());
    println(choose(true, 1, 2));
    println(choose(false, "a", "b"));
    println(choose(false, Dog("x", "y"), Dog("z", "q")).label());
    println(recursiveId(11, 5));
    println(recursiveId("deep", 3));
    println(recursiveId(Point(1, 2), 2) == Point(1, 2));
    println(printable(5));
    println(printable(Point(7, 8)));
}
)";
    const RunResult result = run_source(source);
    if (!result.compiled && !result.runtime_error) {
        dump_diagnostics(result.diagnostics);
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("42\n"
                         "hi\n"
                         "true\n"
                         "Color.Red\n"
                         "Point(3, 4)\n"
                         "dog:lab\n"
                         "1\n"
                         "b\n"
                         "dog:q\n"
                         "11\n"
                         "deep\n"
                         "true\n"
                         "5\n"
                         "Point(7, 8)\n"));
}

TEST_CASE(vm_generic_nested_types_results_and_lambdas) {
    const std::string source = R"(
List<T> repeated<T>(T value, Int count) {
    List<T> result = [];
    Int i = 0;
    while (i < count) {
        push(result, value);
        i = i + 1;
    }
    return result;
}

Result<T, String> okOf<T>(T value) {
    return Ok(value);
}

Result<T, String> failOf<T>(T ignored, String message) {
    return Err(message);
}

T apply<T>(Func<T, T> f, T value) {
    return f(value);
}

T applyTwice<T>(Func<T, T> f, T value) {
    return f(f(value));
}

Func<T, T> twiceFun<T>(Func<T, T> f) {
    return (T value) { return f(f(value)); };
}

Int addOne(Int value) { return value + 1; }

Void main() {
    List<Int> ints = repeated(7, 3);
    println(ints);
    List<String> words = repeated("ab", 2);
    println(words);
    Result<Int, String> okInt = okOf(9);
    println(okInt);
    Result<String, String> okString = okOf("yes");
    println(okString);
    Result<Int, String> failInt = failOf(0, "0");
    println(failInt);
    Result<String, String> failString = failOf("unused", "no");
    println(failString);
    println(apply((Int x) { return x * 2; }, 6));
    println(apply((String s) { return s + "!"; }, "yo"));
    Func<Int, Int> increment = addOne;
    println(applyTwice(increment, 10));
    Func<String, String> bracket = (String s) { return "[" + s + "]"; };
    println(twiceFun(bracket)("z"));
    Func<Int, Int> addOneFn = (Int x) { return x + 1; };
    Func<Int, Int> triple = twiceFun(addOneFn);
    println(triple(5));
    String? nullable = null;
    String? stillNull = maybeNull(false, "x");
    println(nullable == stillNull);
}

T? maybeNull<T>(Bool keep, T value) {
    if (keep) {
        return value;
    }
    return null;
}
)";
    const RunResult result = run_source(source);
    if (!result.compiled && !result.runtime_error) {
        dump_diagnostics(result.diagnostics);
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("[7, 7, 7]\n"
                         "[ab, ab]\n"
                         "Ok(9)\n"
                         "Ok(yes)\n"
                         "Err(0)\n"
                         "Err(no)\n"
                         "12\n"
                         "yo!\n"
                         "12\n"
                         "[[z]]\n"
                         "7\n"
                         "true\n"));
}

TEST_CASE(vm_generic_functions_inside_lambdas_and_tests) {
    const std::string source = R"(
T identity<T>(T value) {
    return value;
}

Int addOne(Int value) { return value + 1; }

test "generic from test block" {
    assert(identity(7) == 7);
    assert(identity("x") == "x");
    assert(identityTwice(4) == 4);
}

T identityTwice<T>(T value) {
    return identity(value);
}

Void main() {
    Func<Int, Int> viaGeneric = (Int x) { return identity(x) + 1; };
    println(viaGeneric(4));
    Func<String, String> wrap = (String s) {
        Func<String, String> inner = (String t) { return "<" + identity(t) + ">"; };
        return inner(s);
    };
    println(wrap("v"));
    println(identity(addOne(9)));
}
)";
    SourceManager sources;
    const FileId file = sources.add("generic_lambdas_tests.vela", source);
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, true);
    if (!compiled.ok()) {
        dump_diagnostics(bag);
    }
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }
    const BytecodeProgram& bytecode = *compiled.bytecode;
    CHECK_EQ(bytecode.tests.size(), 1U);
    CHECK_EQ(bytecode.tests[0].name, std::string("generic from test block"));
    run_main_and_check(bytecode, std::string("5\n<v>\n10\n"));
    run_test_and_check(bytecode, 0, true);
}

TEST_CASE(sema_generic_function_errors) {
    const DiagnosticBag bag = analyze_source(
        "T duplicate<T, T>(T value) { return value; }\n"
        "T unknown<T>(T value, Nope other) { return value; }\n"
        "Int badList<T>(List<Int, String> values) { return 1; }\n"
        "T conflict<T>(T a, T b) { return a; }\n"
        "Void noInfer<U>(Int value) { }\n"
        "T identity<T>(T value) { return value; }\n"
        "String needsString<T>(T value, String suffix) { return suffix; }\n"
        "T badOp<T>(T value) { return value + 1; }\n"
        "Void main() {\n"
        "    Int a = conflict(1, \"x\");\n"
        "    noInfer(1);\n"
        "    Func<Int, Int> f = identity;\n"
        "    Int b = identity(1, 2);\n"
        "    String c = needsString(1, 2);\n"
        "    Int d = badOp(3);\n"
        "    String e = badOp(\"nope\");\n"
        "}\n");
    if (bag.empty()) {
        std::cerr << "      expected generic diagnostics\n";
    }
    CHECK_EQ(count_code(bag, "T043"), 4U);
    CHECK(has_diagnostic(bag, "T003"));
    CHECK_EQ(count_code(bag, "T004"), 1U);
    CHECK_EQ(count_code(bag, "T001"), 1U);
    CHECK(has_diagnostic(bag, "T005"));
    CHECK(any_message_contains(bag, "duplicate type parameter 'T'"));
    CHECK(any_message_contains(bag, "conflicting type argument inference for 'T'"));
    CHECK(any_message_contains(bag, "cannot infer type parameter 'U'"));
    CHECK(any_message_contains(bag, "generic function 'identity' cannot be used as a value"));
    CHECK(any_message_contains(bag, "unknown type 'Nope'"));
    CHECK(any_message_contains(bag, "type 'List' requires exactly one type argument"));
}

TEST_CASE(sema_generic_errors_generic_main_and_builtin_param) {
    {
        const DiagnosticBag bag = analyze_source(
            "Void main<T>() {\n"
            "}\n");
        CHECK(has_diagnostic(bag, "T010"));
        CHECK(any_message_contains(bag, "main must be declared as 'Void main()'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "String bad<String>(String value) { return value; }\n"
            "Void main() { }\n");
        CHECK(has_diagnostic(bag, "T043"));
        CHECK(any_message_contains(bag, "conflicts with a built-in type name"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "T make<T>(Func<T, T> f) { return f(0); }\n"
            "Void main() {\n"
            "    make((Int x) { return x + 1; });\n"
            "}\n");
        CHECK(has_diagnostic(bag, "T043"));
        CHECK(any_message_contains(bag, "cannot infer type parameter 'T'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "T needList<T>(List<T> values) { return values[0]; }\n"
            "T nestedConflict<T>(List<T> values, T fallback) { return fallback; }\n"
            "Void main() {\n"
            "    needList(5);\n"
            "    nestedConflict([1], \"x\");\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T043"), 2U);
        CHECK(any_message_contains(bag, "argument type Int does not match parameter type List"));
        CHECK(any_message_contains(bag, "conflicting type argument inference for 'T'"));
    }
}

TEST_CASE(vm_generic_nested_inference_and_nullable_types) {
    const std::string source = R"(
T pickFromList<T>(List<T> values, T fallback) {
    if (len(values) == 0) {
        return fallback;
    }
    return values[0];
}

T pickFromResult<T>(Result<T, String> result, T fallback) {
    return match (result) {
        Ok(value) => value,
        Err(error) => fallback,
    };
}

T apply<T>(Func<T, T> f, T value) {
    return f(value);
}

T identity<T>(T value) {
    return value;
}

Void main() {
    println(pickFromList([10, 20], 99));
    println(pickFromList([], "fallback"));
    List<String> empty = [];
    println(pickFromList(empty, "none"));
    Result<Int, String> good = Ok(8);
    Result<Int, String> bad = Err("missing");
    println(pickFromResult(good, 0));
    println(pickFromResult(bad, -1));
    Func<Int, Int> inc = (Int x) { return x + 1; };
    println(apply(inc, 5));
    String? maybe = null;
    String? same = identity(maybe);
    println(same == null);
    String? text = "ok";
    String? kept = identity(text);
    println(kept!);
}
)";
    const RunResult result = run_source(source);
    if (!result.compiled && !result.runtime_error) {
        dump_diagnostics(result.diagnostics);
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output, std::string("10\nfallback\nnone\n8\n-1\n6\ntrue\nok\n"));
}

TEST_CASE(vm_generic_functions_with_inheritance_and_type_tests) {
    const std::string source = R"(
class Animal(final String name) {
    String speak() { return "..."; }
}

class Dog(String name, final String breed) extends Animal(name) {
    String speak() { return "woof"; }
}

class Cat(String name) extends Animal(name) {
    String speak() { return "meow"; }
}

String check<T>(T value) {
    if (value is Animal) {
        return "animal";
    }
    return "other";
}

String speakGeneric<T>(T value) {
    return value.speak();
}

T choose<T>(Bool first, T a, T b) {
    if (first) {
        return a;
    }
    return b;
}

Void main() {
    Dog dog = Dog("rex", "lab");
    Cat cat = Cat("m");
    println(check(dog));
    println(check(cat));
    Animal animalDog = dog;
    Animal animalCat = cat;
    Animal animal = choose(true, animalDog, animalCat);
    println(speakGeneric(animal));
    Animal other = choose(false, animalDog, animalCat);
    println(speakGeneric(other));
}
)";
    const RunResult result = run_source(source);
    if (!result.compiled && !result.runtime_error) {
        dump_diagnostics(result.diagnostics);
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output, std::string("animal\nanimal\nwoof\nmeow\n"));
}

TEST_CASE(vm_generic_functions_cross_package_and_type_param_shadowing) {
    const RunResult result = run_units(
        {
            {"base.vela",
             "package p.base;\n"
             "public class T {\n"
             "    public Int tag() { return 99; }\n"
             "}\n"
             "public T choose<T>(T first, T second) {\n"
             "    T copy = first;\n"
             "    return copy;\n"
             "}\n"
             "public T identity<T>(T value) {\n"
             "    return value;\n"
             "}\n"},
            {"main.vela",
             "package p.main;\n"
             "import p.base.T;\n"
             "import p.base.choose;\n"
             "import p.base.identity;\n"
             "Void main() {\n"
             "    T a = choose(T(), T());\n"
             "    println(a.tag());\n"
             "    println(choose(5, 6));\n"
             "    println(choose(\"a\", \"b\"));\n"
             "    println(identity(true));\n"
             "}\n"},
        },
        1);
    if (!result.compiled && !result.runtime_error) {
        dump_diagnostics(result.diagnostics);
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output, std::string("99\n5\na\ntrue\n"));
}

TEST_CASE(format_codec_round_trips_generics_with_lambdas_and_tests) {
    const std::string source = R"(
T identity<T>(T value) {
    return value;
}

Int applyTwice<T>(Func<T, T> f, T value) {
    return 0;
}

String describe<T>(T value) {
    Func<Int, Int> bump = (Int x) { return x + 1; };
    return toString(bump(1)) + ":" + toString(identity(value));
}

T pick<T>(T a, T b) {
    return a;
}

test "generic codec test" {
    assert(identity(5) == 5);
    assert(pick("first", "second") == "first");
}

Void main() {
    println(identity(7));
    println(identity("text"));
    println(describe(4));
    println(describe("s"));
}
)";
    SourceManager sources;
    const FileId file = sources.add("generic_codec.vela", source);
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, true);
    if (!compiled.ok()) {
        dump_diagnostics(bag);
    }
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }
    CompiledArtifact artifact;
    artifact.program = *compiled.bytecode;
    artifact.sources.push_back(SourceSnapshot{"generic_codec.vela", sources.get(file).text});
    std::string encoded;
    std::string error;
    CHECK(encode_artifact(artifact, encoded, error));
    CHECK_EQ(static_cast<unsigned char>(encoded[4]), 6);
    std::optional<CompiledArtifact> decoded = decode_artifact(encoded, error);
    if (!decoded) {
        std::cerr << "      decode error: " << error << "\n";
    }
    CHECK(decoded.has_value());
    if (!decoded) {
        return;
    }
    const BytecodeProgram& program = decoded->program;
    CHECK_EQ(program.tests.size(), 1U);
    CHECK_EQ(program.tests[0].name, std::string("generic codec test"));
    CHECK(program.tests[0].function_index >= 0);
    CHECK(static_cast<std::size_t>(program.tests[0].function_index) < program.functions.size());
    if (program.tests[0].function_index >= 0 &&
        static_cast<std::size_t>(program.tests[0].function_index) < program.functions.size()) {
        CHECK_EQ(program.functions[static_cast<std::size_t>(program.tests[0].function_index)].name,
                 std::string("<test:generic codec test>"));
    }
    bool saw_placeholder = false;
    bool saw_specialization = false;
    for (const FunctionBytecode& function : program.functions) {
        if (function.name == "<generic:identity>") {
            saw_placeholder = true;
        }
        if (function.name == "identity<Int>") {
            saw_specialization = true;
        }
    }
    CHECK(saw_placeholder);
    CHECK(saw_specialization);
    run_main_and_check(program, std::string("7\ntext\n2:4\n2:s\n"));
    run_test_and_check(program, 0, true);
}

TEST_CASE(vm_generic_mutual_recursion_and_deferred_lambda_errors) {
    const std::string source = R"(
T evenStep<T>(T value, Int count) {
    if (count <= 0) {
        return value;
    }
    return oddStep(value, count - 1);
}

T oddStep<T>(T value, Int count) {
    if (count <= 0) {
        return value;
    }
    return evenStep(value, count - 1);
}

Void main() {
    println(evenStep(5, 4));
    println(evenStep(7, 3));
    println(oddStep("done", 5));
    println(evenStep(true, 2));
}
)";
    const RunResult result = run_source(source);
    if (!result.compiled && !result.runtime_error) {
        dump_diagnostics(result.diagnostics);
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output, std::string("5\n7\ndone\ntrue\n"));

    const DiagnosticBag bag = analyze_source(
        "T make<T>(Func<T, T> f) { return f(0); }\n"
        "Void main() {\n"
        "    make((Int x) { return x; });\n"
        "}\n");
    CHECK(has_diagnostic(bag, "T043"));
    CHECK(any_message_contains(bag, "cannot infer type parameter 'T'"));
}
