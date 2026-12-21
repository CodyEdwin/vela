#include "test_framework.hpp"
#include "test_helpers.hpp"

#include <string>
#include <vector>

using namespace vela;
using namespace vela_test;

TEST_CASE(sema_panic_and_assert) {
    const DiagnosticBag bag = analyze_source(
        "Int fail() {\n"
        "    panic(\"always fails\");\n"
        "}\n"
        "Int choose(Bool flag) {\n"
        "    if (flag) {\n"
        "        return 1;\n"
        "    }\n"
        "    panic(\"never\");\n"
        "}\n"
        "Void main() {\n"
        "    assert(1 + 1 == 2);\n"
        "    Int x = panic(\"unreachable assignment\");\n"
        "    panic(\"done\");\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(sema_panic_and_assert_errors) {
    const DiagnosticBag bag = analyze_source(
        "Void panic() {\n"
        "}\n"
        "Void assert() {\n"
        "}\n"
        "Void main() {\n"
        "    assert(1);\n"
        "    assert();\n"
        "    panic();\n"
        "    panic(1);\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T009"), 2U);
    CHECK_EQ(count_code(bag, "T001"), 2U);
    CHECK_EQ(count_code(bag, "T004"), 2U);
    CHECK(any_message_contains(bag, "function name 'panic' is reserved for a builtin"));
    CHECK(any_message_contains(bag, "function name 'assert' is reserved for a builtin"));
    CHECK(any_message_contains(bag, "assert expects Bool, found Int"));
    CHECK(any_message_contains(bag, "panic expects a String message, found Int"));
    CHECK(any_message_contains(bag, "assert expects 1 argument, found 0"));
    CHECK(any_message_contains(bag, "panic expects 1 argument, found 0"));
}

TEST_CASE(vm_assert_succeeds) {
    const RunResult result = run_source(
        "Void main() {\n"
        "    assert(2 * 3 == 6);\n"
        "    println(\"ok\");\n"
        "}\n");
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output, std::string("ok\n"));
}

TEST_CASE(vm_panic_is_a_runtime_error_with_trace) {
    const RunResult result = run_source(
        "Void inner(String msg) {\n"
        "    panic(msg);\n"
        "}\n"
        "Void outer() {\n"
        "    inner(\"bad state\");\n"
        "}\n"
        "Void main() {\n"
        "    println(\"before\");\n"
        "    outer();\n"
        "    println(\"after\");\n"
        "}\n");
    CHECK(result.compiled);
    CHECK(result.runtime_error);
    CHECK_EQ(result.error_code, std::string("R004"));
    CHECK_EQ(result.error_message, std::string("panic: bad state"));
    CHECK_EQ(result.output, std::string("before\n"));
    const std::vector<std::string> expected_trace = {"inner", "outer", "main"};
    CHECK(result.trace_functions == expected_trace);
}

TEST_CASE(vm_assert_failure_is_a_runtime_error) {
    const RunResult result = run_source(
        "Void check(Int n) {\n"
        "    assert(n > 0);\n"
        "}\n"
        "Void main() {\n"
        "    println(\"start\");\n"
        "    check(1);\n"
        "    check(0);\n"
        "    println(\"unreachable\");\n"
        "}\n");
    CHECK(result.compiled);
    CHECK(result.runtime_error);
    CHECK_EQ(result.error_code, std::string("R005"));
    CHECK_EQ(result.error_message, std::string("assertion failed"));
    CHECK_EQ(result.output, std::string("start\n"));
    const std::vector<std::string> expected_trace = {"check", "main"};
    CHECK(result.trace_functions == expected_trace);
}
