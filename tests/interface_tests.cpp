#include "test_framework.hpp"
#include "test_helpers.hpp"

#include <string>

using namespace vela;
using namespace vela_test;

TEST_CASE(interfaces_accept_valid_program) {
    const DiagnosticBag bag = analyze_source(
        "interface Shape {\n"
        "    fun area() -> Int\n"
        "    fun name() -> String\n"
        "}\n"
        "class Rect(val w: Int, val h: Int) implements Shape {\n"
        "    fun area() -> Int {\n"
        "        return w * h\n"
        "    }\n"
        "    fun name() -> String {\n"
        "        return \"rect\"\n"
        "    }\n"
        "}\n"
        "class Square(val side: Int) implements Shape {\n"
        "    fun area() -> Int {\n"
        "        return side * side\n"
        "    }\n"
        "    fun name() -> String {\n"
        "        return \"square\"\n"
        "    }\n"
        "}\n"
        "fun describe(shape: Shape) -> String {\n"
        "    return \"{shape.name()}:{shape.area()}\"\n"
        "}\n"
        "fun total_area(shapes: List<Shape>) -> Int {\n"
        "    var total = 0\n"
        "    for (shape in shapes) {\n"
        "        total = total + shape.area()\n"
        "    }\n"
        "    return total\n"
        "}\n"
        "fun main() {\n"
        "    val shapes: List<Shape> = [Rect(2, 3), Square(4)]\n"
        "    push(shapes, Rect(1, 5))\n"
        "    val shape: Shape = Rect(3, 3)\n"
        "    println(describe(shape))\n"
        "    println(total_area(shapes))\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(sema_interface_missing_and_mismatched_methods) {
    const DiagnosticBag bag = analyze_source(
        "interface Shape {\n"
        "    fun area() -> Int\n"
        "    fun name() -> String\n"
        "}\n"
        "class Missing implements Shape {\n"
        "    fun area() -> Int {\n"
        "        return 0\n"
        "    }\n"
        "}\n"
        "class Wrong implements Shape {\n"
        "    fun area() -> String {\n"
        "        return \"no\"\n"
        "    }\n"
        "    fun name() -> Int {\n"
        "        return 1\n"
        "    }\n"
        "}\n"
        "class WrongArity implements Shape {\n"
        "    fun area(x: Int) -> Int {\n"
        "        return x\n"
        "    }\n"
        "    fun name() -> String {\n"
        "        return \"x\"\n"
        "    }\n"
        "}\n"
        "fun main() {\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T028"), 4U);
    CHECK(any_message_contains(bag, "class 'Missing' does not implement method 'name' required by interface 'Shape'"));
    CHECK(any_message_contains(bag, "method 'Wrong.area' does not match the signature required by interface 'Shape.area'"));
    CHECK(any_message_contains(bag, "method 'Wrong.name' does not match the signature required by interface 'Shape.name'"));
    CHECK(any_message_contains(bag, "method 'WrongArity.area' does not match the signature required by interface 'Shape.area'"));
}

TEST_CASE(sema_interface_declaration_and_implements_errors) {
    {
        const DiagnosticBag bag = analyze_source(
            "interface I {\n"
            "    fun f(x: Int, x: Int)\n"
            "    fun f()\n"
            "}\n"
            "class Good implements I {\n"
            "    fun f(x: Int, y: Int) {\n"
            "    }\n"
            "}\n"
            "class I {\n"
            "}\n"
            "fun main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T009"), 3U);
        CHECK_EQ(count_code(bag, "T028"), 1U);
        CHECK(any_message_contains(bag, "duplicate method 'f' in interface 'I'"));
        CHECK(any_message_contains(bag, "duplicate parameter 'x' in method 'I.f'"));
        CHECK(any_message_contains(bag, "method 'Good.f' does not match the signature required by interface 'I.f'"));
        CHECK(any_message_contains(bag, "class 'I' conflicts with interface 'I'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "interface I {\n"
            "    fun ping()\n"
            "}\n"
            "class A implements I, I, Unknown {\n"
            "    fun ping() {\n"
            "    }\n"
            "}\n"
            "fun main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T027"), 2U);
        CHECK(any_message_contains(bag, "class 'A' implements interface 'I' more than once"));
        CHECK(any_message_contains(bag, "unknown interface 'Unknown'"));
    }
}

TEST_CASE(sema_interface_assignment_and_call_checks) {
    const DiagnosticBag bag = analyze_source(
        "interface Shape {\n"
        "    fun area() -> Int\n"
        "}\n"
        "class Rect(val w: Int, val h: Int) implements Shape {\n"
        "    fun area() -> Int {\n"
        "        return w * h\n"
        "    }\n"
        "}\n"
        "class Other {\n"
        "    fun area() -> Int {\n"
        "        return 1\n"
        "    }\n"
        "}\n"
        "fun want(shape: Shape) -> Int {\n"
        "    return shape.area()\n"
        "}\n"
        "fun main() {\n"
        "    val r = Rect(2, 3)\n"
        "    val o = Other()\n"
        "    val shape: Shape = r\n"
        "    val bad: Shape = o\n"
        "    val n: Int = r\n"
        "    val mixed: List<Shape> = [r, o]\n"
        "    val rects: List<Rect> = [r]\n"
        "    val invariant: List<Shape> = rects\n"
        "    push(rects, r)\n"
        "    println(shape.area())\n"
        "    println(shape.missing())\n"
        "    println(shape.w)\n"
        "    val back: Rect = shape\n"
        "    want(o)\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T001"), 6U);
    CHECK_EQ(count_code(bag, "T024"), 1U);
    CHECK_EQ(count_code(bag, "T023"), 1U);
    CHECK(any_message_contains(bag, "type mismatch: expected Shape, found Other"));
    CHECK(any_message_contains(bag, "type mismatch: expected Int, found Rect"));
    CHECK(any_message_contains(bag, "list element type mismatch: expected Shape, found Other"));
    CHECK(any_message_contains(bag, "type mismatch: expected List<Shape>, found List<Rect>"));
    CHECK(any_message_contains(bag, "type mismatch: expected Rect, found Shape"));
    CHECK(any_message_contains(bag, "argument 1 to 'want' expects Shape, found Other"));
    CHECK(any_message_contains(bag, "type 'Shape' has no method 'missing'"));
    CHECK(any_message_contains(bag, "cannot access field 'w' on type Shape"));
}

TEST_CASE(vm_interface_virtual_dispatch) {
    const RunResult result = run_source(
        "interface Shape {\n"
        "    fun area() -> Int\n"
        "    fun name() -> String\n"
        "}\n"
        "class Rect(val w: Int, val h: Int) implements Shape {\n"
        "    fun area() -> Int {\n"
        "        return w * h\n"
        "    }\n"
        "    fun name() -> String {\n"
        "        return \"rect\"\n"
        "    }\n"
        "    fun perimeter() -> Int {\n"
        "        return 2 * (w + h)\n"
        "    }\n"
        "}\n"
        "class Square(val side: Int) implements Shape {\n"
        "    fun area() -> Int {\n"
        "        return side * side\n"
        "    }\n"
        "    fun name() -> String {\n"
        "        return \"square\"\n"
        "    }\n"
        "}\n"
        "class Empty implements Shape {\n"
        "    fun area() -> Int {\n"
        "        return 0\n"
        "    }\n"
        "    fun name() -> String {\n"
        "        return \"empty\"\n"
        "    }\n"
        "}\n"
        "fun describe(shape: Shape) -> String {\n"
        "    return \"{shape.name()}:{shape.area()}\"\n"
        "}\n"
        "fun main() {\n"
        "    val shapes: List<Shape> = [Rect(2, 3), Square(4)]\n"
        "    push(shapes, Rect(1, 5))\n"
        "    for (shape in shapes) {\n"
        "        println(describe(shape))\n"
        "    }\n"
        "    val r = Rect(2, 3)\n"
        "    println(r.perimeter())\n"
        "    println(r.area())\n"
        "    var shape: Shape = r\n"
        "    println(shape.area())\n"
        "    println(shape.name())\n"
        "    shape = Empty()\n"
        "    println(describe(shape))\n"
        "}\n");
    if (!result.compiled) {
        for (const Diagnostic& diagnostic : result.diagnostics) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("rect:6\n"
                         "square:16\n"
                         "rect:5\n"
                         "10\n"
                         "6\n"
                         "6\n"
                         "rect\n"
                         "empty:0\n"));
}
