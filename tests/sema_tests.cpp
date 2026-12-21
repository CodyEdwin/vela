#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "front/sema.hpp"

#include <string>

using namespace vela;
using namespace vela_test;

TEST_CASE(sema_accepts_valid_program) {
    const DiagnosticBag bag = analyze_source(
        "Int add(Int a, Int b) {\n"
        "    return a + b;\n"
        "}\n"
        "Bool is_positive(Int n) {\n"
        "    return n > 0;\n"
        "}\n"
        "String greet(String name) {\n"
        "    String prefix = \"Hello, \";\n"
        "    return prefix + name;\n"
        "}\n"
        "Void main() {\n"
        "    final Int x = 1 + 2 * 3;\n"
        "    Int y = x;\n"
        "    y = add(y, 4);\n"
        "    if (is_positive(y) && y < 100) {\n"
        "        println(greet(\"Vela\"));\n"
        "    } else {\n"
        "        println(y);\n"
        "    }\n"
        "    while (y > 10) {\n"
        "        y = y - 1;\n"
        "    }\n"
        "    {\n"
        "        final String y = \"shadow\";\n"
        "        println(y);\n"
        "    }\n"
        "    println();\n"
        "    print(\"done\");\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(sema_reports_type_mismatch) {
    const DiagnosticBag bag = analyze_source(
        "Void main() {\n"
        "    final Int x = \"hi\";\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T001"), 1U);
    CHECK(any_message_contains(bag, "type mismatch: expected Int, found String"));
}

TEST_CASE(sema_reports_assignment_type_mismatch) {
    const DiagnosticBag bag = analyze_source(
        "Void main() {\n"
        "    Int x = 1;\n"
        "    x = \"two\";\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T001"), 1U);
    CHECK(any_message_contains(bag, "type mismatch in assignment: expected Int, found String"));
}

TEST_CASE(sema_suggests_undefined_variable) {
    const DiagnosticBag bag = analyze_source(
        "Void main() {\n"
        "    Int length = 1;\n"
        "    println(lenght);\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T002"), 1U);
    CHECK(any_message_contains(bag, "undefined variable 'lenght'"));
    CHECK(any_message_contains(bag, "did you mean 'length'?"));
}

TEST_CASE(sema_explains_function_used_as_value) {
    const DiagnosticBag bag = analyze_source(
        "Void helper() {\n"
        "}\n"
        "Void main() {\n"
        "    Int x = helper;\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T002"), 1U);
    CHECK(any_message_contains(bag, "'helper' is a function"));
    CHECK(any_message_contains(bag, "helper()"));
}

TEST_CASE(sema_reports_unknown_types) {
    const DiagnosticBag bag = analyze_source(
        "Void f(int x) {\n"
        "}\n"
        "Void g(Nope y) {\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T003"), 2U);
    CHECK(any_message_contains(bag, "unknown type 'int'; did you mean 'Int'?"));
    CHECK(any_message_contains(bag, "unknown type 'Nope'"));
}

TEST_CASE(sema_suggests_undefined_function) {
    const DiagnosticBag bag = analyze_source(
        "Void helper() {\n"
        "}\n"
        "Void main() {\n"
        "    helpr();\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T002"), 1U);
    CHECK(any_message_contains(bag, "undefined function 'helpr'"));
    CHECK(any_message_contains(bag, "did you mean 'helper'?"));
}

TEST_CASE(sema_checks_arity_and_argument_types) {
    const DiagnosticBag bag = analyze_source(
        "Int add(Int a, Int b) {\n"
        "    return a + b;\n"
        "}\n"
        "Void main() {\n"
        "    println(add(1));\n"
        "    println(add(1, \"x\"));\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T004"), 1U);
    CHECK_EQ(count_code(bag, "T001"), 1U);
    CHECK(any_message_contains(bag, "function 'add' expects 2 arguments, found 1"));
    CHECK(any_message_contains(bag, "argument 2 to 'add' expects Int, found String"));
}

TEST_CASE(sema_rejects_assignment_to_immutable_values) {
    const DiagnosticBag bag = analyze_source(
        "Void set(Int x) {\n"
        "    x = 2;\n"
        "}\n"
        "Void main() {\n"
        "    final Int y = 1;\n"
        "    y = 2;\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T006"), 2U);
    CHECK(any_message_contains(bag, "cannot assign to immutable variable 'x'"));
    CHECK(any_message_contains(bag, "cannot assign to immutable variable 'y'"));
    bool saw_note = false;
    for (const Diagnostic& diagnostic : bag.all()) {
        for (const std::string& note : diagnostic.notes) {
            if (note.find("remove 'final'") != std::string::npos) {
                saw_note = true;
            }
        }
    }
    CHECK(saw_note);
}

TEST_CASE(sema_requires_bool_conditions) {
    const DiagnosticBag bag = analyze_source(
        "Void main() {\n"
        "    if (1) {\n"
        "        println(\"a\");\n"
        "    }\n"
        "    while (\"x\") {\n"
        "        println(\"b\");\n"
        "    }\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T007"), 2U);
    CHECK(any_message_contains(bag, "condition must be Bool, found Int"));
    CHECK(any_message_contains(bag, "condition must be Bool, found String"));
}

TEST_CASE(sema_rejects_void_values) {
    const DiagnosticBag bag = analyze_source(
        "Void main() {\n"
        "    Void x = println(\"hi\");\n"
        "    Int y = print(\"yo\");\n"
        "    List<Int> xs = [println(\"a\")];\n"
        "    push(xs, println(\"b\"));\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T013"), 1U);
    CHECK_EQ(count_code(bag, "T001"), 1U);
    CHECK_EQ(count_code(bag, "T011"), 2U);
    CHECK(any_message_contains(bag, "type Void is only allowed as a function return type"));
    CHECK(any_message_contains(bag, "type mismatch: expected Int, found Void"));
    CHECK(any_message_contains(bag, "cannot store a Void value in a list"));
    CHECK(any_message_contains(bag, "cannot push a Void value to a list"));
}

TEST_CASE(sema_validates_returns) {
    const DiagnosticBag bag = analyze_source(
        "Int ok(Int x) {\n"
        "    if (x > 0) {\n"
        "        return 1;\n"
        "    } else {\n"
        "        return -1;\n"
        "    }\n"
        "}\n"
        "Int bad1() {\n"
        "    return \"no\";\n"
        "}\n"
        "Void bad2() {\n"
        "    return 1;\n"
        "}\n"
        "Int bad3(Int x) {\n"
        "    if (x > 0) {\n"
        "        return 1;\n"
        "    }\n"
        "}\n"
        "Int bad4() {\n"
        "    return;\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T008"), 4U);
    CHECK(any_message_contains(bag, "cannot return a value of type String from a function returning Int"));
    CHECK(any_message_contains(bag, "cannot return a value from a function with return type Void"));
    CHECK(any_message_contains(bag, "function 'bad3' must return a value of type Int on all paths"));
    CHECK(any_message_contains(bag, "missing return value; expected Int"));
}

TEST_CASE(sema_reports_duplicate_declarations) {
    const DiagnosticBag bag = analyze_source(
        "Int f(Int x, Bool x) {\n"
        "    return 1;\n"
        "}\n"
        "Int f() {\n"
        "    return 2;\n"
        "}\n"
        "Void main() {\n"
        "    Int a = 1;\n"
        "    Int a = 2;\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T009"), 3U);
    CHECK(any_message_contains(bag, "duplicate function 'f'"));
    CHECK(any_message_contains(bag, "duplicate declaration of 'x' in the same scope"));
    CHECK(any_message_contains(bag, "duplicate declaration of 'a' in the same scope"));
}

TEST_CASE(sema_validates_main_signature) {
    {
        const DiagnosticBag bag = analyze_source("");
        CHECK_EQ(count_code(bag, "T010"), 1U);
        CHECK(any_message_contains(bag, "program must define 'Void main()'"));
    }
    {
        const DiagnosticBag bag = analyze_source("Void main(Int x) {\n}\n");
        CHECK_EQ(count_code(bag, "T010"), 1U);
        CHECK(any_message_contains(bag, "main must be declared as 'Void main()'"));
    }
    {
        const DiagnosticBag bag = analyze_source("Int main() {\n    return 0;\n}\n");
        CHECK_EQ(count_code(bag, "T010"), 1U);
    }
    {
        const DiagnosticBag bag = analyze_source("Void helper() {\n}\n", false);
        CHECK(bag.empty());
    }
}

TEST_CASE(sema_reports_invalid_operators) {
    const DiagnosticBag bag = analyze_source(
        "Void main() {\n"
        "    Int a = 1 + \"x\";\n"
        "    Int b = -true;\n"
        "    Bool c = !1;\n"
        "    Bool d = true < false;\n"
        "    Bool e = \"a\" == \"b\";\n"
        "    Bool f = \"a\" < \"b\";\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T005"), 5U);
    CHECK(any_message_contains(bag, "operator '+' expects two Ints or two Strings, found Int and String"));
    CHECK(any_message_contains(bag, "unary '-' expects Int, found Bool"));
    CHECK(any_message_contains(bag, "operator '!' expects Bool, found Int"));
    CHECK(any_message_contains(bag, "operator '<' expects Int operands, found Bool and Bool"));
    CHECK(any_message_contains(bag, "operator '<' expects Int operands, found String and String"));
}

TEST_CASE(sema_accepts_valid_operators) {
    const DiagnosticBag bag = analyze_source(
        "Void main() {\n"
        "    Int a = 1 + 2 - 3 * 4 / 2 % 3;\n"
        "    String b = \"a\" + \"b\";\n"
        "    Bool c = true && false || !true;\n"
        "    Bool d = 1 == 2 || \"a\" != \"b\";\n"
        "    Bool e = 1 < 2 && 3 >= 3 && -1 <= 0;\n"
        "    Bool s = \"a\" == \"a\";\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(sema_checks_builtin_calls) {
    const DiagnosticBag bag = analyze_source(
        "Void main() {\n"
        "    println();\n"
        "    println(1);\n"
        "    println(\"x\");\n"
        "    println(true);\n"
        "    println(true, false);\n"
        "    print();\n"
        "    print(println(\"x\"));\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T004"), 2U);
    CHECK_EQ(count_code(bag, "T001"), 1U);
    CHECK(any_message_contains(bag, "println expects 0 or 1 arguments, found 2"));
    CHECK(any_message_contains(bag, "print expects 1 argument, found 0"));
    CHECK(any_message_contains(bag, "print expects Int, Bool, String, List, Result, Enum, or Record, found Void"));
}

TEST_CASE(sema_allows_forward_references) {
    const DiagnosticBag bag = analyze_source(
        "Int a() {\n"
        "    return b();\n"
        "}\n"
        "Int b() {\n"
        "    return 1;\n"
        "}\n"
        "Void main() {\n"
        "    println(a());\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(sema_rejects_void_annotations) {
    const DiagnosticBag bag = analyze_source(
        "Void f(Void x) {\n"
        "}\n"
        "Void main() {\n"
        "    Void x = 1;\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T013"), 2U);
    CHECK(any_message_contains(bag, "type Void is only allowed as a function return type"));
}

TEST_CASE(sema_allows_block_shadowing) {
    const DiagnosticBag bag = analyze_source(
        "Void main() {\n"
        "    final Int total = 1;\n"
        "    {\n"
        "        final String total = \"shadow\";\n"
        "        println(total);\n"
        "    }\n"
        "    println(total);\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(sema_suggests_builtin_function_names) {
    const DiagnosticBag bag = analyze_source(
        "Void main() {\n"
        "    printlnn(\"x\");\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T002"), 1U);
    CHECK(any_message_contains(bag, "undefined function 'printlnn'"));
    CHECK(any_message_contains(bag, "did you mean 'println'?"));
}

TEST_CASE(sema_accepts_interpolation_and_to_string) {
    const DiagnosticBag bag = analyze_source(
        "Int double(Int n) {\n"
        "    return n * 2;\n"
        "}\n"
        "Void main() {\n"
        "    String name = \"Vela\";\n"
        "    Int count = 3;\n"
        "    Bool flag = true;\n"
        "    println(\"{name} has {count} items, double={double(count)}, ok={flag}\");\n"
        "    String text = toString(42);\n"
        "    println(text + \"{1 + 2}\" + \"{true}\" + \"{\"inner\"}\");\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(sema_rejects_invalid_interpolation) {
    const DiagnosticBag bag = analyze_source(
        "Void main() {\n"
        "    println(\"{println(1)}\");\n"
        "    String a = toString();\n"
        "    String b = toString(1, 2);\n"
        "    String c = toString(println(\"x\"));\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T001"), 2U);
    CHECK_EQ(count_code(bag, "T004"), 2U);
    CHECK(any_message_contains(bag, "toString expects Int, Bool, String, List, Result, Enum, or Record, found Void"));
    CHECK(any_message_contains(bag, "toString expects 1 argument, found 0"));
    CHECK(any_message_contains(bag, "toString expects 1 argument, found 2"));
}

TEST_CASE(sema_accepts_lists_indexing_push_len) {
    const DiagnosticBag bag = analyze_source(
        "Int sum(List<Int> xs) {\n"
        "    Int total = 0;\n"
        "    for (Int x in xs) {\n"
        "        total = total + x;\n"
        "    }\n"
        "    return total;\n"
        "}\n"
        "List<Int> empty() {\n"
        "    return [];\n"
        "}\n"
        "Void main() {\n"
        "    final List<Int> empty_ints = [];\n"
        "    push(empty_ints, 1);\n"
        "    List<Int> nums = [1, 2, 3];\n"
        "    nums[0] = 10;\n"
        "    List<List<Int>> nested = [[1], []];\n"
        "    push(nested, [4, 5]);\n"
        "    push(nested[1], 9);\n"
        "    Int value = nested[0][0];\n"
        "    println(nums);\n"
        "    println(\"{nums} len={len(nums)} bytes={len(\"hello\")}\");\n"
        "    String text = toString(nums);\n"
        "    println(sum([]));\n"
        "    println(sum(nums));\n"
        "    println(empty());\n"
        "    List<Int> copy = nums;\n"
        "    copy = [];\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(sema_empty_and_mismatched_lists) {
    const DiagnosticBag bag = analyze_source(
        "Void main() {\n"
        "    Int a = [];\n"
        "    List<Int> b = [\"x\"];\n"
        "    List<Int> c = [1, \"x\", true];\n"
        "    List<Int> d = [println(\"x\")];\n"
        "    Int e = [1, 2];\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T014"), 1U);
    CHECK_EQ(count_code(bag, "T001"), 4U);
    CHECK_EQ(count_code(bag, "T011"), 1U);
    CHECK(any_message_contains(bag, "an empty list literal cannot have type Int"));
    CHECK(any_message_contains(bag, "list element type mismatch: expected Int, found String"));
    CHECK(any_message_contains(bag, "list element type mismatch: expected Int, found Bool"));
    CHECK(any_message_contains(bag, "cannot store a Void value in a list"));
}

TEST_CASE(sema_list_type_errors) {
    const DiagnosticBag bag = analyze_source(
        "Void f(List<Int, String> a, List b, List<Void> c, Nope<Int> d, Int<String> e) {\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T003"), 4U);
    CHECK_EQ(count_code(bag, "T013"), 1U);
    CHECK(any_message_contains(bag, "type 'List' requires exactly one type argument"));
    CHECK(any_message_contains(bag, "type 'Int' does not take type arguments"));
    CHECK(any_message_contains(bag, "unknown type 'Nope'"));
}

TEST_CASE(sema_list_index_and_builtin_errors) {
    const DiagnosticBag bag = analyze_source(
        "Void main() {\n"
        "    List<Int> xs = [1, 2];\n"
        "    Int d = 5;\n"
        "    println(d[0]);\n"
        "    d[0] = 1;\n"
        "    println(xs[\"bad\"]);\n"
        "    xs[\"bad\"] = 1;\n"
        "    xs[1] = \"bad\";\n"
        "    push(xs, \"bad\");\n"
        "    push(d, 1);\n"
        "    push(xs);\n"
        "    push(xs, 1, 2);\n"
        "    push(xs, println(\"x\"));\n"
        "    Int n = len(d);\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T015"), 2U);
    CHECK_EQ(count_code(bag, "T016"), 2U);
    CHECK_EQ(count_code(bag, "T004"), 2U);
    CHECK_EQ(count_code(bag, "T001"), 4U);
    CHECK_EQ(count_code(bag, "T011"), 1U);
    CHECK(any_message_contains(bag, "only List supports indexing"));
    CHECK(any_message_contains(bag, "list index must be Int, found String"));
    CHECK(any_message_contains(bag, "push expects a List as its first argument, found Int"));
    CHECK(any_message_contains(bag, "cannot push String to List<Int>"));
    CHECK(any_message_contains(bag, "len expects a List or String, found Int"));
    CHECK(any_message_contains(bag, "cannot push a Void value to a list"));
}

TEST_CASE(sema_for_loop_errors) {
    const DiagnosticBag bag = analyze_source(
        "Void main() {\n"
        "    for (Int i in \"a\"..true) {\n"
        "        i = 2;\n"
        "    }\n"
        "    for (String s in 0..3) {\n"
        "        println(s);\n"
        "    }\n"
        "    for (Int x in 5) {\n"
        "        println(x);\n"
        "    }\n"
        "    List<Int> xs = [1, 2];\n"
        "    for (Int x in xs) {\n"
        "        x = 3;\n"
        "    }\n"
        "    List<String> names = [\"a\"];\n"
        "    for (Int n in names) {\n"
        "    }\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T018"), 3U);
    CHECK_EQ(count_code(bag, "T019"), 1U);
    CHECK_EQ(count_code(bag, "T006"), 2U);
    CHECK_EQ(count_code(bag, "T001"), 1U);
    CHECK(any_message_contains(bag, "for range start must be Int, found String"));
    CHECK(any_message_contains(bag, "for range end must be Int, found Bool"));
    CHECK(any_message_contains(bag, "for range loop variable must be Int, found String"));
    CHECK(any_message_contains(bag, "for-in expects a List, found Int"));
    CHECK(any_message_contains(bag, "for-in loop variable of type Int cannot hold list element type String"));
    CHECK(any_message_contains(bag, "cannot assign to immutable variable 'i'"));
    CHECK(any_message_contains(bag, "cannot assign to immutable variable 'x'"));
}

TEST_CASE(sema_break_and_continue_require_loop) {
    const DiagnosticBag bag = analyze_source(
        "Void help() {\n"
        "    break;\n"
        "    continue;\n"
        "}\n"
        "Void main() {\n"
        "    for (Int i in 0..3) {\n"
        "        if (i == 1) {\n"
        "            continue;\n"
        "        }\n"
        "        break;\n"
        "    }\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T020"), 2U);
    CHECK(any_message_contains(bag, "'break' can only be used inside a loop"));
    CHECK(any_message_contains(bag, "'continue' can only be used inside a loop"));
}

TEST_CASE(sema_reserves_builtins) {
    const DiagnosticBag bag = analyze_source(
        "Void toString() {\n"
        "}\n"
        "Void len() {\n"
        "}\n"
        "Void push() {\n"
        "}\n"
        "Void panic() {\n"
        "}\n"
        "Void assert() {\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T009"), 5U);
    CHECK(any_message_contains(bag, "function name 'toString' is reserved for a builtin"));
    CHECK(any_message_contains(bag, "function name 'len' is reserved for a builtin"));
    CHECK(any_message_contains(bag, "function name 'push' is reserved for a builtin"));
    CHECK(any_message_contains(bag, "function name 'panic' is reserved for a builtin"));
    CHECK(any_message_contains(bag, "function name 'assert' is reserved for a builtin"));
}
