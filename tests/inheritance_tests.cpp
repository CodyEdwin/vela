#include "test_framework.hpp"
#include "test_helpers.hpp"

#include <string>

using namespace vela;
using namespace vela_test;

TEST_CASE(sema_inheritance_accepts_valid_program) {
    const DiagnosticBag bag = analyze_source(
        "interface Named {\n"
        "    String name();\n"
        "}\n"
        "class Animal(final String name) implements Named {\n"
        "    final Int doubled = len(name) * 2;\n"
        "    String name() {\n"
        "        return name;\n"
        "    }\n"
        "    String speak() {\n"
        "        return \"...\";\n"
        "    }\n"
        "    String describe() {\n"
        "        return \"{name}: {speak()}\";\n"
        "    }\n"
        "}\n"
        "class Dog(String name, final String breed) extends Animal(name) {\n"
        "    String speak() {\n"
        "        return \"woof\";\n"
        "    }\n"
        "    String info() {\n"
        "        return \"{describe()} ({breed})\";\n"
        "    }\n"
        "}\n"
        "class Puppy(String name, final Int age) extends Dog(name, \"mixed\") {\n"
        "    String speak() {\n"
        "        return \"yip\";\n"
        "    }\n"
        "}\n"
        "Void main() {\n"
        "    Named n = Puppy(\"Tiny\", 1);\n"
        "    println(n.name());\n"
        "    List<Animal> animals = [Animal(\"A\"), Dog(\"Rex\", \"lab\"), Puppy(\"Tiny\", 1)];\n"
        "    for (Animal a in animals) {\n"
        "        println(a.describe());\n"
        "    }\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(sema_inheritance_hierarchy_errors) {
    const DiagnosticBag bag = analyze_source(
        "class P(final Int x) {\n"
        "}\n"
        "class C extends Nope {\n"
        "}\n"
        "interface I {\n"
        "    Void ping();\n"
        "}\n"
        "class D extends I {\n"
        "}\n"
        "class Self extends Self {\n"
        "}\n"
        "class A extends B {\n"
        "}\n"
        "class B extends A {\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T029"), 4U);
    CHECK(any_message_contains(bag, "unknown parent class 'Nope'"));
    CHECK(any_message_contains(bag, "'I' is an interface, not a class; class 'D' cannot extend it"));
    CHECK(any_message_contains(bag, "class 'Self' cannot extend itself"));
    CHECK(any_message_contains(bag, "cyclic inheritance involving 'A'"));
}

TEST_CASE(sema_inheritance_constructor_and_override_errors) {
    const DiagnosticBag bag = analyze_source(
        "class P(final Int x) {\n"
        "}\n"
        "class NoArgs extends P {\n"
        "    final Int own = 1;\n"
        "}\n"
        "class BadArg extends P(\"x\") {\n"
        "    final Int own = 1;\n"
        "}\n"
        "class BadThis extends P(this) {\n"
        "}\n"
        "class Base(final Int x) {\n"
        "    Int f(Int x) {\n"
        "        return x;\n"
        "    }\n"
        "    Int g() {\n"
        "        return 1;\n"
        "    }\n"
        "}\n"
        "class OverrideOk extends Base(1) {\n"
        "    Int f(Int x) {\n"
        "        return x + 1;\n"
        "    }\n"
        "}\n"
        "class OverrideBad extends Base(1) {\n"
        "    Int f(String x) {\n"
        "        return 1;\n"
        "    }\n"
        "    String g() {\n"
        "        return \"x\";\n"
        "    }\n"
        "}\n"
        "Void main() {\n"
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
        "    String greet();\n"
        "}\n"
        "class Base(final String name) implements Greeter {\n"
        "    String greet() {\n"
        "        return \"hello {name}\";\n"
        "    }\n"
        "}\n"
        "class Child(String name) extends Base(name) {\n"
        "    final Int extra = 1;\n"
        "}\n"
        "class Hide(String name) extends Base(\"parent\") {\n"
        "    String both() {\n"
        "        return \"{name} / {greet()}\";\n"
        "    }\n"
        "}\n"
        "Void main() {\n"
        "    Greeter c = Child(\"kid\");\n"
        "    println(c.greet());\n"
        "    Hide h = Hide(\"child\");\n"
        "    println(h.both());\n"
        "    println(h.name);\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(vm_inheritance_virtual_dispatch_and_fields) {
    const RunResult result = run_source(
        "class Animal(final String name) {\n"
        "    String speak() {\n"
        "        return \"...\";\n"
        "    }\n"
        "    String describe() {\n"
        "        return \"{name}: {speak()}\";\n"
        "    }\n"
        "}\n"
        "class Dog(String name, final String breed) extends Animal(name) {\n"
        "    String speak() {\n"
        "        return \"woof\";\n"
        "    }\n"
        "    String info() {\n"
        "        return \"{describe()} ({breed})\";\n"
        "    }\n"
        "}\n"
        "class Puppy(String name, final Int age) extends Dog(name, \"mixed\") {\n"
        "    String speak() {\n"
        "        return \"yip\";\n"
        "    }\n"
        "}\n"
        "Void main() {\n"
        "    Animal a = Dog(\"Rex\", \"lab\");\n"
        "    println(a.speak());\n"
        "    println(a.describe());\n"
        "    Dog d = Dog(\"Rex\", \"lab\");\n"
        "    println(d.info());\n"
        "    println(d.name);\n"
        "    println(d.breed);\n"
        "    Puppy p = Puppy(\"Tiny\", 1);\n"
        "    println(p.describe());\n"
        "    println(p.info());\n"
        "    List<Animal> animals = [a, d, p];\n"
        "    for (Animal an in animals) {\n"
        "        println(an.speak());\n"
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
        "    String greet();\n"
        "}\n"
        "class Base(final String name) implements Greeter {\n"
        "    String greet() {\n"
        "        return \"hello {name}\";\n"
        "    }\n"
        "}\n"
        "class Hide(String name) extends Base(\"parent\") {\n"
        "    String both() {\n"
        "        return \"{name} / {greet()}\";\n"
        "    }\n"
        "}\n"
        "Void main() {\n"
        "    Hide h = Hide(\"child\");\n"
        "    println(h.both());\n"
        "    println(h.name);\n"
        "    Base as_base = h;\n"
        "    println(as_base.name);\n"
        "    Greeter as_greeter = h;\n"
        "    println(as_greeter.greet());\n"
        "}\n");
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output, std::string("child / hello parent\nchild\nparent\nhello parent\n"));
}

TEST_CASE(vm_inheritance_constructor_order) {
    const RunResult result = run_source(
        "Int log(String label, Int value) {\n"
        "    println(\"{label}={value}\");\n"
        "    return value;\n"
        "}\n"
        "Int make(String label, Int value) {\n"
        "    println(\"arg {label}\");\n"
        "    return value;\n"
        "}\n"
        "class Base(final Int x) {\n"
        "    final Int doubled = x * 2;\n"
        "    final Int shown = log(\"base field\", doubled);\n"
        "}\n"
        "class Child extends Base(make(\"parent arg\", 3)) {\n"
        "    final Int child_field = log(\"child field\", x + 1);\n"
        "    final Int child_second = log(\"child second\", child_field + 1);\n"
        "}\n"
        "Void main() {\n"
        "    Child c = Child();\n"
        "    println(\"{c.x} {c.doubled} {c.child_field} {c.child_second}\");\n"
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
