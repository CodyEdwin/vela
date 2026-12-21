#pragma once

namespace vela {

// Builtin function identifiers. Shared by HIR lowering, bytecode emission,
// and the VM; numeric values are part of the bytecode contract.
enum class BuiltinKind : int { Print = 0, Println = 1, ToString = 2 };

} // namespace vela
