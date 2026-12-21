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

TEST_CASE(parser_type_tests_and_casts_precedence) {
    const Parsed parsed = parse_source(
        "interface Named {\n"
        "    String label();\n"
        "}\n"
        "class Animal {\n"
        "}\n"
        "class Dog extends Animal {\n"
        "}\n"
        "Bool test(Animal a) {\n"
        "    Bool eq = a is Dog == true;\n"
        "    Animal b = a as Animal;\n"
        "    Dog? d = a as Dog?;\n"
        "    Int n = 1 + 2 as Int;\n"
        "    return eq;\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    const FunctionDecl& test = parsed.program.functions[0];
    const auto& decls = test.body->statements;

    const auto& eq = static_cast<const VarDeclStmt&>(*decls[0]);
    CHECK_EQ(eq.init->kind, ExprKind::Binary);
    const auto& binary = static_cast<const BinaryExpr&>(*eq.init);
    CHECK_EQ(binary.op, BinaryOp::Eq);
    CHECK_EQ(binary.lhs->kind, ExprKind::Is);
    const auto& is_expr = static_cast<const IsExpr&>(*binary.lhs);
    CHECK_EQ(is_expr.operand->kind, ExprKind::Name);
    CHECK_EQ(is_expr.type.name, std::string("Dog"));
    CHECK(!is_expr.type.nullable);
    CHECK_EQ(binary.rhs->kind, ExprKind::BoolLit);

    const auto& cast_decl = static_cast<const VarDeclStmt&>(*decls[1]);
    CHECK_EQ(cast_decl.init->kind, ExprKind::As);
    const auto& cast = static_cast<const AsExpr&>(*cast_decl.init);
    CHECK_EQ(cast.type.name, std::string("Animal"));
    CHECK(!cast.type.nullable);

    const auto& nullable_cast_decl = static_cast<const VarDeclStmt&>(*decls[2]);
    CHECK_EQ(nullable_cast_decl.init->kind, ExprKind::As);
    const auto& nullable_cast = static_cast<const AsExpr&>(*nullable_cast_decl.init);
    CHECK_EQ(nullable_cast.type.name, std::string("Dog"));
    CHECK(nullable_cast.type.nullable);

    // `as` binds tighter than `+` because it sits between comparison and term.
    const auto& sum_decl = static_cast<const VarDeclStmt&>(*decls[3]);
    CHECK_EQ(sum_decl.init->kind, ExprKind::As);
    const auto& sum_cast = static_cast<const AsExpr&>(*sum_decl.init);
    CHECK_EQ(sum_cast.type.name, std::string("Int"));
    CHECK_EQ(sum_cast.operand->kind, ExprKind::Binary);
    const auto& add = static_cast<const BinaryExpr&>(*sum_cast.operand);
    CHECK_EQ(add.op, BinaryOp::Add);
}

TEST_CASE(parser_is_as_are_keywords) {
    const Parsed parsed = parse_source(
        "Void main() {\n"
        "    Int is = 1;\n"
        "}\n");
    CHECK(has_diagnostic(parsed.diagnostics, "P004"));
    CHECK(any_message_contains(parsed.diagnostics, "expected a type name"));

    const Parsed bad_target = parse_source(
        "Void main() {\n"
        "    Int x = 1;\n"
        "    Bool b = x is;\n"
        "}\n");
    CHECK(has_diagnostic(bad_target.diagnostics, "P004"));
}

TEST_CASE(sema_type_tests_and_casts_accept_valid_program) {
    const DiagnosticBag bag = analyze_source(
        "interface Named {\n"
        "    String label();\n"
        "}\n"
        "class Animal(final String name) {\n"
        "}\n"
        "class Dog(String name, final String breed) extends Animal(name) {\n"
        "}\n"
        "class Cat(String name) extends Animal(name) {\n"
        "}\n"
        "class Item(final String name) implements Named {\n"
        "    String label() { return \"item:{name}\"; }\n"
        "}\n"
        "enum Color {\n"
        "    Red,\n"
        "    Blue,\n"
        "}\n"
        "record Point(Int x, Int y);\n"
        "String describe(Animal animal) {\n"
        "    if (animal is Dog) {\n"
        "        return \"dog:{animal.breed}\";\n"
        "    }\n"
        "    return \"other:{animal.name}\";\n"
        "}\n"
        "String labOnly(Animal animal) {\n"
        "    if (animal is Dog && animal.breed == \"lab\") {\n"
        "        return \"lab\";\n"
        "    }\n"
        "    return \"no\";\n"
        "}\n"
        "String maybeDog(Animal? animal) {\n"
        "    if (animal is Dog) {\n"
        "        return \"maybe:{animal.breed}\";\n"
        "    }\n"
        "    return \"none\";\n"
        "}\n"
        "Void main() {\n"
        "    Animal a = Dog(\"rex\", \"lab\");\n"
        "    Bool a1 = a is Dog;\n"
        "    Bool a2 = a is Cat;\n"
        "    Bool a3 = a is Animal;\n"
        "    Bool a4 = a is Named;\n"
        "    Animal? maybe = null;\n"
        "    Dog? none = maybe as Dog?;\n"
        "    Dog d = a as Dog;\n"
        "    Named n = Item(\"box\");\n"
        "    Item item = n as Item;\n"
        "    Color c = Color.Red;\n"
        "    Bool c1 = c is Color;\n"
        "    Color c2 = c as Color;\n"
        "    Point p = Point(1, 2);\n"
        "    Bool p1 = p is Point;\n"
        "    Point q = p as Point;\n"
        "    println(\"{a1} {a2} {a3} {a4} {c1} {p1} {describe(a)} {labOnly(a)} {maybeDog(null)} {d.breed} {n.label()} {item.name} {c2 == Color.Red} {q.x}\");\n"
        "}\n");
    if (!bag.empty()) {
        for (const Diagnostic& diagnostic : bag.all()) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(bag.empty());
}

TEST_CASE(sema_type_test_and_cast_errors) {
    {
        const DiagnosticBag bag = analyze_source(
            "class Animal {\n"
            "}\n"
            "class Dog extends Animal {\n"
            "}\n"
            "class Cat extends Animal {\n"
            "}\n"
            "class Item {\n"
            "}\n"
            "enum Color {\n"
            "    Red,\n"
            "}\n"
            "enum Size {\n"
            "    Small,\n"
            "}\n"
            "record Point(Int x, Int y);\n"
            "Void main() {\n"
            "    Int n = 1;\n"
            "    Bool a = n is Dog;\n"
            "    Dog b = n as Dog;\n"
            "    Bool c = \"x\" is Dog;\n"
            "    Animal animal = Dog();\n"
            "    Bool d = animal is Size;\n"
            "    Bool e = animal is Dog?;\n"
            "    Bool f = animal is Item;\n"
            "    Bool g = animal is Int;\n"
            "    Bool h = animal is List<Dog>;\n"
            "    Color color = Color.Red;\n"
            "    Bool i = color is Size;\n"
            "    Point p = Point(1, 2);\n"
            "    Bool j = p is Cat;\n"
            "    Bool k = p is Item;\n"
            "    Dog? d2 = animal as Dog?;\n"
            "    Animal cat = animal as Cat;\n"
            "    Animal bad = animal as Item;\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T040"), 12U);
        CHECK(any_message_contains(bag,
                                   "type test requires a nominal class, interface, enum, or record operand, found Int"));
        CHECK(any_message_contains(bag,
                                   "type cast requires a nominal class, interface, enum, or record operand, found Int"));
        CHECK(any_message_contains(bag,
                                   "type test between 'Animal' and 'Size' can never succeed"));
        CHECK(any_message_contains(bag, "type test target cannot be nullable"));
        CHECK(any_message_contains(bag,
                                   "type test target must be a class, interface, enum, or record type, found Int"));
        CHECK(any_message_contains(bag,
                                   "type cast between 'Animal' and 'Item' can never succeed"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "class Animal {\n"
            "}\n"
            "Void main() {\n"
            "    Animal a = Animal();\n"
            "    Bool b = a is Nope;\n"
            "}\n");
        CHECK(has_diagnostic(bag, "T003"));
        CHECK(any_message_contains(bag, "unknown type 'Nope'"));
    }
}

TEST_CASE(vm_type_tests_casts_narrowing_and_failures) {
    const RunResult result = run_source(
        "interface Named {\n"
        "    String label();\n"
        "}\n"
        "class Animal(final String name) {\n"
        "    String speak() { return \"...\"; }\n"
        "}\n"
        "class Dog(String name, final String breed) extends Animal(name) {\n"
        "    String speak() { return \"woof\"; }\n"
        "}\n"
        "class Cat(String name) extends Animal(name) {\n"
        "    String speak() { return \"meow\"; }\n"
        "}\n"
        "class Item(final String name) implements Named {\n"
        "    String label() { return \"item:{name}\"; }\n"
        "}\n"
        "enum Color {\n"
        "    Red,\n"
        "    Blue,\n"
        "}\n"
        "record Point(Int x, Int y);\n"
        "String describe(Animal animal) {\n"
        "    if (animal is Dog) {\n"
        "        return \"dog:{animal.breed}\";\n"
        "    }\n"
        "    return \"other:{animal.name}\";\n"
        "}\n"
        "String labOnly(Animal animal) {\n"
        "    if (animal is Dog && animal.breed == \"lab\") {\n"
        "        return \"lab\";\n"
        "    }\n"
        "    return \"no\";\n"
        "}\n"
        "String maybeDog(Animal? animal) {\n"
        "    if (animal is Dog) {\n"
        "        return \"maybe:{animal.breed}\";\n"
        "    }\n"
        "    return \"none\";\n"
        "}\n"
        "String castChain(Animal animal) {\n"
        "    Dog d = animal as Animal as Dog;\n"
        "    return d.breed;\n"
        "}\n"
        "Void main() {\n"
        "    Animal a = Dog(\"rex\", \"lab\");\n"
        "    println(a is Dog);\n"
        "    println(a is Cat);\n"
        "    println(a is Animal);\n"
        "    println(a is Named);\n"
        "    Animal? maybe = null;\n"
        "    println(maybe is Dog);\n"
        "    Dog? none = maybe as Dog?;\n"
        "    println(none == null);\n"
        "    Dog d = a as Dog;\n"
        "    println(d.breed);\n"
        "    println(d.speak());\n"
        "    Named n = Item(\"box\");\n"
        "    println(n is Item);\n"
        "    println((n as Item).name);\n"
        "    Color c = Color.Red;\n"
        "    println(c is Color);\n"
        "    Color c2 = c as Color;\n"
        "    println(c2 == Color.Blue);\n"
        "    Point p = Point(1, 2);\n"
        "    println(p is Point);\n"
        "    Point q = p as Point;\n"
        "    println(q.x + q.y);\n"
        "    println(describe(a));\n"
        "    println(describe(Cat(\"m\")));\n"
        "    println(labOnly(a));\n"
        "    println(labOnly(Cat(\"c\")));\n"
        "    println(maybeDog(null));\n"
        "    Animal? got = Dog(\"pup\", \"mixed\");\n"
        "    println(maybeDog(got));\n"
        "    println(castChain(a));\n"
        "}\n");
    if (!result.compiled && !result.runtime_error) {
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
                         "false\n"
                         "true\n"
                         "lab\n"
                         "woof\n"
                         "true\n"
                         "box\n"
                         "true\n"
                         "false\n"
                         "true\n"
                         "3\n"
                         "dog:lab\n"
                         "other:m\n"
                         "lab\n"
                         "no\n"
                         "none\n"
                         "maybe:mixed\n"
                         "lab\n"));
}

TEST_CASE(vm_type_cast_failure_is_r007) {
    const RunResult result = run_source(
        "class Animal(final String name) {\n"
        "}\n"
        "class Dog(String name) extends Animal(name) {\n"
        "}\n"
        "class Cat(String name) extends Animal(name) {\n"
        "}\n"
        "Void main() {\n"
        "    Animal a = Cat(\"c\");\n"
        "    println(\"before\");\n"
        "    Dog d = a as Dog;\n"
        "    println(d.name);\n"
        "}\n");
    CHECK(result.compiled);
    CHECK(result.runtime_error);
    CHECK_EQ(result.error_code, std::string("R007"));
    CHECK_EQ(result.error_message, std::string("type cast failed"));
    CHECK_EQ(result.output, std::string("before\n"));

    const RunResult null_cast = run_source(
        "class Dog(final String name) {\n"
        "}\n"
        "Void main() {\n"
        "    Dog? d = null;\n"
        "    Dog value = d as Dog;\n"
        "    println(value.name);\n"
        "}\n");
    CHECK(null_cast.compiled);
    CHECK(null_cast.runtime_error);
    CHECK_EQ(null_cast.error_code, std::string("R007"));
}

TEST_CASE(vm_type_tests_across_packages) {
    const RunResult result = run_units({
        {"base.vela",
         "package p.base;\n"
         "public class Animal(final String name) {\n"
         "}\n"
         "public class Dog(String name, final String breed) extends Animal(name) {\n"
         "}\n"},
        {"main.vela",
         "package p.main;\n"
         "import p.base.Animal;\n"
         "import p.base.Dog;\n"
         "Void main() {\n"
         "    Animal a = Dog(\"rex\", \"lab\");\n"
         "    println(a is Dog);\n"
         "    Dog d = a as Dog;\n"
         "    println(d.breed);\n"
         "}\n"},
    }, 1);
    if (!result.compiled && !result.runtime_error) {
        for (const Diagnostic& diagnostic : result.diagnostics) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output, std::string("true\nlab\n"));
}

TEST_CASE(format_codec_round_trips_type_tests_and_casts) {
    const std::string source =
        "class Animal(final String name) {\n"
        "}\n"
        "class Dog(String name, final String breed) extends Animal(name) {\n"
        "}\n"
        "Void main() {\n"
        "    Animal a = Dog(\"rex\", \"lab\");\n"
        "    println(a is Dog);\n"
        "    Dog d = a as Dog;\n"
        "    println(d.breed);\n"
        "}\n";
    SourceManager sources;
    const FileId file = sources.add("types.vela", source);
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, true);
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }
    CompiledArtifact artifact;
    artifact.program = *compiled.bytecode;
    artifact.sources.push_back(SourceSnapshot{"types.vela", sources.get(file).text});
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
    CHECK_EQ(output.str(), std::string("true\nlab\n"));
}

TEST_CASE(vm_rejects_malformed_cast_bytecode) {
    {
        BytecodeProgram program;
        program.main_index = 0;
        FunctionBytecode fn;
        fn.name = "main";
        fn.arity = 0;
        fn.local_count = 0;
        Instruction cast;
        cast.op = OpCode::CastInstance;
        cast.a = 0;
        cast.b = 0;
        fn.code.push_back(cast);
        Instruction ret;
        ret.op = OpCode::Return;
        fn.code.push_back(ret);
        program.functions.push_back(fn);
        std::ostringstream out;
        Vm vm(program, out);
        auto result = vm.run();
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("stack underflow") != std::string::npos);
    }
    {
        BytecodeProgram program;
        program.main_index = 0;
        FunctionBytecode fn;
        fn.name = "main";
        fn.arity = 0;
        fn.local_count = 0;
        Instruction push;
        push.op = OpCode::Constant;
        push.a = 0;
        fn.code.push_back(push);
        Instruction cast;
        cast.op = OpCode::CastInstance;
        cast.a = 0;
        cast.b = 3; // invalid kind
        fn.code.push_back(cast);
        Instruction ret;
        ret.op = OpCode::Return;
        fn.code.push_back(ret);
        fn.constants.push_back(std::int64_t{1});
        program.functions.push_back(fn);
        std::ostringstream out;
        Vm vm(program, out);
        auto result = vm.run();
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("invalid CastInstance target kind") != std::string::npos);
    }
    {
        BytecodeProgram program;
        program.main_index = 0;
        FunctionBytecode fn;
        fn.name = "main";
        fn.arity = 0;
        fn.local_count = 0;
        Instruction push;
        push.op = OpCode::Constant;
        push.a = 0;
        fn.code.push_back(push);
        Instruction cast;
        cast.op = OpCode::CastInstance;
        cast.a = 0;
        cast.b = 12; // enum kind (2) + nullable flag (10), no enums
        fn.code.push_back(cast);
        Instruction ret;
        ret.op = OpCode::Return;
        fn.code.push_back(ret);
        fn.constants.push_back(std::int64_t{1});
        program.functions.push_back(fn);
        std::ostringstream out;
        Vm vm(program, out);
        auto result = vm.run();
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("enum index out of range") != std::string::npos);
    }
    {
        // Nullable-null casts must still validate their target index.
        BytecodeProgram program;
        program.main_index = 0;
        FunctionBytecode fn;
        fn.name = "main";
        fn.arity = 0;
        fn.local_count = 0;
        Instruction push;
        push.op = OpCode::Constant;
        push.a = 0;
        fn.code.push_back(push);
        Instruction cast;
        cast.op = OpCode::CastInstance;
        cast.a = 0;
        cast.b = 12; // enum kind (2) + nullable flag (10), no enums
        fn.code.push_back(cast);
        Instruction ret;
        ret.op = OpCode::Return;
        fn.code.push_back(ret);
        fn.constants.push_back(NullValue{});
        program.functions.push_back(fn);
        std::ostringstream out;
        Vm vm(program, out);
        auto result = vm.run();
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("enum index out of range") != std::string::npos);
    }
}
