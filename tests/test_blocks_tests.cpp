#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "format/bytecode_codec.hpp"
#include "front/ast.hpp"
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

struct TestRun {
    bool passed = false;
    std::string output;
    std::string error_code;
    std::string error_message;
};

TestRun run_test_function(const BytecodeProgram& program, int function_index) {
    TestRun run_result;
    BytecodeProgram single = program;
    single.main_index = function_index;
    std::ostringstream output;
    Vm vm(single, output);
    auto result = vm.run();
    run_result.output = output.str();
    if (!result) {
        run_result.error_code = result.error().code;
        run_result.error_message = result.error().message;
    } else {
        run_result.passed = true;
    }
    return run_result;
}

} // namespace

TEST_CASE(parser_test_blocks_basic) {
    const Parsed parsed = parse_source(
        "Int add(Int a, Int b) { return a + b; }\n"
        "test \"addition works\" {\n"
        "    assert(add(1, 2) == 3);\n"
        "}\n"
        "test \"closure in test\" {\n"
        "    Int base = 10;\n"
        "    Func<Int, Int> f = (Int x) { return x + base; };\n"
        "    assert(f(5) == 15);\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    if (!parsed.diagnostics.empty()) {
        dump_diagnostics(parsed.diagnostics);
    }
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.tests.size(), 2U);
    CHECK_EQ(parsed.program.tests[0].name, std::string("addition works"));
    CHECK(parsed.program.tests[0].body != nullptr);
    CHECK_EQ(parsed.program.tests[0].body->statements.size(), 1U);
    CHECK_EQ(parsed.program.tests[0].body->statements[0]->kind, StmtKind::Expr);
    CHECK_EQ(parsed.program.tests[1].name, std::string("closure in test"));
    CHECK_EQ(parsed.program.tests[1].body->statements.size(), 3U);
}

TEST_CASE(parser_test_is_contextual_identifier) {
    const Parsed parsed = parse_source(
        "Int test(Int x) { return x + 1; }\n"
        "Void main() {\n"
        "    Int test = test(1);\n"
        "    println(test);\n"
        "}\n");
    if (!parsed.diagnostics.empty()) {
        dump_diagnostics(parsed.diagnostics);
    }
    CHECK(parsed.diagnostics.empty());
    CHECK_EQ(parsed.program.functions.size(), 2U);
    CHECK_EQ(parsed.program.functions[0].name, std::string("test"));
    CHECK(parsed.program.tests.empty());
}

TEST_CASE(parser_test_block_missing_name) {
    const Parsed parsed = parse_source(
        "test {\n"
        "    assert(true);\n"
        "}\n");
    CHECK(has_diagnostic(parsed.diagnostics, "P001"));
    CHECK(any_message_contains(parsed.diagnostics,
                               "expected a test name string literal after 'test'"));
}

TEST_CASE(parser_test_block_interpolated_name) {
    const Parsed parsed = parse_source(
        "test \"name {1 + 2}\" {\n"
        "    assert(true);\n"
        "}\n");
    CHECK(has_diagnostic(parsed.diagnostics, "P002"));
    CHECK(any_message_contains(parsed.diagnostics,
                               "test name must be a simple string literal without interpolation"));
}

TEST_CASE(parser_test_block_empty_name) {
    const Parsed parsed = parse_source(
        "test \"\" {\n"
        "    assert(true);\n"
        "}\n");
    CHECK(has_diagnostic(parsed.diagnostics, "P001"));
    CHECK(any_message_contains(parsed.diagnostics, "test name cannot be empty"));
}

TEST_CASE(parser_test_block_public_rejected) {
    const Parsed parsed = parse_source(
        "public test \"visible\" {\n"
        "    assert(true);\n"
        "}\n");
    CHECK(has_diagnostic(parsed.diagnostics, "P001"));
    CHECK(any_message_contains(parsed.diagnostics, "test blocks cannot be marked public"));
}

TEST_CASE(parser_test_block_missing_body) {
    const Parsed parsed = parse_source(
        "test \"no body\";\n");
    CHECK(has_diagnostic(parsed.diagnostics, "P001"));
    CHECK(parsed.diagnostics.has_errors());
}

TEST_CASE(sema_test_blocks_valid_scope_and_features) {
    const DiagnosticBag bag = analyze_source(
        "class Counter(final Int start) {\n"
        "    Int value = start;\n"
        "    Int bump(Int delta) { value = value + delta; return value; }\n"
        "}\n"
        "test \"first\" {\n"
        "    Int x = 1;\n"
        "    if (x < 2) { return; }\n"
        "    assert(false);\n"
        "}\n"
        "test \"second reuses local names\" {\n"
        "    Int x = 2;\n"
        "    Func<Int, Int> f = (Int v) { return v * x; };\n"
        "    assert(f(3) == 6);\n"
        "}\n"
        "test \"classes and results\" {\n"
        "    Counter c = Counter(5);\n"
        "    assert(c.bump(2) == 7);\n"
        "    Result<Int, String> r = Ok(3);\n"
        "    Int v = match (r) { Ok(n) => n, Err(e) => 0 };\n"
        "    assert(v == 3);\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    if (!bag.empty()) {
        dump_diagnostics(bag);
    }
    CHECK(bag.empty());
}

TEST_CASE(sema_duplicate_test_names) {
    const DiagnosticBag bag = analyze_source(
        "test \"same\" { assert(true); }\n"
        "test \"same\" { assert(true); }\n"
        "test \"same\" { assert(true); }\n"
        "Void main() {\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T009"), 2U);
    CHECK(any_message_contains(bag, "duplicate test 'same'"));
}

TEST_CASE(sema_test_body_diagnostics) {
    const DiagnosticBag bag = analyze_source(
        "test \"bad types\" {\n"
        "    Int x = true;\n"
        "}\n"
        "test \"bad control\" {\n"
        "    break;\n"
        "    this.foo();\n"
        "}\n"
        "test \"bad return\" {\n"
        "    return 1;\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK(has_diagnostic(bag, "T001"));
    CHECK(has_diagnostic(bag, "T020"));
    CHECK(has_diagnostic(bag, "T021"));
    CHECK(has_diagnostic(bag, "T008"));
}

TEST_CASE(sema_test_only_file_without_main) {
    const std::string source =
        "test \"only\" { assert(1 + 1 == 2); }\n";
    {
        const DiagnosticBag bag = analyze_source(source, false);
        if (!bag.empty()) {
            dump_diagnostics(bag);
        }
        CHECK(bag.empty());
    }
    {
        const DiagnosticBag bag = analyze_source(source, true);
        CHECK(has_diagnostic(bag, "T010"));
    }
}

TEST_CASE(bytecode_test_metadata_and_execution) {
    const std::string source = R"(
Int add(Int a, Int b) { return a + b; }

test "passes" {
    Int base = 4;
    Func<Int, Int> plus = (Int x) { return x + base; };
    assert(plus(add(1, 1)) == 6);
}

test "fails" {
    println("before failure");
    assert(1 == 2);
}

test "also passes" {
    assert(true);
}
)";
    SourceManager sources;
    const FileId file = sources.add("tests.vela", source);
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, false);
    if (!compiled.ok()) {
        dump_diagnostics(bag);
    }
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }
    const BytecodeProgram& bytecode = *compiled.bytecode;
    CHECK_EQ(bytecode.main_index, -1);
    CHECK_EQ(bytecode.tests.size(), 3U);
    CHECK_EQ(bytecode.tests[0].name, std::string("passes"));
    CHECK_EQ(bytecode.tests[1].name, std::string("fails"));
    CHECK_EQ(bytecode.tests[2].name, std::string("also passes"));
    for (const TestInfo& test : bytecode.tests) {
        CHECK(test.function_index >= 0);
        CHECK(static_cast<std::size_t>(test.function_index) < bytecode.functions.size());
        CHECK_EQ(bytecode.functions[static_cast<std::size_t>(test.function_index)].arity, 0);
        CHECK_EQ(bytecode.functions[static_cast<std::size_t>(test.function_index)].name,
                 std::string("<test:") + test.name + ">");
    }
    const TestRun first = run_test_function(bytecode, bytecode.tests[0].function_index);
    CHECK(first.passed);
    CHECK(first.output.empty());
    const TestRun second = run_test_function(bytecode, bytecode.tests[1].function_index);
    CHECK(!second.passed);
    CHECK_EQ(second.error_code, std::string("R005"));
    CHECK_EQ(second.output, std::string("before failure\n"));
    const TestRun third = run_test_function(bytecode, bytecode.tests[2].function_index);
    CHECK(third.passed);
}

TEST_CASE(vm_test_runs_only_test_function_not_main) {
    const std::string source = R"(
Void main() {
    println("main must not run");
}

test "runs alone" {
    println("inside test");
    assert(true);
}
)";
    SourceManager sources;
    const FileId file = sources.add("isolated.vela", source);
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
    CHECK(bytecode.main_index >= 0);
    const TestRun run = run_test_function(bytecode, bytecode.tests[0].function_index);
    CHECK(run.passed);
    CHECK_EQ(run.output, std::string("inside test\n"));
}

TEST_CASE(vm_test_blocks_cross_package_resolution) {
    const std::string source = R"(
package p.main;

import p.base.Tool;
import p.base.helper;

test "imported declarations work" {
    assert(helper(4) == 9);
    Tool tool = Tool();
    assert(tool.twice(5) == 10);
}
)";
    SourceManager sources;
    const FileId base_file = sources.add("base.vela",
        "package p.base;\n"
        "public Int helper(Int x) { return x + 5; }\n"
        "public class Tool {\n"
        "    Int twice(Int x) { return x * 2; }\n"
        "}\n");
    const FileId main_file = sources.add("main.vela", source);
    DiagnosticBag bag;
    std::vector<CompilationUnit> units;
    for (const auto& [file, text] : std::vector<std::pair<FileId, std::string>>{
             {base_file, sources.get(base_file).text},
             {main_file, sources.get(main_file).text}}) {
        Lexer lexer(file, text, bag);
        std::vector<Token> tokens = lexer.tokenize();
        Parser parser(tokens, bag);
        Program program = parser.parse_program();
        units.push_back(CompilationUnit{file, std::move(program)});
    }
    CHECK(!bag.has_errors());
    CompiledProgram compiled = compile_units(sources, units, 1, bag, false);
    if (!compiled.ok()) {
        dump_diagnostics(bag);
    }
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }
    const BytecodeProgram& bytecode = *compiled.bytecode;
    CHECK_EQ(bytecode.tests.size(), 1U);
    CHECK_EQ(bytecode.tests[0].name, std::string("imported declarations work"));
    const TestRun run = run_test_function(bytecode, bytecode.tests[0].function_index);
    CHECK(run.passed);
}

TEST_CASE(sema_duplicate_tests_across_units) {
    SourceManager sources;
    const FileId first = sources.add("a.vela",
        "package p.a;\n"
        "test \"dup\" { assert(true); }\n");
    const FileId second = sources.add("b.vela",
        "package p.b;\n"
        "test \"dup\" { assert(true); }\n");
    DiagnosticBag bag;
    std::vector<CompilationUnit> units;
    for (const auto& [file, text] : std::vector<std::pair<FileId, std::string>>{
             {first, sources.get(first).text}, {second, sources.get(second).text}}) {
        Lexer lexer(file, text, bag);
        std::vector<Token> tokens = lexer.tokenize();
        Parser parser(tokens, bag);
        Program program = parser.parse_program();
        units.push_back(CompilationUnit{file, std::move(program)});
    }
    CompiledProgram compiled = compile_units(sources, units, 0, bag, false);
    CHECK(!compiled.ok());
    CHECK_EQ(count_code(bag, "T009"), 1U);
    CHECK(any_message_contains(bag, "duplicate test 'dup'"));
}

TEST_CASE(bytecode_test_function_ordering_with_lambdas) {
    const std::string source = R"(
test "first with lambda" {
    Func<Int> f = () { return 5; };
    assert(f() == 5);
}

test "second no lambda" {
    assert(true);
}

test "third with lambda" {
    Int x = 3;
    Func<Int, Int> f = (Int y) { return x + y; };
    assert(f(4) == 7);
}
)";
    SourceManager sources;
    const FileId file = sources.add("order.vela", source);
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, false);
    if (!compiled.ok()) {
        dump_diagnostics(bag);
    }
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }
    const BytecodeProgram& bytecode = *compiled.bytecode;
    CHECK_EQ(bytecode.tests.size(), 3U);
    // Lambda functions are appended before synthetic test functions; all test
    // metadata points at the synthetic test functions.
    for (const TestInfo& test : bytecode.tests) {
        const FunctionBytecode& fn =
            bytecode.functions[static_cast<std::size_t>(test.function_index)];
        CHECK_EQ(fn.name, std::string("<test:") + test.name + ">");
        CHECK_EQ(fn.capture_count, 0);
    }
    for (const TestInfo& test : bytecode.tests) {
        const TestRun run = run_test_function(bytecode, test.function_index);
        CHECK(run.passed);
    }
}

TEST_CASE(format_codec_round_trips_test_blocks) {
    const std::string source = R"(
test "capture and pass" {
    Int base = 7;
    Func<Int, Int> f = (Int x) { return x + base; };
    assert(f(5) == 12);
}

test "also pass" {
    assert(true);
}
)";
    SourceManager sources;
    const FileId file = sources.add("tests.vela", source);
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, false);
    if (!compiled.ok()) {
        dump_diagnostics(bag);
    }
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }
    CompiledArtifact artifact;
    artifact.program = *compiled.bytecode;
    artifact.sources.push_back(SourceSnapshot{"tests.vela", sources.get(file).text});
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
    CHECK_EQ(decoded->program.tests.size(), 2U);
    CHECK_EQ(decoded->program.tests[0].name, std::string("capture and pass"));
    CHECK_EQ(decoded->program.tests[1].name, std::string("also pass"));
    for (const TestInfo& test : decoded->program.tests) {
        const TestRun run = run_test_function(decoded->program, test.function_index);
        CHECK(run.passed);
    }
}

TEST_CASE(format_codec_rejects_invalid_test_function_index) {
    CompiledArtifact artifact;
    FunctionBytecode main_fn;
    main_fn.name = "main";
    main_fn.arity = 0;
    main_fn.local_count = 0;
    Instruction ret;
    ret.op = OpCode::Return;
    main_fn.code.push_back(ret);
    artifact.program.functions.push_back(main_fn);
    artifact.program.main_index = 0;
    artifact.program.tests.push_back(TestInfo{"broken", 99});
    std::string encoded;
    std::string error;
    CHECK(encode_artifact(artifact, encoded, error));
    std::optional<CompiledArtifact> decoded = decode_artifact(encoded, error);
    CHECK(!decoded.has_value());
    CHECK(error.find("test function index out of range") != std::string::npos);
}

TEST_CASE(bytecode_test_blocks_lambda_inside_capture_codec_execution) {
    const std::string source = R"(
test "nested closure in test" {
    Int total = 0;
    for (Int i in 0..3) {
        Func<Int, Int> f = (Int x) { return x + i; };
        total = total + f(10);
    }
    assert(total == 33);
}
)";
    SourceManager sources;
    const FileId file = sources.add("nested.vela", source);
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, false);
    if (!compiled.ok()) {
        dump_diagnostics(bag);
    }
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }
    CompiledArtifact artifact;
    artifact.program = *compiled.bytecode;
    artifact.sources.push_back(SourceSnapshot{"nested.vela", sources.get(file).text});
    std::string encoded;
    std::string error;
    CHECK(encode_artifact(artifact, encoded, error));
    std::optional<CompiledArtifact> decoded = decode_artifact(encoded, error);
    CHECK(decoded.has_value());
    if (!decoded) {
        return;
    }
    CHECK_EQ(decoded->program.tests.size(), 1U);
    const TestRun run =
        run_test_function(decoded->program, decoded->program.tests[0].function_index);
    CHECK(run.passed);
}
