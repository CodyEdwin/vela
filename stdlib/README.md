# Vela standard library

The standard library is written in Vela itself under `stdlib/std/` and is
resolved automatically for packages in the `std.*` namespace. It currently
targets the language subset before user-defined generics, so collection
helpers are typed concretely (`List<Int>`, `List<String>`).

## Modules

### `std.math` — `std/math/Math.vela`

Arithmetic helpers with wrapping `Int` semantics:

- `abs(Int)`, `min(Int, Int)`, `max(Int, Int)`
- `clamp(Int value, Int low, Int high)` (reversed bounds are normalized)
- `sign(Int)`, `gcd(Int, Int)`, `lcm(Int, Int)`
- `pow(Int base, Int exponent)` (negative exponents return `0`)
- `checkedDiv(Int, Int)` and `checkedPow(Int, Int)` returning
  `Result<Int, String>` (`Err("division by zero")`, `Err("negative exponent")`)

`abs(INT_MIN)` wraps to `INT_MIN` because `Int` arithmetic wraps.

### `std.collections` — `std/collections/Collections.vela`

Concrete list helpers:

- `range(Int start, Int end)` — half-open `List<Int>`
- `sumInts(List<Int>)`
- `minInt(List<Int>)`, `maxInt(List<Int>)` — `Result<Int, String>` with
  `Err("empty list")`
- `indexOfInt(List<Int>, Int)` (`-1` if absent), `containsInt(List<Int>, Int)`
- `reversedInts(List<Int>)` — returns a new list

### `std.strings` — `std/strings/Strings.vela`

- `repeat(String, Int)` (non-positive count yields `""`)
- `join(List<String>, String separator)`
- `surround(String text, String left, String right)`

### `std.testing` — `std/testing/Testing.vela`

Assertion helpers for `test` blocks; failures panic with `R004` and an
expected/found message:

- `assertTrue(Bool)`, `assertFalse(Bool)`
- `assertEqualInt(Int expected, Int actual)`
- `assertEqualString(String expected, String actual)`
- `assertEqualBool(Bool expected, Bool actual)`

## Resolution

The project loader searches user classpath roots and `.vpk` archives first.
If a `std.*` package is not found there, it is loaded from the standard library
root, discovered in this order:

1. the `VELA_STDLIB` environment variable (directory path),
2. the build-time `VELA_STDLIB_DIR` path (set by Make and CMake),
3. `./stdlib` relative to the current working directory.

A user-supplied package with the same `std.*` name takes precedence and is not
merged with the bundled module. Standard library sources are loaded like any
other package sources, so imports, visibility, `vela test`, and `.vpk`
packaging work normally.
