#include "test_framework.hpp"
#include "test_helpers.hpp"

#include <string>

using namespace vela;
using namespace vela_test;

TEST_CASE(sema_inheritance_accepts_valid_program) {
    const DiagnosticBag bag = analyze_source(
        "interface Named {\n"
        "    fun name() -> String\n"
        "}\n"
        "class Animal(val name: String) implements Named {\n"
        "    val doubled: Int = len(name) * 2\n"
        "    fun name() -> String {\n"
        "        return name\n"
        "    }\n"
        "    fun speak() -> String {\n"
        "        return \"...\"\n"
        "    }\n"
        "    fun describe() -> String {\n"
        "        return \"{name}: {speak()}\"\n"
        "    }\n"
        "}\n"
        "class Dog(name: String, val breed: String) extends Animal(name) {\n"
        "    fun speak() -> String {\n"
        "        return \"woof\"\n"
        "    }\n"
        "    fun info() -> String {\n"
        "        return \"{describe()} ({breed})\"\n"
        "    }\n"
        "}\n"
        "class Puppy(name: String, val age: Int) extends Dog(name, \"mixed\") {\n"
        "    fun speak() -> String {\n"
        "        return \"yip\"\n"
        "    }\n"
        "}\n"
        "fun main() {\n"
        "    val n: Named = Puppy(\"Tiny\", 1)\n"
        "    println(n.name())\n"
        "    val animals: List<Animal> = [Animal(\"A\"), Dog(\"Rex\", \"lab\"), Puppy(\"Tiny\", 1)]\n"
        "    for (a in animals) {\n"
        "        println(a.describe())\n"
        "    }\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(sema_inheritance_hierarchy_errors) {
    const DiagnosticBag bag = analyze_source(
        "class P(val x: Int) {\n"
        "}\n"
        "class C extends Nope {\n"
        "}\n"
        "interface I {\n"
        "    fun ping()\n"
        "}\n"
        "class D extends I {\n"
        "}\n"
        "class Self extends Self {\n"
        "}\n"
        "class A extends B {\n"
        "}\n"
        "class B extends A {\n"
        "}\n"
        "fun main() {\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T029"), 4U);
    CHECK(any_message_contains(bag, "unknown parent class 'Nope'"));
    CHECK(any_message_contains(bag, "'I' is an interface, not a class; class 'D' cannot extend it"));
    CHECK(any_message_contains(bag, "class 'Self' cannot extend itself"));
    CHECK(any_message_contains(bag, "cyclic inheritance involving 'A'"));
}

TEST_CASE(sema_inheritance_constructor_and_override_errors) {
    const DiagnosticBag bag = analyze_source(
        "class P(val x: Int) {\n"
        "}\n"
        "class NoArgs extends P {\n"
        "    val own: Int = 1\n"
        "}\n"
        "class BadArg extends P(\"x\") {\n"
        "    val own: Int = 1\n"
        "}\n"
        "class BadThis extends P(this) {\n"
        "}\n"
        "class Base(val x: Int) {\n"
        "    fun f(x: Int) -> Int {\n"
        "        return x\n"
        "    }\n"
        "    fun g() -> Int {\n"
        "        return 1\n"
        "    }\n"
        "}\n"
        "class OverrideOk extends Base(1) {\n"
        "    fun f(x: Int) -> Int {\n"
        "        return x + 1\n"
        "    }\n"
        "}\n"
        "class OverrideBad extends Base(1) {\n"
        "    fun f(x: String) -> Int {\n"
        "        return 1\n"
        "    }\n"
        "    fun g() -> String {\n"
        "        return \"x\"\n"
        "    }\n"
        "}\n"
        "fun main() {\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T004"), 1U);
    CHECK_EQ(count_code(bag, "T001"), 1U);
    CHECK_EQ(count_code(bag, "T021"), 1U);
    CHECK_EQ(count_code(bag, "T030"), 2U);
    CHECK(any_message_contains(bag, "parent constructor 'P' expects 1 argument, found 0"));
    CHECK(any_message_contains(bag, "parent constructor argument 1 of 'P' expects Int, found String"));
    CHECK(any_message_contains(bag, "'this' cannot be used in a parent constructor call"));
    CHECK(any_message_contains(bag, "method 'OverrideBad.f' overrides 'Base.f' with an incompatible signature"));
    CHECK(any_message_contains(bag, "method 'OverrideBad.g' overrides 'Base.g' with an incompatible signature"));
}

TEST_CASE(sema_inheritance_interface_and_field_hiding) {
    const DiagnosticBag bag = analyze_source(
        "interface Greeter {\n"
        "    fun greet() -> String\n"
        "}\n"
        "class Base(val name: String) implements Greeter {\n"
        "    fun greet() -> String {\n"
        "        return \"hello {name}\"\n"
        "    }\n"
        "}\n"
        "class Child(name: String) extends Base(name) {\n"
        "    val extra: Int = 1\n"
        "}\n"
        "class Hide(val name: String) extends Base(\"parent\") {\n"
        "    fun both() -> String {\n"
        "        return \"{name} / {greet()}\"\n"
        "    }\n"
        "}\n"
        "fun main() {\n"
        "    val c: Greeter = Child(\"kid\")\n"
        "    println(c.greet())\n"
        "    val h = Hide(\"child\")\n"
        "    println(h.both())\n"
        "    println(h.name)\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(vm_inheritance_virtual_dispatch_and_fields) {
    const RunResult result = run_source(
        "class Animal(val name: String) {\n"
        "    fun speak() -> String {\n"
        "        return \"...\"\n"
        "    }\n"
        "    fun describe() -> String {\n"
        "        return \"{name}: {speak()}\"\n"
        "    }\n"
        "}\n"
        "class Dog(name: String, val breed: String) extends Animal(name) {\n"
        "    fun speak() -> String {\n"
        "        return \"woof\"\n"
        "    }\n"
        "    fun info() -> String {\n"
        "        return \"{describe()} ({breed})\"\n"
        "    }\n"
        "}\n"
        "class Puppy(name: String, val age: Int) extends Dog(name, \"mixed\") {\n"
        "    fun speak() -> String {\n"
        "        return \"yip\"\n"
        "    }\n"
        "}\n"
        "fun main() {\n"
        "    val a: Animal = Dog(\"Rex\", \"lab\")\n"
        "    println(a.speak())\n"
        "    println(a.describe())\n"
        "    val d = Dog(\"Rex\", \"lab\")\n"
        "    println(d.info())\n"
        "    println(d.name)\n"
        "    println(d.breed)\n"
        "    val p = Puppy(\"Tiny\", 1)\n"
        "    println(p.describe())\n"
        "    println(p.info())\n"
        "    val animals: List<Animal> = [a, d, p]\n"
        "    for (an in animals) {\n"
        "        println(an.speak())\n"
        "    }\n"
        "}\n");
    if (!result.compiled) {
        for (const Diagnostic& diagnostic : result.diagnostics) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("woof\n"
                         "Rex: woof\n"
                         "Rex: woof (lab)\n"
                         "Rex\n"
                         "lab\n"
                         "Tiny: yip\n"
                         "Tiny: yip (mixed)\n"
                         "woof\n"
                         "woof\n"
                         "yip\n"));
}

TEST_CASE(vm_inheritance_field_hiding) {
    const RunResult result = run_source(
        "interface Greeter {\n"
        "    fun greet() -> String\n"
        "}\n"
        "class Base(val name: String) implements Greeter {\n"
        "    fun greet() -> String {\n"
        "        return \"hello {name}\"\n"
        "    }\n"
        "}\n"
        "class Hide(val name: String) extends Base(\"parent\") {\n"
        "    fun both() -> String {\n"
        "        return \"{name} / {greet()}\"\n"
        "    }\n"
        "}\n"
        "fun main() {\n"
        "    val h = Hide(\"child\")\n"
        "    println(h.both())\n"
        "    println(h.name)\n"
        "    val as_base: Base = h\n"
        "    println(as_base.name)\n"
        "    val as_greeter: Greeter = h\n"
        "    println(as_greeter.greet())\n"
        "}\n");
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output, std::string("child / hello parent\nchild\nparent\nhello parent\n"));
}

TEST_CASE(vm_inheritance_constructor_order) {
    const RunResult result = run_source(
        "fun log(label: String, value: Int) -> Int {\n"
        "    println(\"{label}={value}\")\n"
        "    return value\n"
        "}\n"
        "fun make(label: String, value: Int) -> Int {\n"
        "    println(\"arg {label}\")\n"
        "    return value\n"
        "}\n"
        "class Base(val x: Int) {\n"
        "    val doubled: Int = x * 2\n"
        "    val shown: Int = log(\"base field\", doubled)\n"
        "}\n"
        "class Child extends Base(make(\"parent arg\", 3)) {\n"
        "    val child_field: Int = log(\"child field\", x + 1)\n"
        "    val child_second: Int = log(\"child second\", child_field + 1)\n"
        "}\n"
        "fun main() {\n"
        "    val c = Child()\n"
        "    println(\"{c.x} {c.doubled} {c.child_field} {c.child_second}\")\n"
        "}\n");
    if (!result.compiled) {
        for (const Diagnostic& diagnostic : result.diagnostics) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("arg parent arg\n"
                         "base field=6\n"
                         "child field=4\n"
                         "child second=5\n"
                         "3 6 4 5\n"));
}
