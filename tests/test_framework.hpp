#pragma once

#include <cctype>
#include <exception>
#include <iostream>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

namespace vela_test {

struct TestCase {
    std::string name;
    void (*fn)();
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> cases;
    return cases;
}

struct Registrar {
    Registrar(const char* name, void (*fn)()) { registry().push_back(TestCase{name, fn}); }
};

inline int& failure_count() {
    static int count = 0;
    return count;
}

inline const char*& current_test() {
    static const char* name = "";
    return name;
}

template <class T>
std::string stringify(const T& value) {
    if constexpr (std::is_same_v<std::decay_t<T>, bool>) {
        return value ? "true" : "false";
    } else if constexpr (std::is_enum_v<std::decay_t<T>>) {
        return std::to_string(static_cast<long long>(value));
    } else if constexpr (requires(std::ostream& out, const T& v) { out << v; }) {
        std::ostringstream out;
        out << value;
        return out.str();
    } else {
        return "<value>";
    }
}

inline void report_failure(const char* file, int line, const std::string& message) {
    ++failure_count();
    std::cerr << "    FAIL " << file << ':' << line << "\n      " << message << "\n";
}

inline void check_impl(bool condition, const char* expression, const char* file, int line) {
    if (!condition) {
        report_failure(file, line, std::string("CHECK(") + expression + ") failed");
    }
}

template <class A, class B>
void check_eq_impl(const A& actual, const B& expected, const char* actual_expression,
                   const char* expected_expression, const char* file, int line) {
    if (!(actual == expected)) {
        report_failure(file, line,
                       std::string("CHECK_EQ(") + actual_expression + ", " + expected_expression +
                           ") failed\n        actual:   " + stringify(actual) +
                           "\n        expected: " + stringify(expected));
    }
}

inline bool contains_case_insensitive(const std::string& haystack, const std::string& needle) {
    std::string lower_haystack = haystack;
    std::string lower_needle = needle;
    for (char& ch : lower_haystack) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    for (char& ch : lower_needle) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return lower_haystack.find(lower_needle) != std::string::npos;
}

inline int run_all(int argc, char** argv) {
    const std::string filter = argc > 1 ? argv[1] : "";
    int executed = 0;
    int failed_tests = 0;
    int total_failures = 0;

    for (const TestCase& test : registry()) {
        if (!filter.empty() && !contains_case_insensitive(test.name, filter)) {
            continue;
        }
        ++executed;
        current_test() = test.name.c_str();
        const int before = failure_count();
        std::cout << "[ RUN  ] " << test.name << "\n";
        try {
            test.fn();
        } catch (const std::exception& error) {
            report_failure(__FILE__, __LINE__,
                           std::string("uncaught std::exception: ") + error.what());
        } catch (...) {
            report_failure(__FILE__, __LINE__, "uncaught unknown exception");
        }
        if (failure_count() != before) {
            ++failed_tests;
            total_failures += failure_count() - before;
            std::cout << "[ FAIL ] " << test.name << "\n";
        } else {
            std::cout << "[  OK  ] " << test.name << "\n";
        }
    }

    if (executed == 0) {
        std::cout << "No tests matched filter '" << filter << "'\n";
        return 1;
    }
    std::cout << "\n" << (executed - failed_tests) << '/' << executed << " tests passed";
    if (total_failures > 0) {
        std::cout << " (" << total_failures << " failed checks)";
    }
    std::cout << "\n";
    return total_failures == 0 ? 0 : 1;
}

} // namespace vela_test

#define TEST_CASE(name)                                                              \
    static void test_##name();                                                       \
    static ::vela_test::Registrar registrar_##name(#name, &test_##name);             \
    static void test_##name()

#define CHECK(condition) ::vela_test::check_impl(static_cast<bool>(condition), #condition, __FILE__, __LINE__)

#define CHECK_EQ(actual, expected) \
    ::vela_test::check_eq_impl((actual), (expected), #actual, #expected, __FILE__, __LINE__)
