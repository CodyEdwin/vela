#pragma once

#include <cstdint>
#include <string>
#include <variant>

namespace vela {

// The guest-language unit value (the result of a Void expression).
struct Unit {
    bool operator==(const Unit&) const = default;
};

class StringObj;
class ListObj;
class InstanceObj;

// Runtime value held by the VM. Heap-backed payloads are non-owning pointers
// into the VM's garbage-collected heap; every live Value must be reachable
// from a GC root at instruction boundaries. Values are cheap to copy.
using Value = std::variant<Unit, std::int64_t, bool, StringObj*, ListObj*, InstanceObj*>;

// Compile-time constant payload stored in bytecode. Kept separate from Value
// so the compiler does not depend on (or allocate into) the runtime heap.
// Strings become GC-managed StringObj values when a function is loaded.
using ConstantValue = std::variant<Unit, std::int64_t, bool, std::string>;

inline bool constants_equal(const ConstantValue& lhs, const ConstantValue& rhs) {
    return lhs == rhs;
}

} // namespace vela
