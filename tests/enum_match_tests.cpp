#include "test_framework.hpp"
#include "test_helpers.hpp"

#include <string>

using namespace vela;
using namespace vela_test;

TEST_CASE(sema_enums_and_match_accept_valid_program) {
    const DiagnosticBag bag = analyze_source(
        "enum Color {\n"
        "    Red,\n"
        "    Green,\n"
        "    Blue,\n"
        "}\n"
        "class Palette(final Color first, Color second) {\n"
        "    Color favorite = Color.Blue;\n"
        "    Color cycle(Color fallback) {\n"
        "        return match (second) {\n"
        "            Color.Red => Color.Green,\n"
        "            Color.Green => Color.Blue,\n"
        "            Color.Blue => fallback,\n"
        "        };\n"
        "    }\n"
        "}\n"
        "String colorName(Color c) {\n"
        "    return match (c) {\n"
        "        Color.Red => \"red\",\n"
        "        Color.Green => \"green\",\n"
        "        Color.Blue => \"blue\",\n"
        "    };\n"
        "}\n"
        "String classify(Int n) {\n"
        "    return match (n) {\n"
        "        0 => \"zero\",\n"
        "        1 => \"one\",\n"
        "        -1 => \"minus one\",\n"
        "        _ => \"many\",\n"
        "    };\n"
        "}\n"
        "Bool flip(Bool value) {\n"
        "    return match (value) {\n"
        "        true => false,\n"
        "        false => true,\n"
        "    };\n"
        "}\n"
        "Void main() {\n"
        "    Color c = Color.Red;\n"
        "    println(\"{c} {colorName(Color.Green)} {classify(7)} {flip(true)}\");\n"
        "    Palette p = Palette(Color.Red, Color.Blue);\n"
        "    println(p.cycle(Color.Green));\n"
        "}\n");
    CHECK(bag.empty());
}

TEST_CASE(sema_enums_and_match_errors) {
    const DiagnosticBag bag = analyze_source(
        "enum Color {\n"
        "    Red,\n"
        "    Red,\n"
        "    Green,\n"
        "}\n"
        "class P(final Int x) {\n"
        "}\n"
        "String missing(Color c) {\n"
        "    return match (c) {\n"
        "        Color.Red => \"r\",\n"
        "    };\n"
        "}\n"
        "Int nonExhaustiveBool(Bool b) {\n"
        "    return match (b) {\n"
        "        true => 1,\n"
        "    };\n"
        "}\n"
        "Int noWildcard(Int n) {\n"
        "    return match (n) {\n"
        "        1 => 1,\n"
        "        2 => 2,\n"
        "    };\n"
        "}\n"
        "String badPattern(Color c) {\n"
        "    return match (c) {\n"
        "        1 => \"int\",\n"
        "        _ => \"x\",\n"
        "    };\n"
        "}\n"
        "String mismatch(Int n) {\n"
        "    return match (n) {\n"
        "        1 => \"one\",\n"
        "        _ => 2,\n"
        "    };\n"
        "}\n"
        "Int badScrutinee(List<Int> xs) {\n"
        "    return match (xs) {\n"
        "        _ => 1,\n"
        "    };\n"
        "}\n"
        "Void main() {\n"
        "    Color c = Color.Purple;\n"
        "    Int x = match (Color.Red) {\n"
        "        Color.Red => 1,\n"
        "        Color.Red => 2,\n"
        "        _ => 3,\n"
        "    };\n"
        "    String unknown = match (c) {\n"
        "        Nope.Red => \"x\",\n"
        "        Color.Nope => \"y\",\n"
        "        _ => \"z\",\n"
        "    };\n"
        "    match (1) {\n"
        "        _ => println(\"wild\"),\n"
        "        1 => println(\"dead\"),\n"
        "    };\n"
        "    Color e = Color.Green;\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T009"), 1U);
    CHECK_EQ(count_code(bag, "T033"), 3U);
    CHECK_EQ(count_code(bag, "T032"), 5U);
    CHECK_EQ(count_code(bag, "T001"), 1U);
    CHECK_EQ(count_code(bag, "T031"), 1U);
    CHECK_EQ(count_code(bag, "T023"), 1U);
    CHECK(any_message_contains(bag, "duplicate enum value 'Red' in enum 'Color'"));
    CHECK(any_message_contains(bag, "non-exhaustive match on 'Color': missing Green"));
    CHECK(any_message_contains(bag, "non-exhaustive match on Bool: missing false"));
    CHECK(any_message_contains(bag, "non-exhaustive match on Int: add a wildcard '_' arm"));
    CHECK(any_message_contains(bag, "match pattern of type Int does not match scrutinee type Color"));
    CHECK(any_message_contains(bag, "match arm type mismatch: expected String, found Int"));
    CHECK(any_message_contains(bag, "cannot match on a value of type List<Int>"));
    CHECK(any_message_contains(bag, "enum 'Color' has no value 'Purple'"));
    CHECK(any_message_contains(bag, "unreachable match arm"));
    CHECK(any_message_contains(bag, "unknown enum 'Nope' in match pattern"));
    CHECK(any_message_contains(bag, "enum 'Color' has no value 'Nope'"));
}

TEST_CASE(sema_enum_type_and_name_errors) {
    const DiagnosticBag bag = analyze_source(
        "enum Color {\n"
        "    Red,\n"
        "    Green,\n"
        "}\n"
        "class Color {\n"
        "}\n"
        "interface Mood {\n"
        "}\n"
        "Void main() {\n"
        "    Color c = \"red\";\n"
        "    Int n = Color.Red;\n"
        "    Color bad = Color.Blue;\n"
        "    println(Color.Red + 1);\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T009"), 1U);
    CHECK_EQ(count_code(bag, "T001"), 2U);
    CHECK_EQ(count_code(bag, "T023"), 1U);
    CHECK_EQ(count_code(bag, "T005"), 1U);
    CHECK(any_message_contains(bag, "class 'Color' conflicts with enum 'Color'"));
    CHECK(any_message_contains(bag, "type mismatch: expected Color, found String"));
    CHECK(any_message_contains(bag, "type mismatch: expected Int, found Color"));
    CHECK(any_message_contains(bag, "enum 'Color' has no value 'Blue'"));
    CHECK(any_message_contains(bag, "operator '+' expects two Ints or two Strings, found Color and Int"));
}

TEST_CASE(vm_enums_and_match) {
    const RunResult result = run_source(
        "enum Color {\n"
        "    Red,\n"
        "    Green,\n"
        "    Blue,\n"
        "}\n"
        "enum Planet {\n"
        "    Mercury,\n"
        "    Venus,\n"
        "}\n"
        "class Palette(final Color first, Color second) {\n"
        "    Color favorite = Color.Blue;\n"
        "    String describe() {\n"
        "        return \"{first}/{second}/{favorite}\";\n"
        "    }\n"
        "}\n"
        "String colorName(Color c) {\n"
        "    return match (c) {\n"
        "        Color.Red => \"red\",\n"
        "        Color.Green => \"green\",\n"
        "        Color.Blue => \"blue\",\n"
        "    };\n"
        "}\n"
        "String classify(Int n) {\n"
        "    return match (n) {\n"
        "        0 => \"zero\",\n"
        "        1 => \"one\",\n"
        "        -1 => \"minus one\",\n"
        "        _ => \"many\",\n"
        "    };\n"
        "}\n"
        "Bool flip(Bool value) {\n"
        "    return match (value) {\n"
        "        true => false,\n"
        "        false => true,\n"
        "    };\n"
        "}\n"
        "String word(String s) {\n"
        "    return match (s) {\n"
        "        \"hi\" => \"hello\",\n"
        "        \"bye\" => \"goodbye\",\n"
        "        _ => \"other\",\n"
        "    };\n"
        "}\n"
        "Void main() {\n"
        "    Color c = Color.Red;\n"
        "    println(c);\n"
        "    println(\"{colorName(Color.Green)} {c} {Planet.Venus}\");\n"
        "    println(c == Color.Red);\n"
        "    println(c != Color.Blue);\n"
        "    List<Color> colors = [Color.Red, Color.Green, Color.Blue];\n"
        "    for (Color item in colors) {\n"
        "        println(\"{item}={colorName(item)}\");\n"
        "    }\n"
        "    println(classify(0));\n"
        "    println(classify(1));\n"
        "    println(classify(-1));\n"
        "    println(classify(42));\n"
        "    println(flip(true));\n"
        "    println(flip(false));\n"
        "    println(word(\"hi\"));\n"
        "    println(word(\"bye\"));\n"
        "    println(word(\"???\"));\n"
        "    Palette p = Palette(Color.Red, Color.Green);\n"
        "    p.second = Color.Blue;\n"
        "    println(p.describe());\n"
        "    println(match (1) {\n"
        "        1 => \"one\",\n"
        "        _ => \"other\",\n"
        "    });\n"
        "    match (Color.Green) {\n"
        "        Color.Red => println(\"r\"),\n"
        "        Color.Green => println(\"g\"),\n"
        "        Color.Blue => println(\"b\"),\n"
        "    };\n"
        "}\n");
    if (!result.compiled) {
        for (const Diagnostic& diagnostic : result.diagnostics) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output,
             std::string("Color.Red\n"
                         "green Color.Red Planet.Venus\n"
                         "true\n"
                         "true\n"
                         "Color.Red=red\n"
                         "Color.Green=green\n"
                         "Color.Blue=blue\n"
                         "zero\n"
                         "one\n"
                         "minus one\n"
                         "many\n"
                         "false\n"
                         "true\n"
                         "hello\n"
                         "goodbye\n"
                         "other\n"
                         "Color.Red/Color.Blue/Color.Blue\n"
                         "one\n"
                         "g\n"));
}
