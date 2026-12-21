#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "format/bytecode_codec.hpp"
#include "front/ast.hpp"
#include "front/lexer.hpp"
#include "front/parser.hpp"
#include "vm/vm.hpp"

#include <sstream>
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

TEST_CASE(parser_sealed_permits_and_patterns) {
    const Parsed parsed = parse_source(
        "enum Color {\n"
        "    Red,\n"
        "}\n"
        "sealed class Expr permits Num, Add {\n"
        "}\n"
        "sealed interface Shape permits Circle {\n"
        "}\n"
        "class Num(final Int value) extends Expr {\n"
        "}\n"
        "class Add(final Expr left, final Expr right) extends Expr {\n"
        "}\n"
        "class Circle(final Int radius) implements Shape {\n"
        "}\n"
        "String show(Expr e) {\n"
        "    return match (e) {\n"
        "        Add a => \"add\",\n"
        "        Num n => \"num\",\n"
        "    };\n"
        "}\n"
        "String bind(Int n) {\n"
        "    return match (n) {\n"
        "        other => \"value\",\n"
        "    };\n"
        "}\n"
        "String qualified(Shape s) {\n"
        "    return match (s) {\n"
        "        com.example.Circle c => \"c\",\n"
        "        Shape _ => \"other\",\n"
        "    };\n"
        "}\n"
        "String colors(Color c) {\n"
        "    return match (c) {\n"
        "        com.example.Color.Red => \"r\",\n"
        "    };\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.classes.size(), 4U);
    CHECK(parsed.program.classes[0].is_sealed);
    CHECK_EQ(parsed.program.classes[0].permits.size(), 2U);
    CHECK_EQ(parsed.program.classes[0].permits[0].name, std::string("Num"));
    CHECK_EQ(parsed.program.classes[0].permits[1].name, std::string("Add"));
    CHECK(!parsed.program.classes[1].is_sealed);
    CHECK(parsed.program.interfaces[0].is_sealed);
    CHECK_EQ(parsed.program.interfaces[0].permits.size(), 1U);
    CHECK_EQ(parsed.program.interfaces[0].permits[0].name, std::string("Circle"));

    const auto& show = parsed.program.functions[0];
    const auto& show_match = static_cast<const MatchExpr&>(
        *static_cast<const ReturnStmt&>(*show.body->statements[0]).value);
    CHECK_EQ(show_match.arms.size(), 2U);
    CHECK_EQ(show_match.arms[0].pattern.kind, PatternKind::Type);
    CHECK_EQ(show_match.arms[0].pattern.type_name, std::string("Add"));
    CHECK_EQ(show_match.arms[0].pattern.binding_name, std::string("a"));
    CHECK_EQ(show_match.arms[1].pattern.type_name, std::string("Num"));
    CHECK_EQ(show_match.arms[1].pattern.binding_name, std::string("n"));

    const auto& bind = parsed.program.functions[1];
    const auto& bind_match = static_cast<const MatchExpr&>(
        *static_cast<const ReturnStmt&>(*bind.body->statements[0]).value);
    CHECK_EQ(bind_match.arms[0].pattern.kind, PatternKind::Binding);
    CHECK_EQ(bind_match.arms[0].pattern.binding_name, std::string("other"));

    const auto& qualified = parsed.program.functions[2];
    const auto& qualified_match = static_cast<const MatchExpr&>(
        *static_cast<const ReturnStmt&>(*qualified.body->statements[0]).value);
    CHECK_EQ(qualified_match.arms[0].pattern.kind, PatternKind::Type);
    CHECK_EQ(qualified_match.arms[0].pattern.type_name, std::string("com.example.Circle"));
    CHECK_EQ(qualified_match.arms[0].pattern.binding_name, std::string("c"));
    CHECK_EQ(qualified_match.arms[1].pattern.kind, PatternKind::Type);
    CHECK_EQ(qualified_match.arms[1].pattern.type_name, std::string("Shape"));
    CHECK_EQ(qualified_match.arms[1].pattern.binding_name, std::string("_"));

    const auto& colors = parsed.program.functions[3];
    const auto& color_match = static_cast<const MatchExpr&>(
        *static_cast<const ReturnStmt&>(*colors.body->statements[0]).value);
    CHECK_EQ(color_match.arms[0].pattern.kind, PatternKind::EnumValue);
    CHECK_EQ(color_match.arms[0].pattern.enum_name, std::string("com.example.Color"));
    CHECK_EQ(color_match.arms[0].pattern.value_name, std::string("Red"));
}

TEST_CASE(parser_sealed_requires_class_or_interface) {
    const Parsed parsed = parse_source("sealed Thing;\nVoid main() {\n}\n");
    CHECK_EQ(parsed.diagnostics.error_count(), 1U);
    CHECK_EQ(count_code(parsed.diagnostics, "P001"), 1U);
    CHECK(any_message_contains(parsed.diagnostics,
                               "'sealed' must be followed by 'class' or 'interface'"));
    CHECK_EQ(parsed.program.functions.size(), 1U);
}

TEST_CASE(sema_sealed_types_and_patterns_accept_valid_program) {
    const DiagnosticBag bag = analyze_source(
        "sealed class Expr permits Num, Add {\n"
        "}\n"
        "sealed class Auto {\n"
        "}\n"
        "class AutoChild extends Auto {\n"
        "}\n"
        "class Num(final Int value) extends Expr {\n"
        "}\n"
        "class Add(final Expr left, final Expr right) extends Expr {\n"
        "}\n"
        "Int eval(Expr expr) {\n"
        "    return match (expr) {\n"
        "        Add a => eval(a.left) + eval(a.right),\n"
        "        Num n => n.value,\n"
        "    };\n"
        "}\n"
        "String autoTag(Auto value) {\n"
        "    return match (value) {\n"
        "        AutoChild _ => \"child\",\n"
        "    };\n"
        "}\n"
        "sealed interface Shape permits Circle, Group {\n"
        "    String label();\n"
        "}\n"
        "sealed interface Group extends Shape permits PairGroup {\n"
        "}\n"
        "class Circle(final Int radius) implements Shape {\n"
        "    String label() { return \"circle\"; }\n"
        "}\n"
        "class PairGroup(final Shape left, final Shape right) implements Group {\n"
        "    String label() { return \"group\"; }\n"
        "}\n"
        "String describe(Shape shape) {\n"
        "    return match (shape) {\n"
        "        Circle c => \"circle({c.radius})\",\n"
        "        PairGroup p => \"pair({describe(p.left)},{describe(p.right)})\",\n"
        "    };\n"
        "}\n"
        "class Base {\n"
        "}\n"
        "class Child extends Base {\n"
        "}\n"
        "String unsealed(Base value) {\n"
        "    return match (value) {\n"
        "        Child c => \"child\",\n"
        "        other => \"base\",\n"
        "    };\n"
        "}\n"
        "record Point(Int x, Int y);\n"
        "Int sum(Point point) {\n"
        "    return match (point) {\n"
        "        Point p => p.x + p.y,\n"
        "    };\n"
        "}\n"
        "Void main() {\n"
        "    println(eval(Add(Num(1), Num(2))));\n"
        "    println(describe(PairGroup(Circle(3), Circle(4))));\n"
        "    println(autoTag(AutoChild()));\n"
        "    println(unsealed(Child()));\n"
        "    println(sum(Point(2, 5)));\n"
        "}\n");
    if (!bag.empty()) {
        for (const Diagnostic& diagnostic : bag.all()) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(bag.empty());
}

TEST_CASE(sema_sealed_validation_errors) {
    {
        const DiagnosticBag bag = analyze_source(
            "sealed class S permits Nope {\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T038"), 1U);
        CHECK(any_message_contains(bag, "unknown permitted type 'Nope' in sealed class 'S'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "sealed class S permits S {\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T038"), 1U);
        CHECK(any_message_contains(bag, "'S' does not directly extend sealed class 'S'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "interface I {\n"
            "}\n"
            "sealed class S permits I {\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T038"), 1U);
        CHECK(any_message_contains(bag, "sealed class 'S' cannot permit interface 'I'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "sealed class S permits A, A {\n"
            "}\n"
            "class A extends S {\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T038"), 1U);
        CHECK(any_message_contains(bag, "duplicate permitted type 'A' in sealed class 'S'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "sealed class S permits A {\n"
            "}\n"
            "class A extends S {\n"
            "}\n"
            "class B extends S {\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T038"), 1U);
        CHECK(any_message_contains(bag,
                                   "class 'B' extends sealed class 'S' but is not permitted; add it to 'permits'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "sealed interface I permits J {\n"
            "}\n"
            "interface J extends I {\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T038"), 1U);
        CHECK(any_message_contains(bag,
                                   "permitted interface 'J' of sealed interface 'I' must also be sealed"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "sealed interface I permits A {\n"
            "}\n"
            "class A implements I {\n"
            "}\n"
            "class B implements I {\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T038"), 1U);
        CHECK(any_message_contains(bag,
                                   "class 'B' implements sealed interface 'I' but is not permitted; add it to 'permits'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "sealed interface I permits Nope {\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T038"), 1U);
        CHECK(any_message_contains(bag, "unknown permitted type 'Nope' in sealed interface 'I'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "sealed interface I permits E {\n"
            "}\n"
            "enum E {\n"
            "    One,\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T038"), 1U);
        CHECK(any_message_contains(bag, "sealed interface 'I' cannot permit enum 'E'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "sealed class Expr {\n"
            "}\n"
            "class Num extends Expr {\n"
            "}\n"
            "Void main() {\n"
            "    Expr e = Expr();\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T038"), 1U);
        CHECK(any_message_contains(bag, "sealed class 'Expr' cannot be instantiated directly"));
    }
}

TEST_CASE(sema_class_and_interface_pattern_errors) {
    {
        const DiagnosticBag bag = analyze_source(
            "class Base {\n"
            "}\n"
            "class Child extends Base {\n"
            "}\n"
            "Int f(Base value) {\n"
            "    return match (value) {\n"
            "        Child c => 1,\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T033"), 1U);
        CHECK(any_message_contains(bag, "non-exhaustive match on Base: add a wildcard '_' arm"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "sealed class S permits A, B {\n"
            "}\n"
            "class A extends S {\n"
            "}\n"
            "class B extends S {\n"
            "}\n"
            "Int f(S value) {\n"
            "    return match (value) {\n"
            "        A a => 1,\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T033"), 1U);
        CHECK(any_message_contains(bag, "non-exhaustive match on sealed type 'S': missing B"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "sealed interface Shape permits Circle, Group {\n"
            "}\n"
            "sealed interface Group extends Shape permits PairGroup {\n"
            "}\n"
            "class Circle implements Shape {\n"
            "}\n"
            "class PairGroup implements Group {\n"
            "}\n"
            "Int f(Shape shape) {\n"
            "    return match (shape) {\n"
            "        Circle c => 1,\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T033"), 1U);
        CHECK(any_message_contains(bag,
                                   "non-exhaustive match on sealed type 'Shape': missing PairGroup"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "class A {\n"
            "}\n"
            "class B {\n"
            "}\n"
            "Int f(A value) {\n"
            "    return match (value) {\n"
            "        B b => 1,\n"
            "        _ => 2,\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T032"), 1U);
        CHECK(any_message_contains(bag, "match pattern of type B does not match scrutinee type A"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "Int f(Int value) {\n"
            "    return match (value) {\n"
            "        Int x => 1,\n"
            "        _ => 2,\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T032"), 1U);
        CHECK(any_message_contains(bag, "match pattern type 'Int' must be a class or interface type"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "class A {\n"
            "}\n"
            "Int f(A value) {\n"
            "    return match (value) {\n"
            "        Nope n => 1,\n"
            "        _ => 2,\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T032"), 1U);
        CHECK(any_message_contains(bag, "unknown type 'Nope' in match pattern"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "sealed class S permits A, B {\n"
            "}\n"
            "class A extends S {\n"
            "}\n"
            "class B extends S {\n"
            "}\n"
            "Int f(S value) {\n"
            "    return match (value) {\n"
            "        A first => 1,\n"
            "        A second => 2,\n"
            "        B b => 3,\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T032"), 1U);
        CHECK(any_message_contains(bag, "unreachable match arm"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "sealed class S permits A, B {\n"
            "}\n"
            "class A extends S {\n"
            "}\n"
            "class B extends S {\n"
            "}\n"
            "Int f(S value) {\n"
            "    return match (value) {\n"
            "        A a => 1,\n"
            "        B b => 2,\n"
            "        _ => 3,\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T032"), 1U);
    }
    {
        const DiagnosticBag bag = analyze_source(
            "Int f(String? value) {\n"
            "    return match (value) {\n"
            "        _ => 1,\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T031"), 1U);
        CHECK(any_message_contains(bag, "cannot match on a value of type String?"));
    }
}

TEST_CASE(vm_sealed_class_and_interface_patterns) {
    const RunResult result = run_source(
        "sealed class Expr permits Num, Add {\n"
        "}\n"
        "class Num(final Int value) extends Expr {\n"
        "}\n"
        "class Add(final Expr left, final Expr right) extends Expr {\n"
        "}\n"
        "Int eval(Expr expr) {\n"
        "    return match (expr) {\n"
        "        Add a => eval(a.left) + eval(a.right),\n"
        "        Num n => n.value,\n"
        "    };\n"
        "}\n"
        "sealed interface Shape permits Circle, Rect, Group {\n"
        "    String label();\n"
        "}\n"
        "sealed interface Group extends Shape permits PairGroup {\n"
        "}\n"
        "class Circle(final Int radius) implements Shape {\n"
        "    String label() { return \"circle\"; }\n"
        "}\n"
        "class Rect(final Int width, final Int height) implements Shape {\n"
        "    String label() { return \"rect\"; }\n"
        "}\n"
        "class PairGroup(final Shape left, final Shape right) implements Group {\n"
        "    String label() { return \"group\"; }\n"
        "}\n"
        "String describe(Shape shape) {\n"
        "    return match (shape) {\n"
        "        Circle c => \"circle({c.radius})\",\n"
        "        Rect r => \"rect({r.width}x{r.height})\",\n"
        "        PairGroup p => \"pair({describe(p.left)},{describe(p.right)})\",\n"
        "    };\n"
        "}\n"
        "String viaInterface(Shape shape) {\n"
        "    return match (shape) {\n"
        "        Shape _ => \"shape:{shape.label()}\",\n"
        "    };\n"
        "}\n"
        "String classify(Int n) {\n"
        "    return match (n) {\n"
        "        0 => \"zero\",\n"
        "        other => \"other {other}\",\n"
        "    };\n"
        "}\n"
        "Void main() {\n"
        "    Expr expr = Add(Num(2), Add(Num(3), Num(4)));\n"
        "    println(eval(expr));\n"
        "    Shape shape = PairGroup(Circle(5), Rect(2, 3));\n"
        "    println(describe(shape));\n"
        "    println(viaInterface(shape));\n"
        "    println(classify(0));\n"
        "    println(classify(9));\n"
        "    Int x = 7;\n"
        "    println(match (x) {\n"
        "        y => \"bound {y}\",\n"
        "    });\n"
        "}\n");
    if (!result.compiled && !result.runtime_error) {
        for (const Diagnostic& diagnostic : result.diagnostics) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("9\n"
                         "pair(circle(5),rect(2x3))\n"
                         "shape:group\n"
                         "zero\n"
                         "other 9\n"
                         "bound 7\n"));
}

TEST_CASE(vm_pattern_binding_class_hierarchy_and_records) {
    const RunResult result = run_source(
        "class Base(final String name) {\n"
        "    String describe() { return \"base:{name}\"; }\n"
        "}\n"
        "class Child(String name, final Int size) extends Base(name) {\n"
        "    String describe() { return \"child:{name}:{size}\"; }\n"
        "}\n"
        "record Point(Int x, Int y);\n"
        "Int sum(Point point) {\n"
        "    return match (point) {\n"
        "        Point p => p.x + p.y,\n"
        "    };\n"
        "}\n"
        "String describeBase(Base value) {\n"
        "    return match (value) {\n"
        "        Child c => \"child {c.name} {c.size}\",\n"
        "        Base b => b.describe(),\n"
        "    };\n"
        "}\n"
        "String convert(Base value) {\n"
        "    return match (value) {\n"
        "        Child c => c.describe(),\n"
        "        other => other.describe(),\n"
        "    };\n"
        "}\n"
        "Void main() {\n"
        "    Base a = Base(\"a\");\n"
        "    Base b = Child(\"b\", 4);\n"
        "    println(describeBase(a));\n"
        "    println(describeBase(b));\n"
        "    println(convert(a));\n"
        "    println(convert(b));\n"
        "    println(sum(Point(3, 4)));\n"
        "}\n");
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("base:a\n"
                         "child b 4\n"
                         "base:a\n"
                         "child:b:4\n"
                         "7\n"));
}

TEST_CASE(format_codec_round_trips_sealed_patterns_and_interface_ids) {
    const std::string source =
        "sealed interface Shape permits Circle, Rect {\n"
        "}\n"
        "class Circle(final Int radius) implements Shape {\n"
        "}\n"
        "class Rect(final Int width, final Int height) implements Shape {\n"
        "}\n"
        "String describe(Shape shape) {\n"
        "    return match (shape) {\n"
        "        Circle c => \"circle({c.radius})\",\n"
        "        Rect r => \"rect({r.width}x{r.height})\",\n"
        "    };\n"
        "}\n"
        "Void main() {\n"
        "    Shape s = Rect(2, 5);\n"
        "    println(describe(s));\n"
        "}\n";
    SourceManager sources;
    const FileId file = sources.add("sealed.vela", source);
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, true);
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }
    CHECK_EQ(compiled.bytecode->interface_count, 1);
    CHECK_EQ(compiled.bytecode->classes.size(), 2U);
    CHECK_EQ(compiled.bytecode->classes[0].interface_ids.size(), 1U);

    CompiledArtifact artifact;
    artifact.program = *compiled.bytecode;
    artifact.sources.push_back(SourceSnapshot{"sealed.vela", sources.get(file).text});
    std::string encoded;
    std::string error;
    CHECK(encode_artifact(artifact, encoded, error));
    std::optional<CompiledArtifact> decoded = decode_artifact(encoded, error);
    CHECK(decoded.has_value());
    if (!decoded) {
        return;
    }
    CHECK_EQ(decoded->program.interface_count, 1);
    CHECK_EQ(decoded->program.classes[0].interface_ids.size(), 1U);
    std::stringstream output;
    Vm vm(decoded->program, output);
    auto run = vm.run();
    CHECK(run.has_value());
    CHECK_EQ(output.str(), std::string("rect(2x5)\n"));
}

TEST_CASE(vm_rejects_malformed_isinstance_bytecode) {
    {
        BytecodeProgram program;
        program.main_index = 0;
        FunctionBytecode fn;
        fn.name = "main";
        fn.arity = 0;
        fn.local_count = 0;
        Instruction test;
        test.op = OpCode::IsInstance;
        test.a = 0;
        test.b = 0;
        fn.code.push_back(test);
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
        Instruction test;
        test.op = OpCode::IsInstance;
        test.a = 5;
        test.b = 1;
        fn.code.push_back(test);
        Instruction ret;
        ret.op = OpCode::Return;
        fn.code.push_back(ret);
        fn.constants.push_back(std::int64_t{1});
        program.functions.push_back(fn);
        program.interface_count = 2;
        std::ostringstream out;
        Vm vm(program, out);
        auto result = vm.run();
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("interface index out of range") != std::string::npos);
    }
    {
        BytecodeProgram program;
        program.main_index = 0;
        program.interface_count = 1;
        ClassBytecode klass;
        klass.name = "K";
        klass.field_count = 0;
        program.classes.push_back(klass);
        FunctionBytecode fn;
        fn.name = "main";
        fn.arity = 0;
        fn.local_count = 0;
        Instruction push;
        push.op = OpCode::Constant;
        push.a = 0;
        fn.code.push_back(push);
        Instruction test;
        test.op = OpCode::IsInstance;
        test.a = 0;
        test.b = 3;
        fn.code.push_back(test);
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
        CHECK(result.error().message.find("invalid IsInstance target kind") != std::string::npos);
    }
}
