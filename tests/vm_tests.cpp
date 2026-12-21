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

TEST_CASE(vm_lists_indexing_push_and_len) {
    const RunResult result = run_ok(
        "fun main() {\n"
        "    val xs: List<Int> = []\n"
        "    push(xs, 10)\n"
        "    push(xs, 20)\n"
        "    push(xs, 30)\n"
        "    println(xs)\n"
        "    println(len(xs))\n"
        "    println(xs[0])\n"
        "    println(xs[2])\n"
        "    xs[1] = 99\n"
        "    println(xs)\n"
        "    println(xs[1] + 1)\n"
        "    println(len(\"hello\"))\n"
        "    println(toString(xs))\n"
        "    println(\"list={xs}\")\n"
        "}\n");
    CHECK_EQ(result.output,
             std::string("[10, 20, 30]\n"
                         "3\n"
                         "10\n"
                         "30\n"
                         "[10, 99, 30]\n"
                         "100\n"
                         "5\n"
                         "[10, 99, 30]\n"
                         "list=[10, 99, 30]\n"));
}

TEST_CASE(vm_nested_lists_and_matrix_assignment) {
    const RunResult result = run_ok(
        "fun make_row(count: Int, factor: Int) -> List<Int> {\n"
        "    val row: List<Int> = []\n"
        "    for (i in 0..count) {\n"
        "        push(row, factor * i)\n"
        "    }\n"
        "    return row\n"
        "}\n"
        "fun main() {\n"
        "    val matrix: List<List<Int>> = [make_row(3, 2), make_row(3, 5), []]\n"
        "    push(matrix[2], 7)\n"
        "    matrix[0][1] = 100\n"
        "    println(matrix)\n"
        "    println(matrix[1][2])\n"
        "    for (row in matrix) {\n"
        "        println(len(row))\n"
        "    }\n"
        "}\n");
    CHECK_EQ(result.output,
             std::string("[[0, 100, 4], [0, 5, 10], [7]]\n10\n3\n3\n1\n"));
}

TEST_CASE(vm_for_range_and_list_loops) {
    const RunResult result = run_ok(
        "fun main() {\n"
        "    var total = 0\n"
        "    for (i in 1..6) {\n"
        "        total = total + i\n"
        "    }\n"
        "    println(total)\n"
        "    for (i in 5..5) {\n"
        "        println(\"never\")\n"
        "    }\n"
        "    for (i in 5..1) {\n"
        "        println(\"never\")\n"
        "    }\n"
        "    for (i in -2..2) {\n"
        "        print(toString(i) + \" \")\n"
        "    }\n"
        "    println()\n"
        "    for (word in [\"a\", \"b\", \"c\"]) {\n"
        "        print(word)\n"
        "    }\n"
        "    println()\n"
        "    for (i in 0..3) {\n"
        "        for (j in 0..2) {\n"
        "            print(toString(i) + toString(j) + \" \")\n"
        "        }\n"
        "    }\n"
        "    println()\n"
        "}\n");
    CHECK_EQ(result.output,
             std::string("15\n-2 -1 0 1 \nabc\n00 01 10 11 20 21 \n"));
}

TEST_CASE(vm_loop_bounds_and_iterable_evaluated_once) {
    const RunResult result = run_ok(
        "fun start() -> Int {\n"
        "    println(\"start\")\n"
        "    return 1\n"
        "}\n"
        "fun bound() -> Int {\n"
        "    println(\"bound\")\n"
        "    return 3\n"
        "}\n"
        "fun items() -> List<Int> {\n"
        "    println(\"items\")\n"
        "    return [7, 8]\n"
        "}\n"
        "fun main() {\n"
        "    for (i in start()..bound()) {\n"
        "        println(i)\n"
        "    }\n"
        "    for (x in items()) {\n"
        "        println(x)\n"
        "    }\n"
        "}\n");
    CHECK_EQ(result.output, std::string("start\nbound\n1\n2\nitems\n7\n8\n"));
}

TEST_CASE(vm_list_iteration_sees_appended_items) {
    const RunResult result = run_ok(
        "fun main() {\n"
        "    val xs = [1, 2]\n"
        "    for (x in xs) {\n"
        "        println(x)\n"
        "        if (x < 3) {\n"
        "            push(xs, 3)\n"
        "        }\n"
        "    }\n"
        "    println(len(xs))\n"
        "}\n");
    CHECK_EQ(result.output, std::string("1\n2\n3\n3\n4\n"));
}

TEST_CASE(vm_break_and_continue) {
    const RunResult result = run_ok(
        "fun main() {\n"
        "    var i = 0\n"
        "    var sum = 0\n"
        "    while (i < 10) {\n"
        "        i = i + 1\n"
        "        if (i % 2 == 0) {\n"
        "            continue\n"
        "        }\n"
        "        if (i > 7) {\n"
        "            break\n"
        "        }\n"
        "        sum = sum + i\n"
        "    }\n"
        "    println(sum)\n"
        "    for (j in 0..10) {\n"
        "        if (j == 3) {\n"
        "            break\n"
        "        }\n"
        "        if (j == 1) {\n"
        "            continue\n"
        "        }\n"
        "        print(\"{j} \")\n"
        "    }\n"
        "    println()\n"
        "    for (x in [1, 2, 3, 4, 5]) {\n"
        "        if (x % 2 == 0) {\n"
        "            continue\n"
        "        }\n"
        "        if (x == 5) {\n"
        "            break\n"
        "        }\n"
        "        print(\"{x} \")\n"
        "    }\n"
        "    println()\n"
        "    for (a in 0..3) {\n"
        "        for (b in 0..3) {\n"
        "            if (b == 1) {\n"
        "                break\n"
        "            }\n"
        "            print(\"{a}{b} \")\n"
        "        }\n"
        "    }\n"
        "    println()\n"
        "}\n");
    // while: odd i = 1, 3, 5, 7 are added (9 > 7 breaks first): sum = 16.
    // range j: prints 0 and 2 (j=1 continues, j=3 breaks).
    // list x: prints 1, 3 (2/4 continue, 5 breaks).
    // nested: prints 00 10 20.
    CHECK_EQ(result.output, std::string("16\n0 2 \n1 3 \n00 10 20 \n"));
}

TEST_CASE(vm_list_index_out_of_range_is_runtime_error) {
    {
        const RunResult result = run_source(
            "fun get(xs: List<Int>, i: Int) -> Int {\n"
            "    return xs[i]\n"
            "}\n"
            "fun main() {\n"
            "    println(\"before\")\n"
            "    println(get([1, 2, 3], 5))\n"
            "}\n");
        CHECK(result.compiled);
        CHECK(result.runtime_error);
        CHECK_EQ(result.error_code, std::string("R003"));
        CHECK(result.error_message.find("list index 5 out of range (length 3)") != std::string::npos);
        CHECK_EQ(result.output, std::string("before\n"));
        const std::vector<std::string> expected_trace = {"get", "main"};
        CHECK(result.trace_functions == expected_trace);
    }
    {
        const RunResult result = run_source(
            "fun main() {\n"
            "    val xs = [1, 2]\n"
            "    println(xs[-1])\n"
            "}\n");
        CHECK(result.compiled);
        CHECK(result.runtime_error);
        CHECK_EQ(result.error_code, std::string("R003"));
        CHECK(result.error_message.find("list index -1 out of range") != std::string::npos);
    }
    {
        const RunResult result = run_source(
            "fun main() {\n"
            "    val xs = [1, 2]\n"
            "    xs[2] = 9\n"
            "}\n");
        CHECK(result.compiled);
        CHECK(result.runtime_error);
        CHECK_EQ(result.error_code, std::string("R003"));
        CHECK(result.output.empty());
    }
}

TEST_CASE(vm_compile_error_prevents_execution) {
    const RunResult result = run_source("fun main() {\n    println(1 + true)\n}\n");
    CHECK(!result.compiled);
    CHECK(!result.runtime_error);
    CHECK(result.output.empty());
    CHECK_EQ(count_code(result.diagnostics, "T005"), 1U);
}
