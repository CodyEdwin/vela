#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "ir/bytecode.hpp"
#include "vm/vm.hpp"

#include <sstream>
#include <string>
#include <vector>

using namespace vela;
using namespace vela_test;

namespace {

RunResult run_ok(const std::string& source) {
    RunResult result = run_source(source);
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    if (!result.diagnostics.empty() && !result.compiled) {
        for (const Diagnostic& diagnostic : result.diagnostics) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    return result;
}

} // namespace

TEST_CASE(vm_hello_world) {
    const RunResult result = run_ok("fun main() {\n    println(\"Hello, Vela!\")\n}\n");
    CHECK_EQ(result.output, std::string("Hello, Vela!\n"));
}

TEST_CASE(vm_arithmetic_and_precedence) {
    const RunResult result = run_ok(
        "fun main() {\n"
        "    println(1 + 2 * 3)\n"
        "    println((1 + 2) * 3)\n"
        "    println(-5 % 3)\n"
        "    println(10 / 3)\n"
        "    println(10 % 3)\n"
        "    println(-(2 + 3))\n"
        "}\n");
    CHECK_EQ(result.output, std::string("7\n9\n-2\n3\n1\n-5\n"));
}

TEST_CASE(vm_integer_overflow_wraps) {
    const RunResult result = run_ok(
        "fun main() {\n"
        "    var max = 9223372036854775807\n"
        "    max = max + 1\n"
        "    println(max)\n"
        "    val min = -9223372036854775807 - 1\n"
        "    println(min / -1)\n"
        "    println(min % -1)\n"
        "    println(-min)\n"
        "}\n");
    CHECK_EQ(result.output, std::string("-9223372036854775808\n-9223372036854775808\n0\n-9223372036854775808\n"));
}

TEST_CASE(vm_division_by_zero_is_a_runtime_error) {
    const RunResult result = run_source(
        "fun main() {\n"
        "    println(\"before\")\n"
        "    val zero = 0\n"
        "    println(10 / zero)\n"
        "    println(\"after\")\n"
        "}\n");
    CHECK(result.compiled);
    CHECK(result.runtime_error);
    CHECK_EQ(result.error_code, std::string("R001"));
    CHECK_EQ(result.error_message, std::string("division by zero"));
    CHECK_EQ(result.output, std::string("before\n"));
    CHECK(result.trace_functions == std::vector<std::string>{"main"});
}

TEST_CASE(vm_remainder_by_zero_is_a_runtime_error) {
    const RunResult result = run_source(
        "fun main() {\n"
        "    println(10 % 0)\n"
        "}\n");
    CHECK(result.compiled);
    CHECK(result.runtime_error);
    CHECK_EQ(result.error_code, std::string("R002"));
    CHECK_EQ(result.error_message, std::string("remainder by zero"));
    CHECK(result.output.empty());
}

TEST_CASE(vm_recursive_stack_trace) {
    const RunResult result = run_source(
        "fun boom(n: Int) -> Int {\n"
        "    if (n == 0) {\n"
        "        return 1 / 0\n"
        "    }\n"
        "    return boom(n - 1)\n"
        "}\n"
        "fun main() {\n"
        "    println(boom(3))\n"
        "}\n");
    CHECK(result.compiled);
    CHECK(result.runtime_error);
    CHECK_EQ(result.error_code, std::string("R001"));
    CHECK(result.output.empty());
    const std::vector<std::string> expected = {"boom", "boom", "boom", "boom", "main"};
    CHECK(result.trace_functions == expected);
}

TEST_CASE(vm_fibonacci_recursion) {
    const RunResult result = run_ok(
        "fun fib(n: Int) -> Int {\n"
        "    if (n < 2) {\n"
        "        return n\n"
        "    }\n"
        "    return fib(n - 1) + fib(n - 2)\n"
        "}\n"
        "fun main() {\n"
        "    println(fib(0))\n"
        "    println(fib(1))\n"
        "    println(fib(2))\n"
        "    println(fib(5))\n"
        "    println(fib(10))\n"
        "}\n");
    CHECK_EQ(result.output, std::string("0\n1\n1\n5\n55\n"));
}

TEST_CASE(vm_control_flow) {
    const RunResult result = run_ok(
        "fun classify(n: Int) -> String {\n"
        "    if (n < 0) {\n"
        "        return \"negative\"\n"
        "    } else if (n == 0) {\n"
        "        return \"zero\"\n"
        "    } else {\n"
        "        return \"positive\"\n"
        "    }\n"
        "}\n"
        "fun sum_to(limit: Int) -> Int {\n"
        "    var total = 0\n"
        "    var i = 1\n"
        "    while (i <= limit) {\n"
        "        total = total + i\n"
        "        i = i + 1\n"
        "    }\n"
        "    return total\n"
        "}\n"
        "fun sign(n: Int) -> Int {\n"
        "    if (n < 0) {\n"
        "        return -1\n"
        "    }\n"
        "    if (n == 0) {\n"
        "        return 0\n"
        "    }\n"
        "    return 1\n"
        "}\n"
        "fun main() {\n"
        "    println(classify(-7))\n"
        "    println(classify(0))\n"
        "    println(classify(42))\n"
        "    println(sum_to(10))\n"
        "    println(sign(-3))\n"
        "    println(sign(0))\n"
        "    println(sign(9))\n"
        "}\n");
    CHECK_EQ(result.output, std::string("negative\nzero\npositive\n55\n-1\n0\n1\n"));
}

TEST_CASE(vm_short_circuit_skips_side_effects) {
    const RunResult result = run_ok(
        "fun boom() -> Bool {\n"
        "    return 1 / 0 == 0\n"
        "}\n"
        "fun main() {\n"
        "    println(false && boom())\n"
        "    println(true || boom())\n"
        "    println(true && !false)\n"
        "    println(false || true)\n"
        "}\n");
    CHECK_EQ(result.output, std::string("false\ntrue\ntrue\ntrue\n"));
}

TEST_CASE(vm_strings_and_printing) {
    const RunResult result = run_ok(
        "fun main() {\n"
        "    val a = \"Ve\" + \"la\"\n"
        "    println(a)\n"
        "    println(a == \"Vela\")\n"
        "    println(a != \"Java\")\n"
        "    print(\"a\")\n"
        "    print(\"b\")\n"
        "    println()\n"
        "    println(\"line\\nbreak\\ttab \\\"quoted\\\" \\\\ slash\")\n"
        "}\n");
    CHECK_EQ(result.output,
             std::string("Vela\ntrue\ntrue\nab\nline\nbreak\ttab \"quoted\" \\ slash\n"));
}

TEST_CASE(vm_functions_and_argument_order) {
    const RunResult result = run_ok(
        "fun sub(a: Int, b: Int) -> Int {\n"
        "    return a - b\n"
        "}\n"
        "fun join3(a: String, b: String, c: String) -> String {\n"
        "    return a + b + c\n"
        "}\n"
        "fun greet(who: String) {\n"
        "    println(\"hi \" + who)\n"
        "}\n"
        "fun main() {\n"
        "    println(sub(10, 4))\n"
        "    println(sub(sub(10, 3), 2))\n"
        "    println(join3(\"a\", \"b\", \"c\"))\n"
        "    greet(\"Vela\")\n"
        "}\n");
    CHECK_EQ(result.output, std::string("6\n5\nabc\nhi Vela\n"));
}

TEST_CASE(vm_void_return_from_inside_if) {
    const RunResult result = run_ok(
        "fun early(flag: Bool) {\n"
        "    if (flag) {\n"
        "        println(\"yes\")\n"
        "        return\n"
        "    }\n"
        "    println(\"no\")\n"
        "}\n"
        "fun main() {\n"
        "    early(true)\n"
        "    early(false)\n"
        "}\n");
    CHECK_EQ(result.output, std::string("yes\nno\n"));
}

TEST_CASE(vm_block_shadowing_and_slots) {
    const RunResult result = run_ok(
        "fun main() {\n"
        "    val x = 1\n"
        "    {\n"
        "        val x = 2\n"
        "        {\n"
        "            val x = 3\n"
        "            println(x)\n"
        "        }\n"
        "        println(x)\n"
        "    }\n"
        "    println(x)\n"
        "    var y = 10\n"
        "    {\n"
        "        val y = y + 1\n"
        "        println(y)\n"
        "    }\n"
        "    println(y)\n"
        "}\n");
    CHECK_EQ(result.output, std::string("3\n2\n1\n11\n10\n"));
}

TEST_CASE(vm_deep_recursion_uses_frame_stack) {
    const RunResult result = run_ok(
        "fun countdown(n: Int) -> Int {\n"
        "    if (n == 0) {\n"
        "        return 0\n"
        "    }\n"
        "    return 1 + countdown(n - 1)\n"
        "}\n"
        "fun main() {\n"
        "    println(countdown(1000))\n"
        "}\n");
    CHECK_EQ(result.output, std::string("1000\n"));
}

TEST_CASE(vm_rejects_malformed_bytecode) {
    {
        BytecodeProgram program;
        program.main_index = -1;
        std::ostringstream out;
        Vm vm(program, out);
        auto result = vm.run();
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R091"));
    }
    {
        BytecodeProgram program;
        program.main_index = 0;
        FunctionBytecode fn;
        fn.name = "main";
        fn.arity = 0;
        fn.local_count = 0;
        Instruction bad;
        bad.op = OpCode::Constant;
        bad.a = 7;
        fn.code.push_back(bad);
        Instruction ret;
        ret.op = OpCode::Return;
        fn.code.push_back(ret);
        program.functions.push_back(fn);

        std::ostringstream out;
        Vm vm(program, out);
        auto result = vm.run();
        CHECK(!result);
        CHECK_EQ(result.error().code, std::string("R090"));
        CHECK(result.error().message.find("constant index out of range") != std::string::npos);
    }
    {
        BytecodeProgram program;
        program.main_index = 0;
        FunctionBytecode fn;
        fn.name = "main";
        fn.arity = 0;
        fn.local_count = 0;
        Instruction add;
        add.op = OpCode::Add;
        fn.code.push_back(add);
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
}

TEST_CASE(vm_string_interpolation) {
    const RunResult result = run_ok(
        "fun add(a: Int, b: Int) -> Int {\n"
        "    return a + b\n"
        "}\n"
        "fun main() {\n"
        "    val name = \"Vela\"\n"
        "    val x = 1 + 2\n"
        "    val flag = true\n"
        "    println(\"Hello, {name}! x={x}, sum={add(4, 5)}, flag={flag}\")\n"
        "    println(\"nested: {\"inner {1 + 2}\"}\")\n"
        "    println(\"{{literal braces}} and {toString(42)} and {toString(flag)}\")\n"
        "    println(\"{x}{x}{x}\")\n"
        "}\n");
    CHECK_EQ(result.output,
             std::string("Hello, Vela! x=3, sum=9, flag=true\n"
                         "nested: inner 3\n"
                         "{literal braces} and 42 and true\n"
                         "333\n"));
}

TEST_CASE(vm_compile_error_prevents_execution) {
    const RunResult result = run_source("fun main() {\n    println(1 + true)\n}\n");
    CHECK(!result.compiled);
    CHECK(!result.runtime_error);
    CHECK(result.output.empty());
    CHECK_EQ(count_code(result.diagnostics, "T005"), 1U);
}
