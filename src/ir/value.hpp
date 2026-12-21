#pragma once

#include <cstdint>
#include <string>
#include <variant>

namespace vela {

// The guest-language unit value (the result of a Void expression).
struct Unit {
    bool operator==(const Unit&) const = default;
};

// M1 runtime value. Heap objects (instances, lists, closures) arrive with the
// GC in M2; today the only heap-backed payload is std::string, which is copied
// by value.
using Value = std::variant<Unit, std::int64_t, bool, std::string>;

inline std::string value_to_string(const Value& value) {
    if (const auto* unit = std::get_if<Unit>(&value)) {
        (void)unit;
        return "()";
    }
    if (const auto* integer = std::get_if<std::int64_t>(&value)) {
        return std::to_string(*integer);
    }
    if (const auto* boolean = std::get_if<bool>(&value)) {
        return *boolean ? "true" : "false";
    }
    return std::get<std::string>(value);
}

inline bool values_equal(const Value& lhs, const Value& rhs) {
    if (lhs.index() != rhs.index()) {
        return false;
    }
    return lhs == rhs;
}

} // namespace vela
