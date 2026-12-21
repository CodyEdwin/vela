#include "test_framework.hpp"
#include "test_helpers.hpp"

#include <string>

using namespace vela;
using namespace vela_test;

TEST_CASE(sema_records_accept_valid_program) {
    const DiagnosticBag bag = analyze_source(
        "record Point(Int x, Int y);\n"
        "record Line(Point start, Point end);\n"
        "record Labeled(String label, Point at);\n"
        "record Empty();\n"
        "String show(Line line) {\n"
        "    return \"{line}\";\n"
        "}\n"
        "Void main() {\n"
        "    Point p = Point(1, 2);\n"
        "    Point q = Point(1, 2);\n"
        "    Bool same = p == q;\n"
        "    Bool different = p != q;\n"
        "    Int sum = p.x + q.y;\n"
        "    Line line = Line(p, Point(3, 4));\n"
        "    println(show(line));\n"
        "    println(\"point = {p}, line = {line}\");\n"
        "    List<Point> points = [p, q, Point(0, 0)];\n"
        "    for (Point item in points) {\n"
        "        println(item.x + item.y);\n"
        "    }\n"
        "    Labeled labeled = Labeled(\"home\", p);\n"
        "    Empty empty = Empty();\n"
        "    println(labeled);\n"
        "    println(empty);\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(sema_record_usage_errors) {
    const DiagnosticBag bag = analyze_source(
        "record Point(Int x, Int y);\n"
        "class Box(Int value) {\n"
        "}\n"
        "Void main() {\n"
        "    Point p = Point(1, 2);\n"
        "    p.x = 5;\n"
        "    Point a = Point(1);\n"
        "    Point b = Point(\"x\", 2);\n"
        "    Point c = Point(1, 2, 3);\n"
        "    Int n = p;\n"
        "    println(p.z);\n"
        "    println(p == Box(1));\n"
        "    println(p == 5);\n"
        "    Box box = Box(1);\n"
        "    println(box == box);\n"
        "    println(box);\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T025"), 1U);
    CHECK_EQ(count_code(bag, "T004"), 2U);
    CHECK_EQ(count_code(bag, "T023"), 1U);
    CHECK_EQ(count_code(bag, "T005"), 3U);
    CHECK_EQ(count_code(bag, "T001"), 3U);
    CHECK(any_message_contains(bag, "cannot assign to immutable field 'x'"));
    CHECK(any_message_contains(bag, "class 'Point' constructor expects 2 arguments, found 1"));
    CHECK(any_message_contains(bag, "class 'Point' constructor expects 2 arguments, found 3"));
    CHECK(any_message_contains(bag, "constructor argument 1 of 'Point' expects Int, found String"));
    CHECK(any_message_contains(bag, "type mismatch: expected Int, found Point"));
    CHECK(any_message_contains(bag, "type 'Point' has no field 'z'"));
    CHECK(any_message_contains(bag, "operator '==' expects operands of the same type, found Point and Box"));
    CHECK(any_message_contains(bag, "operator '==' expects operands of the same type, found Point and Int"));
    CHECK(any_message_contains(bag, "operator '==' expects operands of the same type, found Box and Box"));
    CHECK(any_message_contains(bag, "println expects Int, Bool, String, List, Result, Enum, or Record, found Box"));
}

TEST_CASE(sema_record_declaration_errors) {
    {
        const DiagnosticBag bag = analyze_source(
            "record Dup(Int a, Int a);\n"
            "record Dup(Int b);\n"
            "record Line(Int x, Int x);\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T009"), 3U);
        CHECK(any_message_contains(bag, "duplicate record component 'a' in record 'Dup'"));
        CHECK(any_message_contains(bag, "duplicate record 'Dup'"));
        CHECK(any_message_contains(bag, "duplicate record component 'x' in record 'Line'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "enum Pair {\n"
            "    One,\n"
            "    Two,\n"
            "}\n"
            "class Pair {\n"
            "}\n"
            "record Pair(Int x);\n"
            "interface Solo {\n"
            "}\n"
            "record Solo(Int x);\n"
            "Void main() {\n"
            "}\n");
        // enum Pair conflicts with class Pair and record Pair; record Solo
        // conflicts with interface Solo.
        CHECK_EQ(count_code(bag, "T009"), 3U);
        CHECK(any_message_contains(bag, "class 'Pair' conflicts with enum 'Pair'"));
        CHECK(any_message_contains(bag, "record 'Pair' conflicts with enum 'Pair'"));
        CHECK(any_message_contains(bag, "record 'Solo' conflicts with interface 'Solo'"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "record Bad(Int x, Nope y);\n"
            "record BadVoid(Void v);\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T003"), 1U);
        CHECK_EQ(count_code(bag, "T013"), 1U);
        CHECK(any_message_contains(bag, "unknown type 'Nope'"));
        CHECK(any_message_contains(bag, "type Void is only allowed as a function return type"));
    }
}

TEST_CASE(vm_records_structure_equality_and_printing) {
    const RunResult result = run_source(
        "record Point(Int x, Int y);\n"
        "record Line(Point start, Point end);\n"
        "record Labeled(String label, Point at);\n"
        "String show(Line line) {\n"
        "    return \"line={line}\";\n"
        "}\n"
        "Void main() {\n"
        "    Point p = Point(1, 2);\n"
        "    Point q = Point(1, 2);\n"
        "    Point r = Point(3, 4);\n"
        "    println(p);\n"
        "    println(\"p={p}, x={p.x}, y={p.y}\");\n"
        "    println(p == q);\n"
        "    println(p != r);\n"
        "    println(p == r);\n"
        "    Line line = Line(p, r);\n"
        "    println(line);\n"
        "    println(show(line));\n"
        "    println(line.start == Point(1, 2));\n"
        "    println(Line(Point(1, 2), Point(3, 4)) == line);\n"
        "    List<Point> points = [Point(0, 0), p, r];\n"
        "    for (Point item in points) {\n"
        "        println(\"point {item}\");\n"
        "    }\n"
        "    Labeled labeled = Labeled(\"home\", p);\n"
        "    println(labeled);\n"
        "    println(\"{labeled}\");\n"
        "    println(labeled == Labeled(\"home\", Point(1, 2)));\n"
        "}\n");
    if (!result.compiled) {
        for (const Diagnostic& diagnostic : result.diagnostics) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("Point(1, 2)\n"
                         "p=Point(1, 2), x=1, y=2\n"
                         "true\n"
                         "true\n"
                         "false\n"
                         "Line(Point(1, 2), Point(3, 4))\n"
                         "line=Line(Point(1, 2), Point(3, 4))\n"
                         "true\n"
                         "true\n"
                         "point Point(0, 0)\n"
                         "point Point(1, 2)\n"
                         "point Point(3, 4)\n"
                         "Labeled(home, Point(1, 2))\n"
                         "Labeled(home, Point(1, 2))\n"
                         "true\n"));
}
