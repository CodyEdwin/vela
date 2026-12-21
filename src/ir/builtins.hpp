#pragma once

namespace vela {

// Builtin function identifiers. Shared by HIR lowering, bytecode emission,
// and the VM; numeric values are part of the bytecode contract.
enum class BuiltinKind : int {
    Print = 0,
    Println = 1,
    ToString = 2,
    Len = 3,
    Push = 4,
    Panic = 5,
    Assert = 6,
    Ok = 7,
    Err = 8
};

} // namespace vela
