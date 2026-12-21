#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "format/bytecode_codec.hpp"
#include "front/ast.hpp"
#include "front/lexer.hpp"
#include "front/parser.hpp"
#include "vm/vm.hpp"

#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace vela;
using namespace vela_test;

namespace {

struct Parsed {
    Program program;
    DiagnosticBag diagnostics;
};

Parsed parse_source(const std::string& source) {
    DiagnosticBag bag;
    Lexer lexer(0, source, bag);
    std::vector<Token> tokens = lexer.tokenize();
    Parser parser(tokens, bag);
    Program program = parser.parse_program();
    return Parsed{std::move(program), std::move(bag)};
}

void dump_diagnostics(const DiagnosticBag& bag) {
    for (const Diagnostic& diagnostic : bag.all()) {
        std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
    }
}

void dump_diagnostics(const std::vector<Diagnostic>& diagnostics) {
    for (const Diagnostic& diagnostic : diagnostics) {
        std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
    }
}

RunResult run_units(std::vector<std::pair<std::string, std::string>> files,
                    std::size_t entry = 0) {
    SourceManager sources;
    DiagnosticBag bag;
    std::vector<CompilationUnit> units;
    for (const auto& [name, text] : files) {
        const FileId file = sources.add(name, text);
        Lexer lexer(file, sources.get(file).text, bag);
        std::vector<Token> tokens = lexer.tokenize();
        if (bag.has_errors()) {
            break;
        }
        Parser parser(tokens, bag);
        Program program = parser.parse_program();
        units.push_back(CompilationUnit{file, std::move(program)});
        if (bag.has_errors()) {
            break;
        }
    }
    RunResult result;
    if (bag.has_errors()) {
        result.diagnostics = bag.all();
        return result;
    }
    CompiledProgram compiled = compile_units(sources, units, entry, bag, true);
    result.diagnostics = bag.all();
    if (!compiled.ok()) {
        return result;
    }
    std::ostringstream output;
    Vm vm(*compiled.bytecode, output);
    auto run = vm.run();
    result.output = output.str();
    if (!run) {
        result.runtime_error = true;
        result.error_code = run.error().code;
        result.error_message = run.error().message;
    } else {
        result.compiled = true;
    }
    return result;
}

const char* kGradeSource = R"(
sealed interface Shape permits Circle, Rect {
    Int size();
}

class Circle(final Int radius) implements Shape {
    Int size() { return radius; }
}

class Rect(final Int width, final Int height) implements Shape {
    Int size() { return width * height; }
}

enum Color {
    Red,
    Blue,
}

String shapeName(Shape shape) {
    return match (shape) {
        Circle c if c.radius > 10 => "big:{c.radius}",
        Circle c => "circle:{c.radius}",
        Rect r if r.width == r.height => "square:{r.width}",
        Rect r => "rect:{r.width}x{r.height}",
    };
}

String colorName(Color color, Bool flag) {
    return match (color) {
        Color.Red if flag => "red-flag",
        Color.Red => "red",
        Color.Blue => "blue",
    };
}

Int classify(Int n) {
    return match (n) {
        value if value > 10 => 1,
        value if value < 0 => -1,
        _ => 0,
    };
}

Void main() {
}
)";

} // namespace

TEST_CASE(parser_match_guards_present_and_optional) {
    const Parsed parsed = parse_source(
        "enum Color {\n"
        "    Red,\n"
        "}\n"
        "class Box(final Int value) {\n"
        "}\n"
        "String show(Color color, Box box, Bool flag) {\n"
        "    String a = match (color) {\n"
        "        Color.Red if flag => \"red\",\n"
        "        _ => \"other\",\n"
        "    };\n"
        "    String b = match (box) {\n"
        "        Box inner if inner.value > 0 && flag => \"box\",\n"
        "        _ => \"empty\",\n"
        "    };\n"
        "    String c = match (box) {\n"
        "        Box _ if flag => \"flagged\",\n"
        "        _ => \"plain\",\n"
        "    };\n"
        "    return a + b + c;\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    if (!parsed.diagnostics.empty()) {
        dump_diagnostics(parsed.diagnostics);
    }
    CHECK(parsed.diagnostics.empty());
    const FunctionDecl& show = parsed.program.functions[0];
    const auto& statements = show.body->statements;

    const auto& a_decl = static_cast<const VarDeclStmt&>(*statements[0]);
    const auto& a_match = static_cast<const MatchExpr&>(*a_decl.init);
    CHECK_EQ(a_match.arms.size(), 2U);
    CHECK_EQ(a_match.arms[0].pattern.kind, PatternKind::EnumValue);
    CHECK(a_match.arms[0].guard != nullptr);
    CHECK_EQ(a_match.arms[0].guard->kind, ExprKind::Name);
    CHECK(a_match.arms[0].guard->span.valid);
    CHECK(a_match.arms[0].guard->span.end > a_match.arms[0].guard->span.begin);
    CHECK(a_match.arms[1].guard == nullptr);

    const auto& b_decl = static_cast<const VarDeclStmt&>(*statements[1]);
    const auto& b_match = static_cast<const MatchExpr&>(*b_decl.init);
    CHECK_EQ(b_match.arms[0].pattern.kind, PatternKind::Type);
    CHECK(!b_match.arms[0].pattern.binding_name.empty());
    CHECK(b_match.arms[0].guard != nullptr);
    CHECK_EQ(b_match.arms[0].guard->kind, ExprKind::Binary);
    const auto& guard_binary = static_cast<const BinaryExpr&>(*b_match.arms[0].guard);
    CHECK_EQ(guard_binary.op, BinaryOp::And);
    CHECK_EQ(guard_binary.lhs->kind, ExprKind::Binary);
    CHECK(guard_binary.lhs->span.end > guard_binary.lhs->span.begin);

    const auto& c_decl = static_cast<const VarDeclStmt&>(*statements[2]);
    const auto& c_match = static_cast<const MatchExpr&>(*c_decl.init);
    CHECK_EQ(c_match.arms[0].pattern.kind, PatternKind::Type);
    CHECK_EQ(c_match.arms[0].pattern.binding_name, std::string("_"));
    CHECK(c_match.arms[0].guard != nullptr);
}

TEST_CASE(parser_match_guard_malformed_forms) {
    {
        const Parsed parsed = parse_source(
            "String f(Int n) {\n"
            "    return match (n) {\n"
            "        v if => \"x\",\n"
            "        _ => \"y\",\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P002"));
        CHECK(any_message_contains(parsed.diagnostics, "expected an expression"));
    }
    {
        const Parsed parsed = parse_source(
            "String f(Int n) {\n"
            "    return match (n) {\n"
            "        v if v > 0 \"x\",\n"
            "        _ => \"y\",\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P001"));
        CHECK(any_message_contains(parsed.diagnostics, "expected '=>' after the match pattern"));
    }
    {
        const Parsed parsed = parse_source(
            "String f(Int n, Bool flag) {\n"
            "    return match (n) {\n"
            "        if flag => \"x\",\n"
            "        _ => \"y\",\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK(has_diagnostic(parsed.diagnostics, "P002"));
    }
}

TEST_CASE(sema_match_guards_valid_programs) {
    const DiagnosticBag bag = analyze_source(kGradeSource);
    if (!bag.empty()) {
        dump_diagnostics(bag);
    }
    CHECK(bag.empty());

    const DiagnosticBag literals = analyze_source(
        "String f(Int n, String s, Bool flag) {\n"
        "    String a = match (n) {\n"
        "        0 if flag => \"zero\",\n"
        "        -1 if n < 0 => \"neg\",\n"
        "        other if other > 100 => \"big\",\n"
        "        _ => \"rest\",\n"
        "    };\n"
        "    String b = match (s) {\n"
        "        \"a\" if flag => \"A\",\n"
        "        s2 if s2 != \"\" => \"nonempty\",\n"
        "        _ => \"empty\",\n"
        "    };\n"
        "    String c = match (flag) {\n"
        "        true if flag => \"both\",\n"
        "        true => \"t\",\n"
        "        false => \"f\",\n"
        "    };\n"
        "    return a + b + c;\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    if (!literals.empty()) {
        dump_diagnostics(literals);
    }
    CHECK(literals.empty());
}

TEST_CASE(sema_match_guard_must_be_bool) {
    const DiagnosticBag bag = analyze_source(
        "Int f(Int n, String s, Bool flag) {\n"
        "    Int a = match (n) {\n"
        "        v if v => 1,\n"
        "        _ => 2,\n"
        "    };\n"
        "    Int b = match (s) {\n"
        "        x if x => 1,\n"
        "        _ => 2,\n"
        "    };\n"
        "    Int c = match (n) {\n"
        "        v if v + 1 => 1,\n"
        "        _ if flag => 2,\n"
        "        _ => 3,\n"
        "    };\n"
        "    return a + b + c;\n"
        "}\n"
        "Void main() {\n"
        "}\n");
    CHECK_EQ(count_code(bag, "T007"), 3U);
    CHECK(any_message_contains(bag, "match guard must be Bool, found Int"));
    CHECK(any_message_contains(bag, "match guard must be Bool, found String"));
}

TEST_CASE(sema_match_guards_do_not_count_for_exhaustiveness) {
    {
        const DiagnosticBag bag = analyze_source(
            "Int f(Int n) {\n"
            "    return match (n) {\n"
            "        _ if n > 0 => 1,\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK(has_diagnostic(bag, "T033"));
        CHECK(any_message_contains(bag, "add a wildcard '_' arm"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "Int f(Int n) {\n"
            "    return match (n) {\n"
            "        v if v > 0 => 1,\n"
            "        _ if n < 0 => 2,\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK(has_diagnostic(bag, "T033"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "Bool f(Bool b) {\n"
            "    return match (b) {\n"
            "        true if b => true,\n"
            "        false => false,\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK(has_diagnostic(bag, "T033"));
        CHECK(any_message_contains(bag, "missing true"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "enum Color {\n"
            "    Red,\n"
            "    Blue,\n"
            "}\n"
            "String f(Color c, Bool flag) {\n"
            "    return match (c) {\n"
            "        Color.Red if flag => \"r\",\n"
            "        Color.Blue => \"b\",\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK(has_diagnostic(bag, "T033"));
        CHECK(any_message_contains(bag, "missing Red"));
    }
    {
        const DiagnosticBag bag = analyze_source(
            "sealed interface Shape permits Circle, Rect {\n"
            "}\n"
            "class Circle(final Int radius) implements Shape {\n"
            "}\n"
            "class Rect(final Int width) implements Shape {\n"
            "}\n"
            "String f(Shape s) {\n"
            "    return match (s) {\n"
            "        Circle c if c.radius > 0 => \"c\",\n"
            "        Rect r => \"r\",\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK(has_diagnostic(bag, "T033"));
        CHECK(any_message_contains(bag, "missing Circle"));
    }
}

TEST_CASE(sema_match_guard_reachability_rules) {
    {
        // Guarded arms do not cover later arms.
        const DiagnosticBag bag = analyze_source(
            "sealed interface Shape permits Circle, Rect {\n"
            "}\n"
            "class Circle(final Int radius) implements Shape {\n"
            "}\n"
            "class Rect(final Int width) implements Shape {\n"
            "}\n"
            "String f(Shape s, Bool flag) {\n"
            "    return match (s) {\n"
            "        Circle c if c.radius > 0 => \"big\",\n"
            "        Circle c => \"circle\",\n"
            "        Rect r if r.width > 0 => \"wide\",\n"
            "        Rect r => \"rect\",\n"
            "    };\n"
            "}\n"
            "String g(Int n, Bool flag) {\n"
            "    return match (n) {\n"
            "        0 if flag => \"zero-g1\",\n"
            "        0 if flag => \"zero-g2\",\n"
            "        0 => \"zero\",\n"
            "        v if v > 1 => \"big\",\n"
            "        v => \"other\",\n"
            "    };\n"
            "}\n"
            "String h(Int n, Bool flag) {\n"
            "    return match (n) {\n"
            "        _ if flag => \"guarded\",\n"
            "        _ => \"fallback\",\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        if (!bag.empty()) {
            dump_diagnostics(bag);
        }
        CHECK_EQ(count_code(bag, "T032"), 0U);
    }
    {
        // Earlier unguarded coverage still makes later guarded arms unreachable.
        const DiagnosticBag bag = analyze_source(
            "enum Color {\n"
            "    Red,\n"
            "    Blue,\n"
            "}\n"
            "Int f(Int n, Bool flag) {\n"
            "    return match (n) {\n"
            "        0 => 1,\n"
            "        0 if flag => 2,\n"
            "        _ => 3,\n"
            "    };\n"
            "}\n"
            "Int g(Int n, Bool flag) {\n"
            "    return match (n) {\n"
            "        v => 1,\n"
            "        _ if flag => 2,\n"
            "    };\n"
            "}\n"
            "Int h(Color c, Bool flag) {\n"
            "    return match (c) {\n"
            "        Color.Red => 1,\n"
            "        Color.Red if flag => 2,\n"
            "        Color.Blue => 3,\n"
            "    };\n"
            "}\n"
            "Int k(Bool b) {\n"
            "    return match (b) {\n"
            "        true => 1,\n"
            "        false => 2,\n"
            "        _ if b => 3,\n"
            "        _ => 4,\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T032"), 5U);
    }
    {
        const DiagnosticBag bag = analyze_source(
            "sealed interface Shape permits Circle, Rect {\n"
            "}\n"
            "class Circle(final Int radius) implements Shape {\n"
            "}\n"
            "class Rect(final Int width) implements Shape {\n"
            "}\n"
            "String f(Shape s, Bool flag) {\n"
            "    return match (s) {\n"
            "        Circle c => \"circle\",\n"
            "        Circle c if c.radius > 0 => \"big\",\n"
            "        Rect r => \"rect\",\n"
            "        _ if flag => \"guarded-after-total\",\n"
            "    };\n"
            "}\n"
            "Void main() {\n"
            "}\n");
        CHECK_EQ(count_code(bag, "T032"), 2U);
    }
}

TEST_CASE(vm_match_guards_evaluate_and_fall_through) {
    const RunResult run = run_source(R"(
sealed interface Shape permits Circle, Rect {
    Int size();
}

class Circle(final Int radius) implements Shape {
    Int size() { return radius; }
}

class Rect(final Int width, final Int height) implements Shape {
    Int size() { return width * height; }
}

enum Color {
    Red,
    Blue,
}

class Tracker(final Bool allow) {
    Int guardCalls = 0;
    Int valueCalls = 0;

    Bool ok() {
        guardCalls = guardCalls + 1;
        return allow;
    }

    String pick(String value) {
        valueCalls = valueCalls + 1;
        return value;
    }
}

String shapeName(Shape shape) {
    return match (shape) {
        Circle c if c.radius > 10 => "big:{c.radius}",
        Circle c => "circle:{c.radius}",
        Rect r if r.width == r.height => "square:{r.width}",
        Rect r => "rect:{r.width}x{r.height}",
    };
}

String colorName(Color color, Bool flag) {
    return match (color) {
        Color.Red if flag => "red-flag",
        Color.Red => "red",
        Color.Blue => "blue",
    };
}

Int classify(Int n) {
    return match (n) {
        value if value > 10 => 1,
        value if value < 0 => -1,
        _ => 0,
    };
}

String guardedLiteral(Int n, Tracker t) {
    return match (n) {
        0 if t.ok() => t.pick("zero-first"),
        0 => t.pick("zero-second"),
        _ => t.pick("other"),
    };
}

String guardedCatchAll(Int n, Tracker t) {
    return match (n) {
        _ if t.ok() => t.pick("guarded:{n}"),
        _ => t.pick("fallback:{n}"),
    };
}

String guardedBinding(Int n, Tracker t) {
    return match (n) {
        value if value > 5 && t.ok() => t.pick("binding:{value}"),
        other => t.pick("fallback:{other}"),
    };
}

Void main() {
    println(classify(15));
    println(classify(-2));
    println(classify(7));
    println(shapeName(Circle(12)));
    println(shapeName(Circle(3)));
    println(shapeName(Rect(4, 4)));
    println(shapeName(Rect(2, 5)));
    println(colorName(Color.Red, true));
    println(colorName(Color.Red, false));
    println(colorName(Color.Blue, true));

    Tracker t = Tracker(false);
    println(guardedLiteral(0, t));
    println("t=1:{t.guardCalls}/{t.valueCalls}");
    Tracker t2 = Tracker(true);
    println(guardedLiteral(0, t2));
    println("t2={t2.guardCalls}/{t2.valueCalls}");
    Tracker t3 = Tracker(true);
    println(guardedLiteral(5, t3));
    println("t3={t3.guardCalls}/{t3.valueCalls}");

    Tracker t4 = Tracker(false);
    println(guardedCatchAll(9, t4));
    println("t4={t4.guardCalls}/{t4.valueCalls}");
    Tracker t5 = Tracker(true);
    println(guardedCatchAll(9, t5));
    println("t5={t5.guardCalls}/{t5.valueCalls}");

    Tracker t6 = Tracker(false);
    println(guardedBinding(8, t6));
    println("t6={t6.guardCalls}/{t6.valueCalls}");
    Tracker t7 = Tracker(true);
    println(guardedBinding(8, t7));
    println("t7={t7.guardCalls}/{t7.valueCalls}");
    Tracker t8 = Tracker(true);
    println(guardedBinding(2, t8));
    println("t8={t8.guardCalls}/{t8.valueCalls}");
}
)");
    if (!run.compiled && !run.runtime_error) {
        dump_diagnostics(run.diagnostics);
    }
    CHECK(run.compiled);
    CHECK(!run.runtime_error);
    CHECK_EQ(run.output,
             std::string("1\n"
                         "-1\n"
                         "0\n"
                         "big:12\n"
                         "circle:3\n"
                         "square:4\n"
                         "rect:2x5\n"
                         "red-flag\n"
                         "red\n"
                         "blue\n"
                         "zero-second\n"
                         "t=1:1/1\n"
                         "zero-first\n"
                         "t2=1/1\n"
                         "other\n"
                         "t3=0/1\n"
                         "fallback:9\n"
                         "t4=1/1\n"
                         "guarded:9\n"
                         "t5=1/1\n"
                         "fallback:8\n"
                         "t6=1/1\n"
                         "binding:8\n"
                         "t7=1/1\n"
                         "fallback:2\n"
                         "t8=0/1\n"));
}

TEST_CASE(vm_match_guard_short_circuit_and_scrutinee_once) {
    const RunResult run = run_source(R"(
class Counter {
    Int guardCalls = 0;
    Int valueCalls = 0;
    Int scrutineeCalls = 0;

    Bool ok() {
        guardCalls = guardCalls + 1;
        return false;
    }

    Int next() {
        scrutineeCalls = scrutineeCalls + 1;
        return 7;
    }

    String pick() {
        valueCalls = valueCalls + 1;
        return "picked";
    }
}

Int nested(Int n, Bool flag) {
    return match (n) {
        v if (match (v) { 7 if flag => true, _ => false }) => 1,
        v if v == 7 => 2,
        _ => 3,
    };
}

Void main() {
    Counter c = Counter();
    String r = match (c.next()) {
        7 if c.ok() && c.pick() == "picked" => "guarded",
        7 => "plain",
        _ => "other",
    };
    println("{r} {c.scrutineeCalls} {c.guardCalls} {c.valueCalls}");
    println(nested(7, false));
    println(nested(7, true));
    println(nested(1, true));
}
)");
    if (!run.compiled && !run.runtime_error) {
        dump_diagnostics(run.diagnostics);
    }
    CHECK(run.compiled);
    CHECK(!run.runtime_error);
    CHECK_EQ(run.output, std::string("plain 1 1 0\n2\n1\n3\n"));
}

TEST_CASE(vm_match_guards_with_type_tests_and_as) {
    const RunResult run = run_source(R"(
interface Named {
    String label();
}

class Base(final Int value) {
}

class Child(Int value, final String tag) extends Base(value) implements Named {
    String label() { return "child:{tag}"; }
}

String describe(Base base) {
    return match (base) {
        Child c if (c is Named) && (c as Child).tag == "special" => "special:{c.label()}",
        Child c if c.value > 10 => "big-child:{c.tag}",
        Child c => "child:{c.tag}",
        _ => "base:{base.value}",
    };
}

Void main() {
    println(describe(Child(5, "special")));
    println(describe(Child(20, "plain")));
    println(describe(Child(5, "plain")));
    println(describe(Base(20)));
}
)");
    if (!run.compiled && !run.runtime_error) {
        dump_diagnostics(run.diagnostics);
    }
    CHECK(run.compiled);
    CHECK(!run.runtime_error);
    CHECK_EQ(run.output, std::string("special:child:special\n"
                                     "big-child:plain\n"
                                     "child:plain\n"
                                     "base:20\n"));
}

TEST_CASE(vm_match_guards_across_packages) {
    const RunResult result = run_units(
        {
            {"base.vela",
             "package p.base;\n"
             "public enum Level {\n"
             "    Low,\n"
             "    High,\n"
             "}\n"
             "public class Box(final Int value) {\n"
             "}\n"
             "public Bool isBig(Int n) {\n"
             "    return n > 10;\n"
             "}\n"},
            {"main.vela",
             "package p.main;\n"
             "import p.base.Level;\n"
             "import p.base.Box;\n"
             "import p.base.isBig;\n"
             "String classify(Int n) {\n"
             "    return match (n) {\n"
             "        v if isBig(v) => \"big:{v}\",\n"
             "        _ => \"small:{n}\",\n"
             "    };\n"
             "}\n"
             "String boxName(Box b) {\n"
             "    return match (b) {\n"
             "        Box inner if isBig(inner.value) => \"big box\",\n"
             "        _ => \"small box\",\n"
             "    };\n"
             "}\n"
             "String levelName(Level l) {\n"
             "    return match (l) {\n"
             "        Level.High if isBig(20) => \"high\",\n"
             "        Level.Low => \"low\",\n"
             "        Level.High => \"high-fallback\",\n"
             "    };\n"
             "}\n"
             "Void main() {\n"
             "    println(classify(15));\n"
             "    println(classify(3));\n"
             "    println(boxName(Box(20)));\n"
             "    println(boxName(Box(2)));\n"
             "    println(levelName(Level.Low));\n"
             "    println(levelName(Level.High));\n"
             "}\n"},
        },
        1);
    if (!result.compiled && !result.runtime_error) {
        dump_diagnostics(result.diagnostics);
    }
    CHECK(result.compiled);
    CHECK(!result.runtime_error);
    CHECK_EQ(result.output, std::string("big:15\n"
                                        "small:3\n"
                                         "big box\n"
                                         "small box\n"
                                         "low\n"
                                         "high\n"));
}

TEST_CASE(format_codec_round_trips_guarded_match) {
    const std::string source =
        "String classify(Int n, Bool flag) {\n"
        "    return match (n) {\n"
        "        v if flag && v > 10 => \"big:{v}\",\n"
        "        _ => \"small\",\n"
        "    };\n"
        "}\n"
        "Void main() {\n"
        "    println(classify(15, true));\n"
        "    println(classify(15, false));\n"
        "    println(classify(3, true));\n"
        "}\n";
    SourceManager sources;
    const FileId file = sources.add("guards.vela", source);
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, true);
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        dump_diagnostics(bag);
        return;
    }
    CompiledArtifact artifact;
    artifact.program = *compiled.bytecode;
    artifact.sources.push_back(SourceSnapshot{"guards.vela", sources.get(file).text});
    std::string encoded;
    std::string error;
    CHECK(encode_artifact(artifact, encoded, error));
    std::optional<CompiledArtifact> decoded = decode_artifact(encoded, error);
    CHECK(decoded.has_value());
    if (!decoded) {
        return;
    }
    std::ostringstream output;
    Vm vm(decoded->program, output);
    auto run = vm.run();
    CHECK(run.has_value());
    CHECK_EQ(output.str(), std::string("big:15\nsmall\nsmall\n"));
}

TEST_CASE(vm_match_guards_stack_balanced_when_all_guards_fail) {
    const RunResult run = run_source(R"(
Int pick(Int n, Bool flag, Bool allowCatchAll) {
    return match (n) {
        _ if flag && allowCatchAll => 100,
        v if flag && v > 0 => 200,
        0 if flag => 300,
        _ => 400,
    };
}

Void main() {
    println(pick(0, false, false));
    println(pick(5, false, false));
    println(pick(0, true, false));
    println(pick(5, true, false));
    println(pick(9, true, true));
    println(pick(9, true, false));
}
)");
    if (!run.compiled && !run.runtime_error) {
        dump_diagnostics(run.diagnostics);
    }
    CHECK(run.compiled);
    CHECK(!run.runtime_error);
    CHECK_EQ(run.output, std::string("400\n400\n300\n200\n100\n200\n"));
}
