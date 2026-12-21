#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "format/bytecode_codec.hpp"
#include "front/ast.hpp"
#include "front/lexer.hpp"
#include "front/parser.hpp"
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

TEST_CASE(parser_function_types_lambdas_and_chained_calls) {
    const Parsed parsed = parse_source(
        "Func<Int, String> demo(Func<Int, Int> cb, Int x) {\n"
        "    Func<Int, Int> add = (Int a) { return a + x; };\n"
        "    Func<Int> bump = () { return 7; };\n"
        "    Int y = add(1);\n"
        "    Int z = (add)(2);\n"
        "    Func<Int, Func<Int, Int>> outer = (Int p) {\n"
        "        return (Int q) { return p + q; };\n"
        "    };\n"
        "    Int w = outer(1)(2);\n"
        "    return (Int n) { return \"v:{n}\"; };\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    if (!parsed.diagnostics.empty()) {
        dump_diagnostics(parsed.diagnostics);
    }
    CHECK(parsed.diagnostics.empty());
    const FunctionDecl& demo = parsed.program.functions[0];
    CHECK_EQ(demo.return_type->name, std::string("Func"));
    CHECK_EQ(demo.return_type->args.size(), 2U);
    CHECK_EQ(demo.params[0].type.name, std::string("Func"));
    CHECK_EQ(demo.params[0].type.args.size(), 2U);

    const auto& stmts = demo.body->statements;
    const auto& add_decl = static_cast<const VarDeclStmt&>(*stmts[0]);
    CHECK_EQ(add_decl.init->kind, ExprKind::Lambda);
    const auto& add_lambda = static_cast<const LambdaExpr&>(*add_decl.init);
    CHECK_EQ(add_lambda.params.size(), 1U);
    CHECK_EQ(add_lambda.params[0].name, std::string("a"));
    CHECK_EQ(add_lambda.params[0].type.name, std::string("Int"));
    CHECK(add_lambda.body != nullptr);
    CHECK_EQ(add_lambda.body->statements.size(), 1U);

    const auto& bump_decl = static_cast<const VarDeclStmt&>(*stmts[1]);
    CHECK_EQ(bump_decl.init->kind, ExprKind::Lambda);
    CHECK(static_cast<const LambdaExpr&>(*bump_decl.init).params.empty());

    // `(add)(2)` is a value call; `add(1)` stays a named CallExpr routed to the local.
    const auto& y_decl = static_cast<const VarDeclStmt&>(*stmts[2]);
    CHECK_EQ(y_decl.init->kind, ExprKind::Call);
    const auto& z_decl = static_cast<const VarDeclStmt&>(*stmts[3]);
    CHECK_EQ(z_decl.init->kind, ExprKind::CallValue);
    const auto& z_call = static_cast<const CallValueExpr&>(*z_decl.init);
    CHECK_EQ(z_call.target->kind, ExprKind::Name);
    CHECK_EQ(z_call.args.size(), 1U);

    const auto& outer_decl = static_cast<const VarDeclStmt&>(*stmts[4]);
    CHECK_EQ(outer_decl.init->kind, ExprKind::Lambda);
    const auto& outer_lambda = static_cast<const LambdaExpr&>(*outer_decl.init);
    CHECK_EQ(outer_lambda.body->statements.size(), 1U);
    const auto& outer_ret = static_cast<const ReturnStmt&>(*outer_lambda.body->statements[0]);
    CHECK_EQ(outer_ret.value->kind, ExprKind::Lambda);

    // `outer(1)(2)` chains a value call on a call result.
    const auto& w_decl = static_cast<const VarDeclStmt&>(*stmts[5]);
    CHECK_EQ(w_decl.init->kind, ExprKind::CallValue);
    const auto& w_call = static_cast<const CallValueExpr&>(*w_decl.init);
    CHECK_EQ(w_call.target->kind, ExprKind::Call);

    const auto& ret = static_cast<const ReturnStmt&>(*stmts[6]);
    CHECK_EQ(ret.value->kind, ExprKind::Lambda);
    CHECK_EQ(static_cast<const LambdaExpr&>(*ret.value).params[0].name, std::string("n"));
}

TEST_CASE(parser_lambda_errors) {
    {
        const Parsed parsed = parse_source(
            "Void main() {\n"
            "    Func<Int, Int> f = (x) { return x; };\n"
            "}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P001"));
        CHECK(any_message_contains(parsed.diagnostics,
                                   "expected a parameter name in the lambda"));
    }
    {
        const Parsed parsed = parse_source(
            "Void main() {\n"
            "    Func<Int, Int> f = (Int x { return x; };\n"
            "}\n");
        CHECK(parsed.diagnostics.has_errors());
    }
    {
        const Parsed parsed = parse_source(
            "Void main() {\n"
            "    Func<Int> f = () { return 1; };\n"
            "    Func<Void> g = () { println(\"x\"); };\n"
            "}\n");
        CHECK(parsed.diagnostics.empty());
    }
}

TEST_CASE(sema_function_types_assignability_and_nullability) {
    const DiagnosticBag valid = analyze_source(
        "class Animal(final String name) {\n"
        "}\n"
        "class Dog(String name, final String breed) extends Animal(name) {\n"
        "}\n"
        "String speak(Animal animal) {\n"
        "    return \"animal:{animal.name}\";\n"
        "}\n"
        "Dog makeDog(Int n) {\n"
        "    return Dog(\"d{n}\", \"lab\");\n"
        "}\n"
        "Void demo() {\n"
        "    Func<Animal, String> exact = speak;\n"
        "    Func<Dog, String> contravariant = speak;\n"
        "    Func<Int, Dog> narrowReturn = makeDog;\n"
        "    Func<Int, Animal> wideReturn = narrowReturn;\n"
        "    Func<Int, Func<Int, Int>> nested = (Int x) {\n"
        "        return (Int y) { return x + y; };\n"
        "    };\n"
        "    Func<Animal, String> lambda = (Animal a) { return a.name; };\n"
        "    Func<Dog, String> widerLambda = (Animal a) { return a.name; };\n"
        "    Func<Void> noop = () { };\n"
        "    Func<Void>? maybe = null;\n"
        "    if (maybe != null) {\n"
        "        maybe!();\n"
        "    }\n"
        "    String s = exact(Dog(\"rex\", \"lab\")) + contravariant(Dog(\"a\", \"b\"));\n"
        "    Animal a = wideReturn(1);\n"
        "    String dogResult = widerLambda(Dog(\"z\", \"q\"));\n"
        "    println(\"{s} {a.name} {nested(1)(2)} {lambda(a)}\") ;\n"
        "    println(dogResult);\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    if (!valid.empty()) {
        dump_diagnostics(valid);
    }
    CHECK(valid.empty());
}

TEST_CASE(sema_function_type_errors_and_misuse) {
    {
        const DiagnosticBag bag = analyze_source(
            "Void main() {\n"
            "    Func f = null;\n"
            "    Func<Void, Int> badParam = null;\n"
            "    Func<Int, Int> f1 = null;\n"
            "    Bool eq = f1 == f1;\n"
            "    println(f1);\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T003"), 1U);
        CHECK_EQ(count_code(bag, "T013"), 1U);
        CHECK_EQ(count_code(bag, "T005"), 1U);
        CHECK_EQ(count_code(bag, "T001"), 2U);
        CHECK(any_message_contains(bag,
                                   "type 'Func' requires at least one type argument (parameters..., return type), e.g. Func<Int, String>"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "Void main() {\n"
            "    Func<Int, Int> f = null;\n"
            "    String s = match (f) {\n"
            "        _ => \"x\",\n"
            "    };\n"
            "}\n");
        // null to non-null gives T001; Func is not matchable (T031).
        CHECK(has_diagnostic(bag, "T031"));
        CHECK(has_diagnostic(bag, "T001"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "class Func {\n"
            "}\n"
            "Int Func() {\n"
            "    return 1;\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T009"), 2U);
    }
}

TEST_CASE(sema_lambda_and_indirect_call_errors) {
    {
        const DiagnosticBag bag = analyze_source(
            "Void main() {\n"
            "    (Int x) { return x; };\n"
            "}\n");
        CHECK(has_diagnostic(bag, "T042"));
        CHECK(any_message_contains(bag,
                                   "cannot infer the type of a lambda; add a Func<..., R> annotation"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "class Animal {\n"
            "}\n"
            "class Dog extends Animal {\n"
            "}\n"
            "Void main() {\n"
            "    Func<Int, Int> wrongCount = (Int x, Int y) { return x; };\n"
            "    Func<Animal, Int> wrongParam = (Dog d) { return 1; };\n"
            "    Func<Int, Int> missingReturn = (Int x) { println(x); };\n"
            "    Int mutable = 1;\n"
            "    Func<Int, Int> writesCapture = (Int x) { mutable = mutable + 1; return x; };\n"
            "    Func<Int> breaks = () { break; return 0; };\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T042"), 2U);
        CHECK_EQ(count_code(bag, "T008"), 1U);
        CHECK_EQ(count_code(bag, "T006"), 1U);
        CHECK_EQ(count_code(bag, "T020"), 1U);
        CHECK(any_message_contains(bag,
                                   "lambda has 2 parameters but the expected Func<Int, Int> has 1"));
        CHECK(any_message_contains(bag,
                                   "lambda parameter 'd' of type Dog cannot accept expected parameter type Animal"));
        CHECK(any_message_contains(bag,
                                   "lambda must return a value of type Int on all paths"));
        CHECK(any_message_contains(bag, "cannot assign to immutable variable 'mutable'"));
        CHECK(any_message_contains(bag, "'break' can only be used inside a loop"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "class Holder {\n"
            "    Func<Int, Int> f = (Int x) { return x; };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T042"), 1U);
        CHECK(any_message_contains(bag, "lambdas are not allowed in field initializers"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "Int addOne(Int x) { return x + 1; }\n"
            "Void main() {\n"
            "    Int n = 1;\n"
            "    n(2);\n"
            "    Func<Int, Int>? maybe = null;\n"
            "    maybe(1);\n"
            "    Func<Int, Int> f = addOne;\n"
            "    f(1, 2);\n"
            "    f(\"bad\");\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T042"), 1U);
        CHECK_EQ(count_code(bag, "T037"), 1U);
        CHECK_EQ(count_code(bag, "T004"), 1U);
        CHECK_EQ(count_code(bag, "T001"), 1U);
        CHECK(any_message_contains(bag,
                                   "cannot call a value of type Int; only Func values are callable"));
        CHECK(any_message_contains(bag,
                                   "cannot call a value of nullable type Func<Int, Int>?; narrow it or unwrap it with '!' first"));
        CHECK(any_message_contains(bag, "function value expects 1 argument, found 2"));
        CHECK(any_message_contains(bag,
                                   "argument 1 to function value expects Int, found String"));
    }
}

TEST_CASE(vm_closures_captures_and_higher_order) {
    const RunResult run = run_source(R"(
Func<Int, Int> makeAdder(Int amount) {
    return (Int x) { return x + amount; };
}

Int apply(Func<Int, Int> f, Int x) {
    return f(x);
}

Int applyTwice(Func<Int, Int> f, Int x) {
    return f(f(x));
}

Func<Int, Int> compose(Func<Int, Int> first, Func<Int, Int> second) {
    return (Int x) { return second(first(x)); };
}

Int addOne(Int x) { return x + 1; }
Int timesTwo(Int x) { return x * 2; }

Void main() {
    Func<Int, Int> add5 = makeAdder(5);
    println(add5(10));
    println(add5(1));
    println(apply((Int x) { return x * 3; }, 7));
    println(applyTwice((Int x) { return x + 4; }, 1));
    Func<Int, Int> pipeline = compose(addOne, timesTwo);
    println(pipeline(5));
    Func<Int, Int> reference = addOne;
    println(reference(41));

    Int outer = 10;
    Func<Int, Int> snapshot = (Int x) { return x + outer; };
    outer = 99;
    println(snapshot(1));
    println(outer);

    Func<Int, Int> shadow = (Int outer) { return outer * 2; };
    println(shadow(7));

    Func<Int> constant = () { return 7; };
    println(constant());

    Func<Void> announce = () { println("called"); };
    announce();
    announce();

    Func<Int, Int>? maybe = null;
    println(maybe == null);
    maybe = add5;
    println(maybe!(20));

    Func<Int, Func<Int, Int>> nested = (Int x) {
        return (Int y) { return x + y + outer; };
    };
    Func<Int, Int> partial = nested(10);
    println(partial(5));

    Int total = 0;
    for (Int i in 0..3) {
        Func<Int, Int> captureLoop = (Int x) { return x + i; };
        total = total + captureLoop(10);
    }
    println(total);
}
)");
    if (!run.compiled && !run.runtime_error) {
        dump_diagnostics(run.diagnostics);
    }
    CHECK(run.compiled);
    CHECK(!run.runtime_error);
    CHECK_EQ(run.output, std::string("15\n"
                                     "6\n"
                                     "21\n"
                                     "9\n"
                                     "12\n"
                                     "42\n"
                                     "11\n"
                                     "99\n"
                                     "14\n"
                                     "7\n"
                                     "called\n"
                                     "called\n"
                                     "true\n"
                                     "25\n"
                                     "114\n"
                                     "33\n"));
}

TEST_CASE(vm_closures_capture_this_and_nested_methods) {
    const RunResult run = run_source(R"(
class Counter(final Int start) {
    Int value = start;

    Func<Int, Int> makeSetter() {
        return (Int delta) {
            value = value + delta;
            return value;
        };
    }

    Func<Int, Int> makeReader() {
        return (Int offset) { return value + offset; };
    }

    Func<Int, Func<Int, Int>> makeStepper() {
        return (Int step) {
            return (Int x) {
                value = value + step;
                return value + x;
            };
        };
    }
}

interface Greeter {
    String prefix();

    String greet(Int n) {
        Func<Int, String> format = (Int x) { return "{prefix()}:{x}"; };
        return format(n);
    }
}

class Simple(final String p) implements Greeter {
    String prefix() { return p; }
}

Void main() {
    Counter counter = Counter(10);
    Func<Int, Int> setter = counter.makeSetter();
    Func<Int, Int> reader = counter.makeReader();
    println(setter(5));
    println(reader(1));
    println(setter(-2));
    println(reader(0));

    Func<Int, Func<Int, Int>> nested = counter.makeStepper();
    Func<Int, Int> step = nested(3);
    println(step(1));
    println(step(2));

    Greeter greeter = Simple("hi");
    println(greeter.greet(4));
}
)");
    if (!run.compiled && !run.runtime_error) {
        dump_diagnostics(run.diagnostics);
    }
    CHECK(run.compiled);
    CHECK(!run.runtime_error);
    CHECK_EQ(run.output, std::string("15\n"
                                     "16\n"
                                     "13\n"
                                     "13\n"
                                     "17\n"
                                     "21\n"
                                     "hi:4\n"));
}

TEST_CASE(vm_closures_callee_evaluation_order_and_result_try) {
    const RunResult run = run_source(R"(
class Factory {
    Int calls = 0;

    Func<Int, Int> make(Int base) {
        calls = calls + 1;
        println("make:{base}");
        return (Int x) { return base + x; };
    }
}

Int argument(Int n) {
    println("arg:{n}");
    return n;
}

Result<Int, String> parse(Int n) {
    if (n < 0) {
        return Err("neg:{n}");
    }
    return Ok(n * 2);
}

Void main() {
    Factory factory = Factory();
    Int result = factory.make(10)(argument(5));
    println(result);
    println("calls={factory.calls}");

    Func<Int, Result<Int, String>> checked = (Int n) {
        Int value = parse(n)?;
        return Ok(value + 1);
    };
    println(checked(4));
    println(checked(-3));

    Func<Int, Int> addOne = (Int x) { return x + 1; };
    Func<Int, Int>? maybe = addOne;
    println(maybe!(9));
}
)");
    if (!run.compiled && !run.runtime_error) {
        dump_diagnostics(run.diagnostics);
    }
    CHECK(run.compiled);
    CHECK(!run.runtime_error);
    CHECK_EQ(run.output, std::string("make:10\n"
                                     "arg:5\n"
                                     "15\n"
                                     "calls=1\n"
                                     "Ok(9)\n"
                                     "Err(neg:-3)\n"
                                     "10\n"));
}

TEST_CASE(vm_closures_gc_traces_captures) {
    const std::string source = R"(
Func<Int, String> make(Int i) {
    String label = "item-{i}";
    return (Int x) { return "{label}:{x}"; };
}

Void main() {
    Int total = 0;
    for (Int i in 0..2000) {
        Func<Int, String> f = make(i);
        String text = f(i);
        total = total + len(text);
    }
    println("done:{total}");
}
)";
    SourceManager sources;
    const FileId file = sources.add("gc_closure.vela", source);
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, true);
    if (!compiled.ok()) {
        dump_diagnostics(bag);
    }
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }
    std::ostringstream output;
    VmOptions options;
    options.gc_threshold = 256;
    Vm vm(*compiled.bytecode, output, options);
    auto run = vm.run();
    CHECK(run.has_value());
    CHECK(vm.heap().collections() > 0);
    std::size_t expected = 0;
    for (int i = 0; i < 2000; ++i) {
        const std::string digits = std::to_string(i);
        // "item-" + digits + ":" + digits
        expected += 5 + digits.size() + 1 + digits.size();
    }
    CHECK_EQ(output.str(), "done:" + std::to_string(expected) + "\n");
}

TEST_CASE(format_codec_round_trips_closures) {
    const std::string source = R"(
Func<Int, Int> makeAdder(Int amount) {
    return (Int x) { return x + amount; };
}

Func<Int, Func<Int, Int>> makeFactory(Int base) {
    return (Int step) {
        return (Int x) { return base + step + x; };
    };
}

Void main() {
    Func<Int, Int> add5 = makeAdder(5);
    println(add5(10));
    Func<Int, Func<Int, Int>> factory = makeFactory(100);
    Func<Int, Int> partial = factory(20);
    println(partial(3));
    Func<Int, Int>? maybe = add5;
    println(maybe == null);
    println(maybe!(1));
}
)";
    SourceManager sources;
    const FileId file = sources.add("closures.vela", source);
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
    artifact.sources.push_back(SourceSnapshot{"closures.vela", sources.get(file).text});
    std::string encoded;
    std::string error;
    CHECK(encode_artifact(artifact, encoded, error));
    CHECK_EQ(static_cast<unsigned char>(encoded[4]), 5);
    std::optional<CompiledArtifact> decoded = decode_artifact(encoded, error);
    CHECK(decoded.has_value());
    if (!decoded) {
        return;
    }
    std::ostringstream output;
    Vm vm(decoded->program, output);
    auto run = vm.run();
    CHECK(run.has_value());
    CHECK_EQ(output.str(), std::string("15\n123\nfalse\n6\n"));
}

TEST_CASE(vm_closures_across_packages) {
    const RunResult result = run_units(
        {
            {"base.vela",
             "package p.base;\n"
             "public Func<Int, Int> makeAdder(Int amount) {\n"
             "    return (Int x) { return x + amount; };\n"
             "}\n"
             "public Int apply(Func<Int, Int> f, Int value) {\n"
             "    return f(value);\n"
             "}\n"
             "public Int twice(Int x) {\n"
             "    return x * 2;\n"
             "}\n"},
            {"main.vela",
             "package p.main;\n"
             "import p.base.makeAdder;\n"
             "import p.base.apply;\n"
             "import p.base.twice;\n"
             "Void main() {\n"
             "    Func<Int, Int> add7 = makeAdder(7);\n"
             "    println(apply(add7, 3));\n"
             "    println(apply((Int x) { return x + 10; }, 4));\n"
             "    Func<Int, Int> reference = twice;\n"
             "    println(reference(6));\n"
             "}\n"},
        },
        1);
    if (!result.compiled && !result.runtime_error) {
        dump_diagnostics(result.diagnostics);
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output, std::string("10\n"
                                        "14\n"
                                        "12\n"));
}

TEST_CASE(vm_rejects_malformed_closure_bytecode) {
    const auto run_program = [](BytecodeProgram program) {
        std::ostringstream out;
        Vm vm(program, out);
        return vm.run();
    };
    const auto make_program = []() {
        BytecodeProgram program;
        program.main_index = 0;
        FunctionBytecode main_fn;
        main_fn.name = "main";
        main_fn.arity = 0;
        main_fn.local_count = 0;
        FunctionBytecode target;
        target.name = "target";
        target.arity = 0;
        target.local_count = 0;
        target.capture_count = 0;
        Instruction ret;
        ret.op = OpCode::Return;
        target.code.push_back(ret);
        program.functions.push_back(std::move(main_fn));
        program.functions.push_back(std::move(target));
        return program;
    };
    {
        BytecodeProgram program = make_program();
        Instruction make;
        make.op = OpCode::MakeClosure;
        make.a = 1;
        make.b = 1; // target has capture_count 0
        program.functions[0].code.push_back(make);
        auto result = run_program(std::move(program));
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("MakeClosure capture count mismatch") !=
              std::string::npos);
    }
    {
        BytecodeProgram program = make_program();
        program.functions[1].capture_count = 1;
        program.functions[1].arity = 1;
        program.functions[1].local_count = 1;
        Instruction make;
        make.op = OpCode::MakeClosure;
        make.a = 1;
        make.b = 1; // no capture value on stack
        program.functions[0].code.push_back(make);
        auto result = run_program(std::move(program));
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("stack underflow in MakeClosure") != std::string::npos);
    }
    {
        BytecodeProgram program = make_program();
        Instruction make;
        make.op = OpCode::MakeClosure;
        make.a = 99;
        make.b = 0;
        program.functions[0].code.push_back(make);
        auto result = run_program(std::move(program));
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("MakeClosure function index out of range") !=
              std::string::npos);
    }
    {
        BytecodeProgram program = make_program();
        Instruction call;
        call.op = OpCode::CallValue;
        call.a = 0;
        program.functions[0].code.push_back(call);
        auto result = run_program(std::move(program));
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("stack underflow in CallValue") != std::string::npos);
    }
    {
        BytecodeProgram program = make_program();
        Instruction push;
        push.op = OpCode::Constant;
        push.a = 0;
        Instruction call;
        call.op = OpCode::CallValue;
        call.a = 0;
        program.functions[0].code.push_back(push);
        program.functions[0].code.push_back(call);
        program.functions[0].constants.push_back(std::int64_t{7});
        auto result = run_program(std::move(program));
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("CallValue on a non-Func value") != std::string::npos);
    }
    {
        BytecodeProgram program = make_program();
        program.functions[1].arity = 1;
        program.functions[1].local_count = 1;
        Instruction make;
        make.op = OpCode::MakeClosure;
        make.a = 1;
        make.b = 0;
        Instruction call;
        call.op = OpCode::CallValue;
        call.a = 0;
        program.functions[0].code.push_back(make);
        program.functions[0].code.push_back(call);
        auto result = run_program(std::move(program));
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("call arity mismatch for 'target'") != std::string::npos);
    }
}
