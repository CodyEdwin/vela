#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "middle/pipeline.hpp"
#include "middle/project.hpp"
#include "vm/vm.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace vela;
using namespace vela_test;

namespace {

namespace fs = std::filesystem;

class TempDir {
public:
    TempDir() {
        static int counter = 0;
        ++counter;
        root_ = fs::temp_directory_path() /
                ("vela-stdlib-test-" + std::to_string(counter));
        std::error_code ec;
        fs::remove_all(root_, ec);
        fs::create_directories(root_, ec);
    }

    ~TempDir() {
        std::error_code ec;
        fs::remove_all(root_, ec);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const fs::path& root() const { return root_; }

    fs::path write(const std::string& relative, const std::string& text) const {
        const fs::path path = root_ / relative;
        std::error_code ec;
        fs::create_directories(path.parent_path(), ec);
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << text;
        output.close();
        return path;
    }

private:
    fs::path root_;
};

void dump_diagnostics(const DiagnosticBag& bag) {
    for (const Diagnostic& diagnostic : bag.all()) {
        std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
    }
}

struct TestRun {
    bool passed = false;
    std::string output;
    std::string error_code;
    std::string error_message;
};

bool set_env_value(const char* name, const char* value) {
#ifdef _WIN32
    return _putenv_s(name, value) == 0;
#else
    return setenv(name, value, 1) == 0;
#endif
}

void clear_env_value(const char* name) {
#ifdef _WIN32
    (void)_putenv_s(name, "");
#else
    (void)unsetenv(name);
#endif
}

struct RunOutcome {
    bool ok = false;
    std::string output;
    std::string error_code;
    std::string error_message;
    std::vector<Diagnostic> diagnostics;
};

RunOutcome compile_and_run(const fs::path& entry, const std::vector<std::string>& classpath = {},
                           bool require_main = true) {
    RunOutcome outcome;
    SourceManager sources;
    DiagnosticBag bag;
    ProjectOptions options;
    options.entry_path = entry.string();
    options.classpath = classpath;
    options.require_main = require_main;
    ProjectResult project = compile_project(sources, options, bag);
    outcome.diagnostics = bag.all();
    if (project.io_error || !project.compiled.ok()) {
        return outcome;
    }
    std::ostringstream output;
    Vm vm(*project.compiled.bytecode, output);
    auto run = vm.run();
    outcome.output = output.str();
    if (!run) {
        outcome.error_code = run.error().code;
        outcome.error_message = run.error().message;
        return outcome;
    }
    outcome.ok = true;
    return outcome;
}

TestRun run_test(const BytecodeProgram& program, std::size_t index) {
    TestRun result;
    if (index >= program.tests.size()) {
        return result;
    }
    BytecodeProgram single = program;
    single.main_index = program.tests[index].function_index;
    std::ostringstream output;
    Vm vm(single, output);
    auto run = vm.run();
    result.output = output.str();
    if (!run) {
        result.error_code = run.error().code;
        result.error_message = run.error().message;
    } else {
        result.passed = true;
    }
    return result;
}

} // namespace

TEST_CASE(stdlib_math_helpers) {
    TempDir temp;
    const fs::path entry = temp.write("main.vela", R"(
import std.math.*;

Void main() {
    println("{abs(-7)} {abs(4)} {min(3, 9)} {max(3, 9)} {sign(-2)} {sign(0)} {sign(5)}");
    println("{clamp(12, 0, 10)} {clamp(-3, 0, 10)} {clamp(5, 0, 10)} {clamp(6, 10, 0)}");
    println("{gcd(48, 18)} {gcd(0, 9)} {gcd(0, 0)} {lcm(4, 6)} {lcm(0, 7)}");
    println("{pow(2, 10)} {pow(5, 0)} {pow(3, -2)}");
    println(checkedDiv(17, 5));
    println(checkedDiv(17, 0));
    println(checkedPow(3, 4));
    println(checkedPow(3, -1));
}
)");
    RunOutcome result = compile_and_run(entry);
    if (!result.ok) {
        dump_diagnostics(DiagnosticBag{});
    }
    CHECK(result.ok);
    CHECK_EQ(result.output,
             std::string("7 4 3 9 -1 0 1\n"
                         "10 0 5 6\n"
                         "6 9 0 12 0\n"
                         "1024 1 0\n"
                         "Ok(3)\n"
                         "Err(division by zero)\n"
                         "Ok(81)\n"
                         "Err(negative exponent)\n"));
}

TEST_CASE(stdlib_collections_and_strings) {
    TempDir temp;
    const fs::path entry = temp.write("main.vela", R"(
import std.collections.*;
import std.strings.*;

Void main() {
    List<Int> values = range(1, 6);
    println("{values} {sumInts(values)} {indexOfInt(values, 4)} {indexOfInt(values, 99)} {containsInt(values, 3)} {containsInt(values, 42)}");
    println(minInt(values));
    println(maxInt(values));
    println(reversedInts(values));
    println("{range(3, 3)} {sumInts(range(3, 3))}");
    List<Int> empty = [];
    println(minInt(empty));
    println(maxInt(empty));
    println(reversedInts(empty));
    println("{range(-2, 2)}");

    println(join(["a", "b", "c"], ", "));
    println(join([], "-"));
    println(join(["solo"], "-"));
    println(repeat("ab", 3));
    println("[" + repeat("x", 0) + "]");
    println("[" + repeat("x", -2) + "]");
    println(surround("core", "<", ">"));
}
)");
    RunOutcome result = compile_and_run(entry);
    CHECK(result.ok);
    CHECK_EQ(result.output,
             std::string("[1, 2, 3, 4, 5] 15 3 -1 true false\n"
                         "Ok(1)\n"
                         "Ok(5)\n"
                         "[5, 4, 3, 2, 1]\n"
                         "[] 0\n"
                         "Err(empty list)\n"
                         "Err(empty list)\n"
                         "[]\n"
                         "[-2, -1, 0, 1]\n"
                         "a, b, c\n"
                         "\n"
                         "solo\n"
                         "ababab\n"
                         "[]\n"
                         "[]\n"
                         "<core>\n"));
}

TEST_CASE(stdlib_testing_assertions_in_test_blocks) {
    TempDir temp;
    const fs::path entry = temp.write("tests.vela", R"(
import std.testing.*;

test "all pass" {
    assertTrue(true);
    assertFalse(false);
    assertEqualInt(2 + 2, 4);
    assertEqualString("hi", "hi");
    assertEqualBool(true, true);
}

test "int fails" {
    assertEqualInt(1, 2);
}

test "string fails" {
    assertEqualString("a", "b");
}

test "bool fails" {
    assertEqualBool(true, false);
}

test "true fails" {
    assertTrue(false);
}

test "false fails" {
    assertFalse(true);
}
)");
    SourceManager sources;
    DiagnosticBag bag;
    ProjectOptions options;
    options.entry_path = entry.string();
    options.require_main = false;
    ProjectResult project = compile_project(sources, options, bag);
    if (!project.compiled.ok()) {
        dump_diagnostics(bag);
    }
    CHECK(project.compiled.ok());
    if (!project.compiled.ok()) {
        return;
    }
    const BytecodeProgram& program = *project.compiled.bytecode;
    CHECK_EQ(program.tests.size(), 6U);
    CHECK_EQ(program.tests[0].name, std::string("all pass"));
    const TestRun pass = run_test(program, 0);
    CHECK(pass.passed);

    const TestRun int_fail = run_test(program, 1);
    CHECK(!int_fail.passed);
    CHECK_EQ(int_fail.error_code, std::string("R004"));
    CHECK_EQ(int_fail.error_message,
             std::string("panic: assertEqualInt failed: expected 1, found 2"));

    const TestRun string_fail = run_test(program, 2);
    CHECK(!string_fail.passed);
    CHECK_EQ(string_fail.error_message,
             std::string("panic: assertEqualString failed: expected a, found b"));

    const TestRun bool_fail = run_test(program, 3);
    CHECK(!bool_fail.passed);
    CHECK_EQ(bool_fail.error_message,
             std::string("panic: assertEqualBool failed: expected true, found false"));

    const TestRun true_fail = run_test(program, 4);
    CHECK(!true_fail.passed);
    CHECK_EQ(true_fail.error_message, std::string("panic: assertTrue failed"));

    const TestRun false_fail = run_test(program, 5);
    CHECK(!false_fail.passed);
    CHECK_EQ(false_fail.error_message, std::string("panic: assertFalse failed"));
}

TEST_CASE(stdlib_missing_module_reports_m001) {
    TempDir temp;
    const fs::path entry = temp.write("main.vela", R"(
import std.missing.Thing;

Void main() {
}
)");
    SourceManager sources;
    DiagnosticBag bag;
    ProjectOptions options;
    options.entry_path = entry.string();
    options.classpath = {};
    options.require_main = true;
    ProjectResult project = compile_project(sources, options, bag);
    CHECK(!project.compiled.ok());
    CHECK(has_diagnostic(bag, "M001"));
    CHECK(any_message_contains(bag, "std.missing"));
}

TEST_CASE(stdlib_classpath_package_overrides_fallback) {
    TempDir temp;
    (void)temp.write("src/std/math/Math.vela", R"(
package std.math;

public Int answer() {
    return 123;
}
)");
    const fs::path entry = temp.write("main.vela", R"(
import std.math.answer;

Void main() {
    println(answer());
}
)");
    const RunOutcome result = compile_and_run(entry, {(temp.root() / "src").string()});
    CHECK(result.ok);
    CHECK_EQ(result.output, std::string("123\n"));

    // The user-provided std.math package fully replaces the standard library
    // module, so stdlib-only names are absent rather than duplicated.
    const fs::path missing_entry = temp.write("missing.vela", R"(
import std.math.abs;

Void main() {
    println(abs(-1));
}
)");
    SourceManager sources;
    DiagnosticBag bag;
    ProjectOptions options;
    options.entry_path = missing_entry.string();
    options.classpath = {(temp.root() / "src").string()};
    ProjectResult project = compile_project(sources, options, bag);
    CHECK(!project.compiled.ok());
    CHECK(has_diagnostic(bag, "M001"));
}

TEST_CASE(stdlib_loaded_sources_are_tracked_for_packaging) {
    TempDir temp;
    const fs::path entry = temp.write("main.vela", R"(
import std.math.abs;
import std.strings.repeat;

Void main() {
    println(repeat("x", abs(-3)));
}
)");
    SourceManager sources;
    DiagnosticBag bag;
    ProjectOptions options;
    options.entry_path = entry.string();
    options.require_main = true;
    ProjectResult project = compile_project(sources, options, bag);
    if (!project.compiled.ok()) {
        dump_diagnostics(bag);
    }
    CHECK(project.compiled.ok());
    if (!project.compiled.ok()) {
        return;
    }
    bool found_math = false;
    bool found_strings = false;
    for (const LoadedSourceInfo& info : project.loaded_sources) {
        if (info.package == "std.math" && info.file_name == "Math.vela") {
            found_math = true;
        }
        if (info.package == "std.strings" && info.file_name == "Strings.vela") {
            found_strings = true;
        }
    }
    CHECK(found_math);
    CHECK(found_strings);
    std::ostringstream output;
    Vm vm(*project.compiled.bytecode, output);
    auto run = vm.run();
    CHECK(run.has_value());
    CHECK_EQ(output.str(), std::string("xxx\n"));
}

TEST_CASE(stdlib_math_wrapping_and_boundary_inputs) {
    TempDir temp;
    const fs::path entry = temp.write("main.vela", R"(
import std.math.*;

Void main() {
    println("{abs(0)} {abs(-1)} {min(-5, -9)} {max(-5, -9)}");
    println("{clamp(4, 4, 4)} {clamp(3, 4, 4)} {clamp(5, 4, 4)} {clamp(-5, 5, -5)}");
    println("{gcd(-12, 18)} {gcd(12, -18)} {lcm(-3, 4)} {lcm(6, -8)}");
    println("{pow(0, 0)} {pow(0, 3)} {pow(-2, 3)} {pow(-2, 4)}");
    println(checkedDiv(-9, 3));
    println(checkedDiv(0, -5));
    println(checkedPow(2, 0));
    println(checkedPow(2, -3));
}
)");
    RunOutcome result = compile_and_run(entry);
    CHECK(result.ok);
    CHECK_EQ(result.output,
             std::string("0 1 -9 -5\n"
                         "4 4 4 -5\n"
                         "6 6 12 24\n"
                         "1 0 -8 16\n"
                         "Ok(-3)\n"
                         "Ok(0)\n"
                         "Ok(1)\n"
                         "Err(negative exponent)\n"));
}

TEST_CASE(stdlib_stdlib_env_override_can_supply_alternate_package) {
    TempDir temp;
    const fs::path root = temp.root();
    (void)temp.write("alt/std/math/Math.vela", R"(
package std.math;

public Int abs(Int value) {
    return 777;
}
)");
    const fs::path entry = temp.write("main.vela", R"(
import std.math.abs;

Void main() {
    println(abs(-5));
}
)");
    const char* previous = std::getenv("VELA_STDLIB");
    std::string saved = previous == nullptr ? std::string() : std::string(previous);
    const bool had_previous = previous != nullptr;
    if (!set_env_value("VELA_STDLIB", (root / "alt").string().c_str())) {
        CHECK(false);
        return;
    }
    const RunOutcome result = compile_and_run(entry);
    if (had_previous) {
        (void)set_env_value("VELA_STDLIB", saved.c_str());
    } else {
        clear_env_value("VELA_STDLIB");
    }
    CHECK(result.ok);
    CHECK_EQ(result.output, std::string("777\n"));
}
