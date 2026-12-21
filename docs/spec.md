# Vela Language Specification — Draft 0.1 (M1 subset)

This document specifies the subset of Vela implemented by milestone M1. It is the
normative reference for what `vela` accepts today. Features described in the roadmap
are not part of this draft unless stated otherwise.

Status: **implemented and tested** for the M1 subset. Anything not listed under
"Out of scope" is normative. Diagnostics referenced by code are listed in
[`diagnostics.md`](diagnostics.md).

## 1. Source text

- Source files are sequences of UTF-8 bytes. A leading UTF-8 BOM is stripped.
- Newlines are normalised: `\r\n` and `\r` become `\n` before tokenization. All
  offsets and line/column numbers refer to the normalised text.
- Whitespace is space (`U+0020`), tab (`U+0009`), and newline (`U+000A`). Newlines
  are tokens: they terminate statements.
- Line comments start with `//` and run to the end of the line.
- Block comments are delimited by `/*` and `*/` and do not nest. A block comment that
  contains a newline acts as a newline token (it can separate statements). An
  unterminated block comment is error `L005`.
- Identifiers are ASCII: a letter or `_`, followed by letters, digits, or `_`.
  Identifiers are case-sensitive.
- Keywords are reserved and cannot be used as identifiers:

  `as`, `break`, `class`, `continue`, `else`, `enum`, `false`, `for`, `fun`, `if`,
  `implements`, `import`, `in`, `interface`, `is`, `match`, `module`, `null`,
  `private`, `public`, `record`, `return`, `sealed`, `true`, `type`, `val`, `var`,
  `while`.

  Keywords other than `else`, `false`, `fun`, `if`, `return`, `true`, `val`, `var`,
  and `while` are reserved for future milestones. They produce `P007` when used
  where a statement or top-level declaration is expected; in expression position
  they produce `P002`.

### 1.1 Integer literals

An integer literal is a non-empty sequence of decimal digits and `_` separators. A
separator may not be trailing or doubled. The value must be in the range
`0 .. 9223372036854775807` (`2^63 - 1`). Any other suffix, separator problem, or
out-of-range value is `L004`. Negative numbers are formed with unary `-`.

### 1.2 String literals and interpolation

A string literal is enclosed in double quotes and may not span lines. The supported
escape sequences are `\n`, `\r`, `\t`, `\\`, `\"`, and `\0` (NUL). Any other escape
is `L003`; the escaped character is kept literally in the decoded value so
compilation can continue. An unterminated string is `L002`. Strings are immutable
UTF-8 byte sequences; the language does not interpret them as characters.

Brace escaping and interpolation:

- `{{` produces a literal `{`; `}}` produces a literal `}`.
- An unescaped `{` starts an interpolation expression that ends at the matching
  `}`. The source between the braces is parsed as a full expression using the
  normal expression grammar, with accurate source locations. Nested braces and
  nested string literals (including nested interpolated strings) are allowed inside
  the expression. Interpolations cannot contain a newline or line comment; a
  missing closing `}` before the end of the line is `L007`.
- An unescaped `}` outside an interpolation is `L006`; the character is kept in the
  decoded text so scanning can continue.
- Semantics: `"a{x}b{y}c"` is exactly equivalent to
  `"a" + toString(x) + "b" + toString(y) + "c"` (left-associative string
  concatenation). A string with no interpolations is an ordinary string literal.
  Empty literal segments are omitted, so `"{x}"` is `toString(x)`.
- Every interpolated expression must have a printable type (`Int`, `Bool`, or
  `String`); otherwise the `toString` call reports `T001`.
- Inside an interpolation expression, nested string literals are written without
  escaping: `"outer {"inner"}"` prints `outer inner`.
- The parser may produce `P002` for an empty interpolation or trailing tokens inside
  an interpolation; because the fragment is re-lexed, lexical errors (such as an
  invalid character) are reported at their exact original location.

## 2. Grammar and statement termination

The complete EBNF is in [`grammar.ebnf`](grammar.ebnf). The rules that matter most:

- Statements are terminated by a newline. Semicolons are not part of Vela:
  writing `;` is error `P006` with a hint to use a newline. A simple statement may
  also end immediately before `}` or end of file on the same line
  (`fun main() { println(1) }` is valid; the canonical style puts statements on
  their own lines).
- Newlines are ignored after a binary operator (`+`, `&&`, ...), after a unary
  operator, after `=`, after `->`, after `(`, `,`, and after a function's
  parameter-list `(`.
  A newline before a binary operator ends the statement; it does not continue an
  expression.
- Braces are mandatory for function bodies, `if`, `else`, and `while`.
- `else` may appear on the same line as the closing `}` or at the start of the next
  line (newlines between `}` and `else` are allowed).
- A script is a sequence of top-level function declarations. There are no top-level
  variables or statements in M1.

## 3. Types

| Type | Description |
|---|---|
| `Int` | Signed 64-bit two's-complement integer. Arithmetic wraps; see §5.2. |
| `Bool` | `true` or `false`. |
| `String` | Immutable UTF-8 byte sequence. |
| `Void` | Result type of expressions with no value. Only allowed as a function return type. |

Rules:

- There are no implicit conversions between types.
- There is no truthiness: conditions must have type `Bool`.
- `Void` is not a first-class value. It may not be the type of a variable or
  parameter (`T013`), and a `Void` expression may not be bound to a variable
  (`T011`), returned as a value, or used as an operand.
- Type names are case-sensitive and must be one of the built-in type names (`T003`).
  `Void` without `->` is the implicit return type of a function.

## 4. Declarations

### 4.1 Variables

```
val name = expression
var name = expression
val name: Type = expression
```

- Every variable requires an initializer.
- `val` variables are immutable; `var` variables are mutable. Assigning to a `val`
  or a parameter is `T006`.
- Without a type annotation, the variable's type is the type of the initializer.
  The initializer's type must not be `Void` (`T011`).
- With a type annotation, the initializer's type must match exactly (`T001`).
- The initializer is type-checked **before** the variable enters scope, so
  `val x = x + 1` refers to an outer `x` if one exists and is undefined otherwise.
- Declarations are block-scoped. Declaring a second variable with the same name in
  the same block is `T009`; shadowing in a nested block is allowed.

### 4.2 Functions

```
fun name(p1: Type1, p2: Type2) -> ReturnType {
    ...
}
```

- The `-> ReturnType` clause is optional; omitting it means `Void`. Writing
  `-> Void` is equivalent.
- Parameters are immutable and must have an explicit type; duplicate parameter names
  in the same function are `T009`.
- Return types and parameter types may be any built-in type, except parameters
  cannot be `Void` (`T013`).
- Functions are top-level only and are mutually visible regardless of declaration
  order (forward references are allowed).
- Function names must be unique (`T009`) and may not collide with builtins
  (`print`, `println`).
- There is no overloading in M1.
- A function with a non-`Void` return type must return a value on every path that
  reaches the end of the function. A block always returns if one of its statements
  always returns; an `if` statement always returns if it has an `else` branch and
  both branches always return. `while` loops never count as always returning.
  Violations are `T008`. Falling off the end of a `Void` function is fine.
- `return` without a value is only valid in a `Void` function; `return expr` is
  required in a non-`Void` function and the expression must have the return type.
  Return mismatches are `T008`.
- Unreachable statements after a guaranteed return are currently allowed and not
  diagnosed.

## 5. Expressions

### 5.1 Precedence

From lowest to highest:

| Level | Operators | Associativity |
|---|---|---|
| 1 | `\|\|` | left |
| 2 | `&&` | left |
| 3 | `==`, `!=` | left |
| 4 | `<`, `<=`, `>`, `>=` | left |
| 5 | `+`, `-` | left |
| 6 | `*`, `/`, `%` | left |
| 7 | unary `-`, `!` | right |
| 8 | literals, names, calls, `( expression )` | — |

Operators at the same precedence level associate left to right, so `10 - 3 - 2`
means `(10 - 3) - 2`. Parentheses group.

### 5.2 Operators

- `+` accepts `(Int, Int) -> Int` or `(String, String) -> String`.
- `-`, `*`, `/`, `%` accept `(Int, Int) -> Int`.
- Unary `-` accepts `Int -> Int`; unary `!` accepts `Bool -> Bool`.
- `<`, `<=`, `>`, `>=` accept `(Int, Int) -> Bool`.
- `==`, `!=` accept two operands of the same non-`Void` type and return `Bool`.
- `&&`, `||` accept `(Bool, Bool) -> Bool`.
- Any other operand combination is `T005`.

Integer semantics (64-bit two's complement, wrapping):

- `+`, `-`, `*`, and unary `-` wrap modulo `2^64`.
- `/` truncates toward zero. Division by zero is runtime error `R001`.
- `%` is the remainder paired with truncating division. Remainder by zero is runtime
  error `R002`.
- `INT64_MIN / -1` evaluates to `INT64_MIN` (wraps); `INT64_MIN % -1` evaluates to
  `0`. Neither is undefined behaviour.

### 5.3 Evaluation and short-circuiting

- Binary operands are evaluated left to right; all function-call arguments are
  evaluated left to right before the call.
- `&&` evaluates its left operand. If it is `false`, the right operand is not
  evaluated and the result is `false`. Otherwise the result is the value of the
  right operand.
- `||` evaluates its left operand. If it is `true`, the right operand is not
  evaluated and the result is `true`. Otherwise the result is the value of the right
  operand.
- The right operand of `&&`/`||` is still statically type-checked.

### 5.4 Names and calls

- A name expression must resolve to a visible local variable or parameter; otherwise
  `T002`.
- Calling a function whose name is not defined is `T002`. Calling with the wrong
  number of arguments is `T004`. Arguments must match parameter types exactly
  (`T001`).
- Calls have the form `callee(arg1, arg2, ...)` where `callee` is a name. There are
  no first-class functions, function values, or method calls in M1.

## 6. Statements

- **Variable declaration:** see §4.1.
- **Assignment:** `name = expression`. The name must be a mutable variable in scope
  (`T002` if undefined, `T006` if immutable) and the value's type must match the
  variable's type (`T001`).
- **Expression statement:** evaluate an expression and discard its result. Calls to
  `Void` functions are valid expression statements. A literal or variable used as a
  statement is accepted and its value discarded.
- **`if (cond) { ... } else if (cond) { ... } else { ... }`:** the condition must be
  `Bool` (`T007`). Braces are required. Each branch has its own scope. At most one
  branch executes.
- **`while (cond) { ... }`:** the condition must be `Bool` (`T007`). The body has its
  own scope and runs while the condition is `true`. There is no `break` or
  `continue` yet.
- **`return` / `return expr`:** see §4.2.
- **Block:** `{ statements }`. Introduces a new scope; statements execute in order.

There is no `for` loop, `break`, `continue`, `match`, or exception handling in M1.

## 7. Builtins

- `print(value)` writes one value to standard output.
- `println()` writes a newline. `println(value)` writes one value followed by a
  newline.
- `toString(value)` converts a value to a `String` using the same formatting rules
  as `print`/`println`. It returns the original string unchanged when given a
  `String` (no copy is required at runtime).
- The argument, when present, must be `Int`, `Bool`, or `String`. The wrong argument
  count is `T004`; a `Void` or otherwise non-printable argument is `T001`.
- Formatting: `Int` in decimal with a leading `-` for negative values; `Bool` as
  `true` or `false`; `String` exactly as stored (no quotes or escaping).
- `print` and `println` return `Void`; `toString` returns `String`. All three names
  are reserved builtins and cannot be defined as user functions (`T009`).
- String interpolation (§1.2) desugars to `toString` calls and string concatenation;
  it does not perform any other implicit conversion.
- Program output is written to standard output. Diagnostics are written to standard
  error by `vela run` and to standard output by `vela check` (so `vela check --json`
  can be parsed directly).

## 8. Program entry point

The compiler driver requires a function named `main` declared as `fun main()` with no
parameters and no return type. Missing or malformed `main` is `T010`. Libraries
compiled with `require_main = false` internally do not have this requirement; the
CLI currently always requires `main`.

## 9. Runtime errors

Runtime errors abort the program. They report a stable code, source location, and a
message; callers in the stack trace are listed as notes. Output written before the
error is kept.

| Code | Meaning |
|---|---|
| `R001` | Division by zero |
| `R002` | Remainder by zero |
| `R090` | Invalid bytecode detected by the VM (never produced by the compiler) |
| `R091` | Missing or invalid entry point metadata (never produced by the compiler) |

There is no call-depth or memory limit yet; unbounded recursion can exhaust host
memory. Sandbox limits arrive in M6.

## 10. Out of scope for M1

The following are planned and intentionally not accepted yet: classes, interfaces,
inheritance, `record`, `enum`, `sealed`, pattern matching, generics, modules and
imports, visibility modifiers, `for`/`in`, arrays/lists/maps, string interpolation,
closures, nullable types, `Result`/`?`/`panic`, exceptions, concurrency, reflection,
test blocks, and any form of metaprogramming.

## 11. Change control

- Diagnostic codes are stable identifiers. Messages may improve; codes do not change
  meaning. New diagnostics get new codes. See [`diagnostics.md`](diagnostics.md).
- The grammar is expected to grow; changes that break M1 programs must be called out
  in `CHANGELOG.md`.
- Every accepted language rule should have at least one test in `tests/`.
