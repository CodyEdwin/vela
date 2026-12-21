#pragma once

#include <cstdint>
#include <string>
#include <variant>

namespace vela {

// The guest-language unit value (the result of a Void expression).
struct Unit {
    bool operator==(const Unit&) const = default;
};

// The guest-language null value (only values of nullable types can hold it).
struct NullValue {
    bool operator==(const NullValue&) const = default;
};

class StringObj;
class ListObj;
class InstanceObj;
class EnumObj;
class ResultObj;
class ClosureObj;

// Compile-time reference to an enum constant; materialized into an EnumObj.
struct EnumConstant {
    int enum_index = -1;
    int value_index = -1;

    bool operator==(const EnumConstant&) const = default;
};

// Runtime value held by the VM. Heap-backed payloads are non-owning pointers
// into the VM's garbage-collected heap; every live Value must be reachable
// from a GC root at instruction boundaries. Values are cheap to copy.
using Value = std::variant<Unit, NullValue, std::int64_t, bool, StringObj*, ListObj*,
                           InstanceObj*, EnumObj*, ResultObj*, ClosureObj*>;

// Compile-time constant payload stored in bytecode. Kept separate from Value
// so the compiler does not depend on (or allocate into) the runtime heap.
// Strings and enum references become GC-managed objects when a function loads.
using ConstantValue =
    std::variant<Unit, NullValue, std::int64_t, bool, std::string, EnumConstant>;

inline bool constants_equal(const ConstantValue& lhs, const ConstantValue& rhs) {
    return lhs == rhs;
}

} // namespace vela
