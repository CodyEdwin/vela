#include "test_framework.hpp"
#include "test_helpers.hpp"

#include <string>

using namespace vela;
using namespace vela_test;

TEST_CASE(classes_accept_valid_program) {
    const DiagnosticBag bag = analyze_source(
        "class Counter {\n"
        "    Int value = 0;\n"
        "    final Int step = 1;\n"
        "    Void increment() {\n"
        "        value = value + step;\n"
        "    }\n"
        "    Void add(Int n) {\n"
        "        this.value = this.value + n;\n"
        "    }\n"
        "    Int get() {\n"
        "        return value;\n"
        "    }\n"
        "}\n"
        "class Point(final Int x, final Int y) {\n"
        "    String label = \"point\";\n"
        "    final Int magnitude_squared = x * x + y * y;\n"
        "    Int distance_squared(Point other) {\n"
        "        Int dx = x - other.x;\n"
        "        Int dy = y - other.y;\n"
        "        return dx * dx + dy * dy;\n"
        "    }\n"
        "}\n"
        "Point make_point() {\n"
        "    return Point(3, 4);\n"
        "}\n"
        "Void main() {\n"
        "    Counter c = Counter();\n"
        "    c.increment();\n"
        "    c.add(4);\n"
        "    Point p = make_point();\n"
        "    List<Point> points = [p, Point(1, 2)];\n"
        "    for (Point point in points) {\n"
        "        println(point.distance_squared(p));\n"
        "    }\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(sema_class_constructor_errors) {
    const DiagnosticBag bag = analyze_source(
        "class Point(final Int x, final Int y) {\n"
        "}\n"
        "class Empty {\n"
        "}\n"
        "Void main() {\n"
        "    Point a = Point(1, 2, 3);\n"
        "    Point b = Point(\"x\", 2);\n"
        "    Empty c = Empty(1);\n"
        "    Point d = Point(1);\n"
        "    Point e = Piont(1, 2);\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T004"), 3U);
    CHECK_EQ(count_code(bag, "T001"), 1U);
    CHECK_EQ(count_code(bag, "T002"), 1U);
    CHECK(any_message_contains(bag, "class 'Point' constructor expects 2 arguments, found 3"));
    CHECK(any_message_contains(bag, "class 'Empty' constructor expects 0 arguments, found 1"));
    CHECK(any_message_contains(bag, "constructor argument 1 of 'Point' expects Int, found String"));
    CHECK(any_message_contains(bag, "did you mean 'Point'?"));
}

TEST_CASE(sema_class_member_errors) {
    const DiagnosticBag bag = analyze_source(
        "class Node {\n"
        "    final Int value = 1;\n"
        "    final Int later_use = later;\n"
        "    final Int later = 2;\n"
        "    final Int self_ref = this.value;\n"
        "    final String bad_type = 1 + 2;\n"
        "    Void mutate() {\n"
        "        value = 2;\n"
        "        this.value = 2;\n"
        "        missing = 1;\n"
        "    }\n"
        "    Void call_missing() {\n"
        "        foo();\n"
        "    }\n"
        "    Int shadow(String x) {\n"
        "        String local = x + 1;\n"
        "        return 0;\n"
        "    }\n"
        "}\n"
        "class Dup(final Int a) {\n"
        "    final Int a = 1;\n"
        "    Void m() {\n"
        "    }\n"
        "    Void m() {\n"
        "    }\n"
        "}\n"
        "class Empty {\n"
        "}\n"
        "Void m() {\n"
        "}\n"
        "Void main() {\n"
        "    Node n = Node();\n"
        "    println(n.missing);\n"
        "    n.foo();\n"
        "    n.value = 3;\n"
        "    this;\n"
        "    Empty e = Empty();\n"
        "    e.a;\n"
        "    Int z = 5;\n"
        "    z.x;\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T022"), 1U);
    CHECK_EQ(count_code(bag, "T021"), 2U);
    CHECK_EQ(count_code(bag, "T001"), 1U);
    CHECK_EQ(count_code(bag, "T025"), 3U);
    CHECK_EQ(count_code(bag, "T002"), 2U);
    CHECK_EQ(count_code(bag, "T005"), 1U);
    CHECK_EQ(count_code(bag, "T009"), 2U);
    CHECK_EQ(count_code(bag, "T023"), 3U);
    CHECK_EQ(count_code(bag, "T024"), 1U);
    CHECK(any_message_contains(bag, "field 'later' is used before it is initialized"));
    CHECK(any_message_contains(bag, "'this' is only valid inside a class method"));
    CHECK(any_message_contains(bag, "'this' cannot be used in a field initializer"));
    CHECK(any_message_contains(bag, "field 'bad_type' initializer type mismatch: expected String, found Int"));
    CHECK(any_message_contains(bag, "cannot assign to immutable field 'value'"));
    CHECK(any_message_contains(bag, "undefined variable 'missing'"));
    CHECK(any_message_contains(bag, "undefined function 'foo'"));
    CHECK(any_message_contains(bag, "duplicate field 'a' in class 'Dup'"));
    CHECK(any_message_contains(bag, "duplicate method 'm' in class 'Dup'"));
    CHECK(any_message_contains(bag, "type 'Node' has no field 'missing'"));
    CHECK(any_message_contains(bag, "type 'Node' has no method 'foo'"));
    CHECK(any_message_contains(bag, "cannot access field 'x' on type Int"));
}

TEST_CASE(sema_class_name_conflicts) {
    const DiagnosticBag bag = analyze_source(
        "class Empty {\n"
        "}\n"
        "class Empty {\n"
        "}\n"
        "class List {\n"
        "}\n"
        "Void Empty() {\n"
        "}\n"
        "Void main() {\n"
        "    Empty x = Empty();\n"
        "    List<Int> ok = [];\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T009"), 3U);
    CHECK(any_message_contains(bag, "duplicate class 'Empty'"));
    CHECK(any_message_contains(bag, "class name 'List' conflicts with a built-in name"));
    CHECK(any_message_contains(bag, "function 'Empty' conflicts with class 'Empty'"));
    CHECK_EQ(count_code(bag, "T003"), 0U);
}

TEST_CASE(sema_class_parameters_shadow_fields) {
    const DiagnosticBag bag = analyze_source(
        "class Holder(final Int value) {\n"
        "    String with_param(String value) {\n"
        "        return value + \"!\";\n"
        "    }\n"
        "    Int field_value() {\n"
        "        return value;\n"
        "    }\n"
        "    Int explicit_field() {\n"
        "        return this.value;\n"
        "    }\n"
        "}\n"
        "Void main() {\n"
        "    Holder h = Holder(7);\n"
        "    println(h.with_param(\"x\"));\n"
        "    println(h.field_value() + h.explicit_field());\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(vm_classes_fields_methods_and_this) {
    const RunResult result = run_source(
        "class Counter {\n"
        "    Int value = 0;\n"
        "    final Int step = 1;\n"
        "    Void increment() {\n"
        "        value = value + step;\n"
        "    }\n"
        "    Void add(Int n) {\n"
        "        this.value = this.value + n;\n"
        "    }\n"
        "    Int get() {\n"
        "        return value;\n"
        "    }\n"
        "    Void add_twice(Int n) {\n"
        "        add(n);\n"
        "        add(n);\n"
        "    }\n"
        "    Int factorial(Int n) {\n"
        "        if (n < 2) {\n"
        "            return 1;\n"
        "        }\n"
        "        return n * factorial(n - 1);\n"
        "    }\n"
        "}\n"
        "class Point(final Int x, final Int y) {\n"
        "    String label = \"point\";\n"
        "    final Int magnitude_squared = x * x + y * y;\n"
        "    Int distance_squared(Point other) {\n"
        "        Int dx = x - other.x;\n"
        "        Int dy = y - other.y;\n"
        "        return dx * dx + dy * dy;\n"
        "    }\n"
        "    String describe() {\n"
        "        return \"{label}({x}, {y})\";\n"
        "    }\n"
        "    Point with_label(String new_label) {\n"
        "        this.label = new_label;\n"
        "        return this;\n"
        "    }\n"
        "}\n"
        "Void main() {\n"
        "    Counter c = Counter();\n"
        "    c.increment();\n"
        "    c.increment();\n"
        "    c.add(5);\n"
        "    println(c.get());\n"
        "    c.add_twice(3);\n"
        "    println(c.value);\n"
        "    println(c.factorial(5));\n"
        "    Point p = Point(3, 4);\n"
        "    Point q = Point(1, 2);\n"
        "    println(p.x + p.y);\n"
        "    println(p.magnitude_squared);\n"
        "    println(p.distance_squared(q));\n"
        "    println(p.describe());\n"
        "    println(p.with_label(\"P\").describe());\n"
        "    p.label = \"Origin-ish\";\n"
        "    println(p.describe());\n"
        "    List<Point> items = [p, q];\n"
        "    for (Point item in items) {\n"
        "        println(item.describe());\n"
        "    }\n"
        "    println(Point(1, 1).distance_squared(Point(2, 2)));\n"
        "}\n");
    if (!result.compiled) {
        for (const Diagnostic& diagnostic : result.diagnostics) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("7\n"
                         "13\n"
                         "120\n"
                         "7\n"
                         "25\n"
                         "8\n"
                         "point(3, 4)\n"
                         "P(3, 4)\n"
                         "Origin-ish(3, 4)\n"
                         "Origin-ish(3, 4)\n"
                         "point(1, 2)\n"
                         "2\n"));
}

TEST_CASE(vm_class_constructor_argument_order_and_state) {
    const RunResult result = run_source(
        "class Accumulator(final Int initial) {\n"
        "    Int total = initial * 2;\n"
        "    final List<Int> history = [initial];\n"
        "    Void add(Int n) {\n"
        "        total = total + n;\n"
        "        push(history, n);\n"
        "    }\n"
        "    String report() {\n"
        "        return \"total={total} history={history}\";\n"
        "    }\n"
        "}\n"
        "Void main() {\n"
        "    Accumulator a = Accumulator(5);\n"
        "    a.add(3);\n"
        "    a.add(4);\n"
        "    println(a.report());\n"
        "    println(a.initial);\n"
        "    Accumulator b = Accumulator(1);\n"
        "    println(b.report());\n"
        "}\n");
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("total=17 history=[5, 3, 4]\n"
                         "5\n"
                         "total=2 history=[1]\n"));
}

TEST_CASE(vm_class_runtime_isolation_between_instances) {
    const RunResult result = run_source(
        "class Box(Int value) {\n"
        "    Void bump() {\n"
        "        value = value + 1;\n"
        "    }\n"
        "}\n"
        "Void main() {\n"
        "    Box a = Box(1);\n"
        "    Box b = Box(10);\n"
        "    a.bump();\n"
        "    a.bump();\n"
        "    b.bump();\n"
        "    println(a.value);\n"
        "    println(b.value);\n"
        "}\n");
    CHECK(result.compiled);
    CHECK_EQ(result.output, std::string("3\n11\n"));
}
