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

TEST_CASE(parser_result_type_try_and_patterns) {
    const Parsed parsed = parse_source(
        "Result<Result<Int, String>, String> wrap(Result<Int, String>? maybe) {\n"
        "    Int x = 1 + 2?;\n"
        "    Result<Int, String> r = Ok(x);\n"
        "    String s = match (r) {\n"
        "        Ok(v) if v > 0 => \"ok:{v}\",\n"
        "        Ok(_) => \"ok\",\n"
        "        Err(e) => \"err:{e}\",\n"
        "    };\n"
        "    return Ok(r);\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    if (!parsed.diagnostics.empty()) {
        dump_diagnostics(parsed.diagnostics);
    }
    CHECK(parsed.diagnostics.empty());
    const FunctionDecl& wrap = parsed.program.functions[0];
    CHECK_EQ(wrap.return_type->name, std::string("Result"));
    CHECK_EQ(wrap.return_type->args.size(), 2U);
    CHECK_EQ(wrap.return_type->args[0].name, std::string("Result"));
    CHECK_EQ(wrap.return_type->args[0].args.size(), 2U);
    CHECK_EQ(wrap.return_type->args[1].name, std::string("String"));
    CHECK_EQ(wrap.params[0].type.name, std::string("Result"));
    CHECK_EQ(wrap.params[0].type.args.size(), 2U);
    CHECK(wrap.params[0].type.nullable);

    const auto& statements = wrap.body->statements;
    const auto& x_decl = static_cast<const VarDeclStmt&>(*statements[0]);
    // Postfix `?` binds tighter than `+`: `x = 1 + (2?)`.
    CHECK_EQ(x_decl.init->kind, ExprKind::Binary);
    const auto& add = static_cast<const BinaryExpr&>(*x_decl.init);
    CHECK_EQ(add.op, BinaryOp::Add);
    CHECK_EQ(add.rhs->kind, ExprKind::Try);
    CHECK_EQ(add.lhs->kind, ExprKind::IntLit);

    const auto& s_decl = static_cast<const VarDeclStmt&>(*statements[2]);
    const auto& match = static_cast<const MatchExpr&>(*s_decl.init);
    CHECK_EQ(match.arms.size(), 3U);
    CHECK_EQ(match.arms[0].pattern.kind, PatternKind::ResultOk);
    CHECK_EQ(match.arms[0].pattern.binding_name, std::string("v"));
    CHECK(match.arms[0].guard != nullptr);
    CHECK_EQ(match.arms[1].pattern.kind, PatternKind::ResultOk);
    CHECK_EQ(match.arms[1].pattern.binding_name, std::string("_"));
    CHECK_EQ(match.arms[2].pattern.kind, PatternKind::ResultErr);
    CHECK_EQ(match.arms[2].pattern.binding_name, std::string("e"));

    const auto& ret = static_cast<const ReturnStmt&>(*statements[3]);
    CHECK_EQ(ret.value->kind, ExprKind::Call);
    const auto& call = static_cast<const CallExpr&>(*ret.value);
    CHECK_EQ(call.callee, std::string("Ok"));
}

TEST_CASE(parser_result_pattern_and_try_errors) {
    {
        const Parsed parsed = parse_source(
            "String f(Result<Int, String> r) {\n"
            "    return match (r) {\n"
            "        Ok() => \"bad\",\n"
            "        _ => \"ok\",\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P002"));
        CHECK(any_message_contains(parsed.diagnostics,
                                   "expected a binding name or '_' in 'Ok(...)' pattern"));
    }
    {
        const Parsed parsed = parse_source(
            "String f(Result<Int, String> r) {\n"
            "    return match (r) {\n"
            "        Err(e => \"bad\",\n"
            "        _ => \"ok\",\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P001"));
        CHECK(any_message_contains(parsed.diagnostics,
                                   "expected ')' after the 'Err' pattern binding"));
    }
    {
        const Parsed parsed = parse_source(
            "Void main() {\n"
            "    Int x = 1;\n"
            "    Int? y = null;\n"
            "}\n");
        CHECK(parsed.diagnostics.empty());
    }
}

TEST_CASE(sema_result_types_printing_and_equality) {
    const DiagnosticBag valid = analyze_source(
        "class Animal(final String name) {\n"
        "}\n"
        "class Dog(String name, final String breed) extends Animal(name) {\n"
        "}\n"
        "Result<Dog, String> dogResult(Dog dog) {\n"
        "    return Ok(dog);\n"
        "}\n"
        "Result<Animal, String> widen(Dog dog) {\n"
        "    Result<Dog, String> narrow = dogResult(dog);\n"
        "    Result<Animal, String> wide = narrow;\n"
        "    return wide;\n"
        "}\n"
        "Void main() {\n"
        "    Result<List<Int>, String> listResult = Ok([1, 2]);\n"
        "    Result<Int, String>? maybe = null;\n"
        "    Result<Result<Int, String>, String> nested = Ok(Ok(1));\n"
        "    println(listResult);\n"
        "    println(toString(nested));\n"
        "    if (maybe != null) {\n"
        "        println(maybe!);\n"
        "    }\n"
        "}\n");
    if (!valid.empty()) {
        dump_diagnostics(valid);
    }
    CHECK(valid.empty());

    const DiagnosticBag invalid = analyze_source(
        "Void main() {\n"
        "    Result<Int> a = Ok(1);\n"
        "    Result<Int, String, Bool> b = Ok(1);\n"
        "    Result<Void, String> c = Ok(1);\n"
        "    Result<Int, Void> d = Ok(1);\n"
        "    Result r = Ok(1);\n"
        "    Result<Int, String> x = Ok(1);\n"
        "    Result<Int, String> y = Ok(2);\n"
        "    Bool eq = x == y;\n"
        "    Result<Int, String>? maybe = null;\n"
        "    println(maybe);\n"
        "}\n");
    CHECK_EQ(count_code(invalid, "T003"), 3U);
    CHECK_EQ(count_code(invalid, "T013"), 2U);
    CHECK(has_diagnostic(invalid, "T005"));
    CHECK(any_message_contains(invalid,
                               "type 'Result' requires exactly two type arguments, e.g. Result<Int, String>"));
    CHECK(any_message_contains(invalid, "found Result<Int, String>?"));
}

TEST_CASE(sema_result_constructor_errors) {
    const DiagnosticBag bag = analyze_source(
        "class Animal {\n"
        "}\n"
        "class Dog extends Animal {\n"
        "}\n"
        "Result<Int, String> ok(Int x) { return Ok(x); }\n"
        "Result<Int, String> err(String e) { return Err(e); }\n"
        "Result<Animal, String> upcast() { return Ok(Dog()); }\n"
        "Result<Int, String> wrongOk() { return Ok(Dog()); }\n"
        "Result<Int, String> wrongErr() { return Err(1); }\n"
        "Result<Int, String> arity() { return Ok(1, 2); }\n"
        "Result<Int, String> voidOk() { return Ok(println(\"x\")); }\n"
        "Result<Int, String> voidErr() { return Err(println(\"x\")); }\n"
        "Int badContext() { return Ok(1); }\n"
        "Void main() {\n"
        "    Ok(1);\n"
        "    Err(\"x\");\n"
        "    Result<Int, String> r = Ok(1);\n"
        "    Result<Int, String>? maybe = Ok(2);\n"
        "    Result<Int, String> fromVar = r;\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T041"), 3U);
    CHECK_EQ(count_code(bag, "T004"), 1U);
    CHECK_EQ(count_code(bag, "T011"), 2U);
    CHECK_EQ(count_code(bag, "T001"), 2U);
    CHECK(any_message_contains(bag, "cannot infer the Result type of 'Ok(...)'; add a Result<T, E> annotation"));
    CHECK(any_message_contains(bag, "'Ok(...)' requires a Result<T, E> context, found Int"));
    CHECK(any_message_contains(bag, "Ok expects 1 argument, found 2"));
    CHECK(any_message_contains(bag, "cannot store a Void value in a Result"));
    CHECK(any_message_contains(bag, "Ok payload type mismatch: expected Int, found Dog"));
    CHECK(any_message_contains(bag, "Err payload type mismatch: expected String, found Int"));
}

TEST_CASE(sema_result_try_propagation_errors) {
    const DiagnosticBag bag = analyze_source(
        "Int plain(Result<Int, String> r) {\n"
        "    Int x = r?;\n"
        "    return x;\n"
        "}\n"
        "Result<Int, String> nullableOperand(Result<Int, String>? r) {\n"
        "    Int x = r?;\n"
        "    return Ok(x);\n"
        "}\n"
        "Result<Int, String> nonResult(Int n) {\n"
        "    Int x = n?;\n"
        "    return Ok(x);\n"
        "}\n"
        "Result<Int, String> errorMismatch(Result<Int, Int> r) {\n"
        "    Int x = r?;\n"
        "    return Ok(x);\n"
        "}\n"
        "Result<Int, String>? nullableReturn(Result<Int, String> r) {\n"
        "    Int x = r?;\n"
        "    return Ok(x);\n"
        "}\n"
        "Void main() {\n"
        "    Int x = Ok(1)?;\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T041"), 6U);
    CHECK(any_message_contains(bag, "error propagation '?' can only be used in a function returning Result<T, E>; current return type is Int"));
    CHECK(any_message_contains(bag, "error propagation '?' requires a non-nullable Result<T, E>, found Result<Int, String>?"));
    CHECK(any_message_contains(bag, "error propagation '?' requires a non-nullable Result<T, E>, found Int"));
    CHECK(any_message_contains(bag, "error propagation '?' error type mismatch: expression has Int, but the function returns Result<Int, String>"));
    CHECK(any_message_contains(bag, "cannot infer the Result type of 'Ok(...)'; add a Result<T, E> annotation"));
}

TEST_CASE(sema_result_pattern_coverage_and_reachability) {
    {
        const DiagnosticBag bag = analyze_source(
            "String f(Result<Int, String> r, Bool flag) {\n"
            "    return match (r) {\n"
            "        Ok(v) if v > 0 => \"pos\",\n"
            "        Err(e) => \"err:{e}\",\n"
            "    };\n"
            "}\n"
            "String g(Result<Int, String> r, Bool flag) {\n"
            "    return match (r) {\n"
            "        Ok(v) => \"ok\",\n"
            "        Err(e) if flag => \"guarded-err\",\n"
            "    };\n"
            "}\n"
            "String h(Result<Int, String> r) {\n"
            "    return match (r) {\n"
            "        Ok(_) if r == null => \"bad\",\n"
            "        Ok(v) => \"ok:{v}\",\n"
            "        Err(_) => \"err\",\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK(has_diagnostic(bag, "T033"));
        CHECK_EQ(count_code(bag, "T033"), 2U);
        CHECK(any_message_contains(bag, "non-exhaustive match on Result: missing Ok"));
        CHECK(any_message_contains(bag, "non-exhaustive match on Result: missing Err"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "String f(Result<Int, String> r, Bool flag) {\n"
            "    return match (r) {\n"
            "        Ok(v) if v > 0 => \"big\",\n"
            "        Ok(v) if v < 0 => \"neg\",\n"
            "        Ok(v) => \"ok:{v}\",\n"
            "        Err(_) if flag => \"err-flag\",\n"
            "        Err(e) => \"err:{e}\",\n"
            "    };\n"
            "}\n"
            "String g(Result<Int, String> r) {\n"
            "    return match (r) {\n"
            "        Ok(v) => \"ok\",\n"
            "        Ok(v) if v > 0 => \"unreachable\",\n"
            "        Err(e) => \"err\",\n"
            "        Err(e) if e == \"\" => \"unreachable2\",\n"
            "    };\n"
            "}\n"
            "String h(Result<Int, String> r) {\n"
            "    return match (r) {\n"
            "        Ok(v) => \"ok\",\n"
            "        Err(e) => \"err\",\n"
            "        _ => \"dead\",\n"
            "    };\n"
            "}\n"
            "String intPattern(Int n) {\n"
            "    return match (n) {\n"
            "        Ok(v) => \"ok\",\n"
            "        _ => \"n\",\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T032"), 4U);
        CHECK(any_message_contains(bag, "match pattern 'Ok(...)' does not match scrutinee type Int"));
        CHECK(any_message_contains(bag, "non-exhaustive match on Result: missing Err") == false);
    }
    {
        const DiagnosticBag bag = analyze_source(
            "String f(Result<Int, String>? maybe) {\n"
            "    return match (maybe) {\n"
            "        _ => \"x\",\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK(has_diagnostic(bag, "T031"));
    }
}

TEST_CASE(vm_result_constructors_patterns_and_printing) {
    const RunResult run = run_source(R"(
class Animal(final String name) {
}

class Dog(String name, final String breed) extends Animal(name) {
}

Result<Dog, String> dogResult(Dog dog) {
    return Ok(dog);
}

Result<Animal, String> widen(Dog dog) {
    Result<Dog, String> narrow = dogResult(dog);
    Result<Animal, String> wide = narrow;
    return wide;
}

String show(Result<Int, String> r, Bool flag) {
    return match (r) {
        Ok(v) if v > 40 && flag => "big:{v}",
        Ok(v) => "ok:{v}",
        Err(e) if flag => "err-flagged:{e}",
        Err(e) => "err:{e}",
    };
}

String wildcard(Result<Int, String> r) {
    return match (r) {
        Ok(v) => "some:{v}",
        _ => "fallback",
    };
}

Void main() {
    Result<Int, String> a = Ok(5);
    Result<Int, String> b = Err("oops");
    println(a);
    println(b);
    println(toString(a));
    println("{b}");

    println(show(a, true));
    println(show(Ok(50), true));
    println(show(Ok(50), false));
    println(show(b, true));
    println(show(b, false));
    println(show(Err("quiet"), false));
    println(wildcard(Ok(7)));
    println(wildcard(Err("ignored")));

    Result<Int, String>? maybe = null;
    println(maybe == null);
    maybe = Ok(9);
    println(maybe!);

    String aliasOne = match (a) {
        Ok(v) => "alias:{v}",
        Err(e) => "alias-err",
    };
    String aliasTwo = match (a) {
        Ok(v) => "again:{v}",
        Err(e) => "again-err",
    };
    println(aliasOne);
    println(aliasTwo);

    Result<List<Int>, String> listResult = Ok([1, 2, 3]);
    println(listResult);

    Result<Result<Int, String>, String> nested =
        nestedValue();
    println(nested);
}

Result<Result<Int, String>, String> nestedValue() {
    return Ok(Err("inner"));
}
)");
    if (!run.compiled && !run.runtime_error) {
        dump_diagnostics(run.diagnostics);
    }
    CHECK(run.compiled);
    CHECK(!run.runtime_error);
    CHECK_EQ(run.output, std::string("Ok(5)\n"
                                     "Err(oops)\n"
                                     "Ok(5)\n"
                                     "Err(oops)\n"
                                     "ok:5\n"
                                     "big:50\n"
                                     "ok:50\n"
                                     "err-flagged:oops\n"
                                     "err:oops\n"
                                     "err:quiet\n"
                                     "some:7\n"
                                     "fallback\n"
                                     "true\n"
                                     "Ok(9)\n"
                                     "alias:5\n"
                                     "again:5\n"
                                     "Ok([1, 2, 3])\n"
                                     "Ok(Err(inner))\n"));
}

TEST_CASE(vm_result_try_propagation_and_early_return) {
    const RunResult run = run_source(R"(
class Logger {
    Int calls = 0;

    Result<Int, String> check(Int n, String label) {
        calls = calls + 1;
        if (n < 0) {
            return Err("{label}:neg");
        }
        return Ok(n);
    }
}

Result<Int, String> addChecked(Int a, Int b, Logger log) {
    Int x = log.check(a, "a")?;
    Int y = log.check(b, "b")?;
    return Ok(x + y);
}

Result<Int, String> nestedExpr(Int a, Int b) {
    Int total = 10 + parse(a)? * 2 + parse(b)?;
    return Ok(total);
}

Result<Int, String> parse(Int n) {
    if (n == 0) {
        return Err("zero");
    }
    return Ok(n);
}

Result<Int, String> earlyErr() {
    Int value = Err("direct")?;
    return Ok(value + 1);
}

Result<Int, String> argumentOrder(Logger log) {
    return Ok(combine(log.check(1, "first")?, log.check(-1, "second")?));
}

Int combine(Int a, Int b) {
    return a + b;
}

Result<Int, String> okOnly() {
    return Ok(7);
}

Result<Int, String> convert(Result<Int, String> r) {
    Int x = r?;
    return Ok(x * 3);
}

Void main() {
    Logger log = Logger();
    println(addChecked(2, 3, log));
    println("calls={log.calls}");
    println(addChecked(-1, 3, log));
    println("calls={log.calls}");
    println(addChecked(2, 0, log));
    println("calls={log.calls}");

    println(nestedExpr(4, 5));
    println(nestedExpr(0, 5));
    println(nestedExpr(4, 0));
    println(earlyErr());
    println(argumentOrder(log));
    println("calls={log.calls}");
    println(convert(Ok(4)));
    println(convert(Err("not ok")));
    println(okOnly());
    println(convert(okOnly()));
}
)");
    if (!run.compiled && !run.runtime_error) {
        dump_diagnostics(run.diagnostics);
    }
    CHECK(run.compiled);
    CHECK(!run.runtime_error);
    CHECK_EQ(run.output, std::string("Ok(5)\n"
                                     "calls=2\n"
                                     "Err(a:neg)\n"
                                     "calls=3\n"
                                     "Ok(2)\n"
                                     "calls=5\n"
                                     "Ok(23)\n"
                                     "Err(zero)\n"
                                     "Err(zero)\n"
                                     "Err(direct)\n"
                                     "Err(second:neg)\n"
                                     "calls=7\n"
                                     "Ok(12)\n"
                                     "Err(not ok)\n"
                                     "Ok(7)\n"
                                     "Ok(21)\n"));
}


TEST_CASE(vm_result_error_covariance_valid) {
    const RunResult run = run_source(R"(
class Base(final Int code) {
}

class Sub(Int code, final String detail) extends Base(code) {
}

Result<Int, Sub> subResult() {
    return Err(Sub(7, "detail"));
}

Result<Int, Base> widenError() {
    Int value = subResult()?;
    return Ok(value);
}

String describe(Result<Int, Base> r) {
    return match (r) {
        Ok(v) => "ok:{v}",
        Err(e) if e is Sub => "sub:{e.code}",
        Err(e) => "base:{e.code}",
    };
}

Void main() {
    Result<Int, Base> result = widenError();
    println(describe(result));
    Result<Int, Base>? maybe = Ok(3);
    println(maybe != null);
    println(maybe!);
    println(describe(Ok(4)));
    Result<Int, Base> unwrapped = maybe!;
    println(describe(unwrapped));
}
)");
    if (!run.compiled && !run.runtime_error) {
        dump_diagnostics(run.diagnostics);
    }
    CHECK(run.compiled);
    CHECK(!run.runtime_error);
    CHECK_EQ(run.output, std::string("sub:7\n"
                                     "true\n"
                                     "Ok(3)\n"
                                     "ok:4\n"
                                     "ok:3\n"));
}

TEST_CASE(vm_result_guard_laziness_and_order) {
    const RunResult run = run_source(R"(
class Tracker {
    Int guardCalls = 0;
    Int valueCalls = 0;
    Bool allow = false;

    Bool ok() {
        guardCalls = guardCalls + 1;
        return allow;
    }

    String pick(String text) {
        valueCalls = valueCalls + 1;
        return text;
    }
}

String classify(Result<Int, String> r, Tracker t) {
    return match (r) {
        Ok(v) if t.ok() => t.pick("guarded:{v}"),
        Ok(v) => t.pick("ok:{v}"),
        Err(e) if t.ok() => t.pick("guarded-err:{e}"),
        Err(e) => t.pick("err:{e}"),
    };
}

Void main() {
    Tracker t = Tracker();
    println(classify(Ok(1), t));
    println("t={t.guardCalls}/{t.valueCalls}");
    println(classify(Err("x"), t));
    println("t={t.guardCalls}/{t.valueCalls}");
    t.allow = true;
    println(classify(Ok(2), t));
    println("t={t.guardCalls}/{t.valueCalls}");
    println(classify(Err("y"), t));
    println("t={t.guardCalls}/{t.valueCalls}");
}
)");
    if (!run.compiled && !run.runtime_error) {
        dump_diagnostics(run.diagnostics);
    }
    CHECK(run.compiled);
    CHECK(!run.runtime_error);
    CHECK_EQ(run.output, std::string("ok:1\n"
                                     "t=1/1\n"
                                     "err:x\n"
                                     "t=2/2\n"
                                     "guarded:2\n"
                                     "t=3/3\n"
                                     "guarded-err:y\n"
                                     "t=4/4\n"));
}

TEST_CASE(vm_result_gc_traces_payloads) {
    const std::string source = R"(
Result<String, String> make(Int i) {
    if (i % 2 == 0) {
        return Ok("value-{i}");
    }
    return Err("error-{i}");
}

Void main() {
    Int total = 0;
    for (Int i in 0..2000) {
        Result<String, String> r = make(i);
        String text = match (r) {
            Ok(v) => v,
            Err(e) => e,
        };
        total = total + len(text);
    }
    println("done:{total}");
}
)";
    SourceManager sources;
    const FileId file = sources.add("gc_result.vela", source);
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
    // Each of 2000 strings is "value-<i>" or "error-<i>" (same length for a
    // given digit count); compute the expected total in the same way.
    std::size_t expected = 0;
    for (int i = 0; i < 2000; ++i) {
        expected += std::string(i % 2 == 0 ? "value-" : "error-").size() +
                    std::to_string(i).size();
    }
    CHECK_EQ(output.str(), "done:" + std::to_string(expected) + "\n");
}

TEST_CASE(sema_result_reserved_names) {
    const DiagnosticBag bag = analyze_source(
        "class Result {\n"
        "}\n"
        "Int Ok() { return 1; }\n"
        "Int Err() { return 2; }\n"
        "Void main() {\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T009"), 3U);
}

TEST_CASE(vm_result_try_in_control_flow_and_guards) {
    const RunResult run = run_source(R"(
Result<Int, String> parse(Int n) {
    if (n == 0) {
        return Err("zero");
    }
    return Ok(n);
}

Result<Int, String> classify(Int n) {
    if (parse(n)? > 10) {
        return Ok(1);
    }
    return Ok(2);
}

Result<Int, String> guardUse(Int n) {
    Result<Int, String> r = Ok(n);
    return match (r) {
        Ok(v) if parse(v)? > 10 => Ok(100),
        Ok(v) => Ok(v),
        Err(e) => Err(e),
    };
}

Void main() {
    println(classify(20));
    println(classify(5));
    println(classify(0));
    println(guardUse(20));
    println(guardUse(5));
    println(guardUse(0));
}
)");
    if (!run.compiled && !run.runtime_error) {
        dump_diagnostics(run.diagnostics);
    }
    CHECK(run.compiled);
    CHECK(!run.runtime_error);
    CHECK_EQ(run.output, std::string("Ok(1)\n"
                                     "Ok(2)\n"
                                     "Err(zero)\n"
                                     "Ok(100)\n"
                                     "Ok(5)\n"
                                     "Err(zero)\n"));
}

TEST_CASE(format_codec_round_trips_result) {
    const std::string source = R"(
Result<Int, String> parse(Int n) {
    if (n == 0) {
        return Err("zero");
    }
    return Ok(n * 2);
}

Result<Int, String> work(Int a, Int b) {
    Int x = parse(a)?;
    Int y = parse(b)?;
    return Ok(x + y);
}

Void main() {
    Result<Int, String> first = work(3, 4);
    println(first);
    println(work(2, 0));
    println(match (first) {
        Ok(v) if v > 10 => "big:{v}",
        Ok(v) => "ok:{v}",
        Err(e) => "err:{e}",
    });
}
)";
    SourceManager sources;
    const FileId file = sources.add("result.vela", source);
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
    artifact.sources.push_back(SourceSnapshot{"result.vela", sources.get(file).text});
    std::string encoded;
    std::string error;
    CHECK(encode_artifact(artifact, encoded, error));
    CHECK_EQ(static_cast<unsigned char>(encoded[4]), 4);
    std::optional<CompiledArtifact> decoded = decode_artifact(encoded, error);
    CHECK(decoded.has_value());
    if (!decoded) {
        return;
    }
    std::ostringstream output;
    Vm vm(decoded->program, output);
    auto run = vm.run();
    CHECK(run.has_value());
    CHECK_EQ(output.str(), std::string("Ok(14)\nErr(zero)\nbig:14\n"));
}

TEST_CASE(vm_result_across_packages) {
    const RunResult result = run_units(
        {
            {"base.vela",
             "package p.base;\n"
             "public Result<Int, String> parse(Int n) {\n"
             "    if (n < 0) {\n"
             "        return Err(\"negative\");\n"
             "    }\n"
             "    return Ok(n + 1);\n"
             "}\n"
             "public Result<Int, String> twice(Int n) {\n"
             "    Int x = parse(n)?;\n"
             "    return Ok(x * 2);\n"
             "}\n"},
            {"main.vela",
             "package p.main;\n"
             "import p.base.parse;\n"
             "import p.base.twice;\n"
             "String show(Result<Int, String> r) {\n"
             "    return match (r) {\n"
             "        Ok(v) if v > 10 => \"big:{v}\",\n"
             "        Ok(v) => \"ok:{v}\",\n"
             "        Err(e) => \"err:{e}\",\n"
             "    };\n"
             "}\n"
             "Void main() {\n"
             "    println(show(parse(5)));\n"
             "    println(show(parse(-1)));\n"
             "    println(show(twice(5)));\n"
             "    println(show(twice(-2)));\n"
             "}\n"},
        },
        1);
    if (!result.compiled && !result.runtime_error) {
        dump_diagnostics(result.diagnostics);
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output, std::string("ok:6\n"
                                        "err:negative\n"
                                        "big:12\n"
                                        "err:negative\n"));
}

TEST_CASE(vm_rejects_malformed_result_bytecode) {
    const auto run_program = [](const std::vector<Instruction>& code,
                                const std::vector<ConstantValue>& constants) {
        BytecodeProgram program;
        program.main_index = 0;
        FunctionBytecode fn;
        fn.name = "main";
        fn.arity = 0;
        fn.local_count = 0;
        fn.code = code;
        fn.constants = constants;
        program.functions.push_back(fn);
        std::ostringstream out;
        Vm vm(program, out);
        return vm.run();
    };
    const auto result_ret = []() {
        Instruction ret;
        ret.op = OpCode::Return;
        return ret;
    };
    {
        Instruction make;
        make.op = OpCode::MakeResult;
        make.a = 0;
        auto result = run_program({make, result_ret()}, {});
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("stack underflow in MakeResult") != std::string::npos);
    }
    {
        Instruction push;
        push.op = OpCode::Constant;
        push.a = 0;
        Instruction make;
        make.op = OpCode::MakeResult;
        make.a = 2;
        auto result = run_program({push, make, result_ret()}, {std::int64_t{1}});
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("invalid MakeResult tag") != std::string::npos);
    }
    {
        Instruction is_ok;
        is_ok.op = OpCode::ResultIsOk;
        auto result = run_program({is_ok, result_ret()}, {});
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("stack underflow in ResultIsOk") != std::string::npos);
    }
    {
        Instruction push;
        push.op = OpCode::Constant;
        push.a = 0;
        Instruction is_ok;
        is_ok.op = OpCode::ResultIsOk;
        auto result = run_program({push, is_ok, result_ret()}, {std::int64_t{1}});
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("ResultIsOk on a non-Result value") != std::string::npos);
    }
    {
        Instruction payload;
        payload.op = OpCode::ResultPayload;
        auto result = run_program({payload, result_ret()}, {});
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("stack underflow in ResultPayload") != std::string::npos);
    }
    {
        Instruction push;
        push.op = OpCode::Constant;
        push.a = 0;
        Instruction payload;
        payload.op = OpCode::ResultPayload;
        auto result = run_program({push, payload, result_ret()}, {std::string("x")});
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("ResultPayload on a non-Result value") != std::string::npos);
    }
}
