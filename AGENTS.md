# AGENTS — Vela

Binding instructions for any human or AI working on Vela.

## Overview

Vela is a statically typed, object-oriented language in the Java family with modern
safety and AI-friendly tooling. The compiler, bytecode VM, and CLI are written from
scratch in **C++23** and live in `src/`. The language design and roadmap are in
`README.md` and `docs/`.

Current milestone: **M4-dev** (v0.22.0-dev). The compiler supports the M1–M3
language subset plus Java-style packages/imports, multi-file compilation,
`.vpk` packaging/classpath libraries, and the `vela repl` interactive/scripted
REPL end to end; planned features are listed in
the README roadmap and spec §11. Do not
pretend unimplemented syntax works; reserved keywords must produce clear errors.

## Rules

- **Build and test before finishing.**
  - `make` — build `bin/vela`
  - `make test` — unit tests (`build/vela_tests`; pass a substring filter as an arg)
  - `make smoke` — runs `scripts/smoke.sh` through `bin/vela`
  - `make check` — both
  - CMake equivalent: configure with C++23 and run `ctest --output-on-failure`.
  - Use `SAN=1` for an ASan+UBSan build, or `SAN=ubsan` for UBSan only, when the
    environment supports it. Sanitizer builds default to `-O0 -g0` and compile
    much faster with `CXX=clang++ -j6` (override `CXXFLAGS`, e.g. `-O1 -g0`,
    for optimizer-sensitive checks).
- **Every user-visible change updates docs and tests.**
  - Language rules → `docs/spec.md`, `docs/grammar.ebnf`, tests in `tests/`.
  - New/changed diagnostics → `docs/diagnostics.md` (codes are stable; add new codes,
    do not repurpose old ones).
  - CLI behaviour → `README.md` and `scripts/smoke.sh`.
  - Record notable changes in `CHANGELOG.md`.
- **No silent behaviour changes.** If a change alters accepted syntax, semantics,
  output, or exit codes, call it out in `CHANGELOG.md`.
- **Keep the layered architecture.** `common ← format ← middle ← cli`,
  `common ← front ← middle`, and `common ← vm`; `ir/` holds shared headers only.
  `vm/` must not depend on `front/`/`middle/`/`format/`; `front/` must not depend
  on `vm/`/`middle/`. The CLI and pipeline wire phases together.
- **C++ rules (see `docs/architecture.md`):**
  - User errors are never C++ exceptions. Front end uses `DiagnosticBag` +
    `std::optional`; VM uses `std::expected`. Host exceptions only for fatal host
    failures.
  - RTTI is disabled. Use explicit `Kind` enums + `static_cast`; no `dynamic_cast`.
  - No owning raw pointers, no manual `new`/`delete`. Trees use `std::unique_ptr`;
    containers own elements.
  - No non-trivial global constructors.
  - Do not expose nondeterministic `unordered_map` iteration order in output.
  - Keep warnings-as-errors clean (`-Wall -Wextra -Wpedantic -Wconversion
    -Wshadow=local -Werror`). Do not disable checks to silence a real problem.
- **VM safety is non-negotiable.** Any bytecode the VM executes — including
  hand-crafted/malformed input — must not cause undefined behaviour. Check indices,
  stack depth, jump targets, operand types, and arities; return `R090`/`R091`.
  Signed integer overflow in the VM must go through unsigned wrapping helpers.
- **Diagnostics are a feature.** Prefer actionable messages with stable codes,
  precise spans, notes, and deterministic "did you mean" suggestions. Recover where
  practical; stop at phase boundaries rather than emitting cascades.
- **Language guardrails:** type-first Java-like declarations (`Int x = 1;`,
  `final Int limit = 10;`), no `val`/`var`/`fun`/`new`, semicolons required and
  newlines treated as whitespace, no implicit conversions or truthiness, braces
  required for control flow, types are case-sensitive and capitalised. Do not add
  a feature because it is convenient to implement; it must fit the spec and erode
  neither predictability nor toolability.
- **Milestones are vertical slices.** Prefer a working end-to-end feature with tests
  over scaffolding for many future features. Do not add JIT/native codegen,
  concurrency, macros, or operator overloading before v2.
- **No heavy dependencies** for the compiler/runtime. Test tooling is the header-only
  harness in `tests/test_framework.hpp`. Do not add a dependency without a clear
  reason and a plan to keep offline builds working.

## Structure

- `src/common/` — source manager (newline/BOM normalisation, line index), spans,
  diagnostics, text/JSON renderers, version.
- `src/ir/` — `builtins.hpp`, `operators.hpp`, `type.hpp` (primitive/List/class/
  interface/enum/record/nullable/Null/Never), `hir.hpp` (includes enum values,
  match arms, record flags, null/non-null nodes), `bytecode.hpp`, `value.hpp`
  (runtime `Value` pointers + `NullValue` + `ConstantValue` with `EnumConstant`).
- `src/front/` — `token.*`, `lexer.*`, `ast.hpp`, `ast_json.*` (JSON AST
  serializer), `parser.*`, `sema.*`.
- `src/format/` — `archive.*` (stored ZIP `.vpk`), `bytecode_codec.*` (`VELC` v6
  encode/decode + source snapshots), `manifest.*` (`MANIFEST.MF`, `vela.toml`).
- `src/middle/` — `bytecode_compiler.*`, `packages.*` (package/import resolution
  and name qualification), `project.*` (source/classpath/.vpk loader),
  `pipeline.*` (`compile_program`, `compile_units`).
- `src/vm/` — `heap.*` (GC heap: `GcObject`, `StringObj`, `ListObj`,
  `InstanceObj` including records with structural equality/printing), `vm.*`
  (interpreter, runtime errors, stack traces).
- `src/cli/` — `main.cpp` (`vela run|check|test|repl|ast|build|list|version|help`,
  `--json`, `-cp`/`--classpath`, `-o`/`--output`, `--library`); `repl.{hpp,cpp}`
  (line-oriented interactive/scripted REPL with session declarations, multiline
  completeness scanning, temp snapshot compilation through `compile_project`,
  fresh VM per evaluation, TTY prompts, and `:help`/`:reset`/`:quit`/`:exit`).
- `tests/` — framework, helpers, and unit tests per subsystem.
- `docs/` — spec, grammar, diagnostics, architecture, packaging, GUI/TUI roadmap.
- `examples/` — runnable sample programs; `scripts/smoke.sh` exercises them.
- `stdlib/` — standard library source modules under `stdlib/std/` (`std.math`,
  `std.collections`, `std.strings`, `std.testing`); auto-resolved for `std.*`
  packages via `VELA_STDLIB`/`VELA_STDLIB_DIR`/`./stdlib` fallback.

## Quick language reference

```
package com.example.app;

import com.example.util.Helper;

List<Int> squares(Int limit) {
    List<Int> result = [];
    for (Int i in 1..limit) {
        push(result, i * i);
    }
    return result;
}

Void main() {
    List<Int> values = squares(6);
    println("squares: {values}");
    for (Int value in values) {
        println(value);
    }
}
```

Types: `Int` (wrapping 64-bit), `Bool`, `String`, `List<T>` (mutable, GC-managed),
class types, interface types, enum types, record types, nullable reference types
(`String?`, `User?`, `List<Int>?`), `Void` (return-only), internal bottom type
`Never` and internal `Null` literal type. Builtins: `print(x)`, `println()`, `println(x)`,
`toString(x)`, `len(x)`, `push(list, value)`, `panic(message)`,
`assert(condition)`. Statements end with semicolons. Declarations are type-first:
`final Int x = 1;`, `Int add(Int a, Int b) { ... }`, `Void main() { ... }`.
Classes have primary constructor fields (`final` = immutable, plain = mutable),
body fields, methods, `this`, single inheritance (`extends Parent(args)`), and
interfaces (`implements I`) with virtual dispatch. Enums:
`enum Color { Red, Green, Blue }`; constants `Color.Red`; `match (value)
{ pattern => expression, ... }` with literals, enum constants, and `_`,
exhaustiveness checking. Records: `record Point(Int x, Int y);` with immutable
components, structural `==`/`!=`, and `Name(component, ...)` printing. Class
members can be `private` or `public` (default public; private methods bind
directly and are not inherited). Null safety: `T?`, `null`, `x == null`/
`x != null` flow-narrow locals through `if`/guard returns/`&&`/`||`/`while`,
and `x!` unwraps with runtime `R006` on null. Interfaces can extend multiple
interfaces. Sealed classes/interfaces (`sealed class Expr permits Num, Add`)
form closed hierarchies; sealed classes cannot be instantiated directly, direct
subtypes must be permitted (`T038`), and `match` supports class/interface/record
type patterns (`Circle c`), typed wildcards (`Circle _`), binding patterns
(`other`), and optional `if` guards (`pattern if expr => result`; guards are
Bool, run after binding, fall through on false, and do not count toward
exhaustiveness/reachability coverage), with exhaustive checking over sealed
hierarchies. Packages/imports
follow Java-style rules with top-level `public` exports (package-private by
default; `M005` across packages); interfaces may declare public default methods
with bodies (class methods override defaults; conflicting defaults require an
override, `T039`); `is`/`as` type tests/casts support nominal class, interface,
enum, and record targets with `T040` validation, local narrowing, and `R007`
failed casts; built-in `Result<T, E>` supports contextual `Ok`/`Err`
constructors, `Ok`/`Err` match patterns with guards, and postfix `?` early
return with `T041` diagnostics; `Func<P..., R>` function types, block lambdas
`(Type x) { ... }`, value-snapshot closures (captured `this` in methods), named
function values, and indirect calls use `T042` diagnostics and VELC v5
`MakeClosure`/`CallValue`; top-level `test "name" { ... }` blocks are checked as
synthetic functions, stored in bytecode metadata, and run via `vela test`
(isolated fresh VM per test, `ok`/`FAIL` + summary, `--json`, `.vpk` support);
`vela build` packages a project into a `.vpk` archive and `.vpk`
files can be used as classpath libraries. Diagnostics are documented in
`docs/diagnostics.md`; packaging is documented in `docs/packaging.md`.

## History

- **0.1.0** — M1 vertical slice: lexer, parser, type checker/HIR, bytecode compiler,
  stack VM, diagnostics (text/JSON), CLI (`run`, `check`), unit + smoke tests,
  specification/grammar/diagnostics/architecture docs.
- **0.4.0-dev** — Type-first Java-style syntax overhaul and single inheritance.
- **0.5.0-dev** — Enums and exhaustive `match` expressions.
- **0.6.0-dev** — Records with structural equality and printing.
- **0.7.0-dev** — `private`/`public` class member visibility (direct-bound private methods).
- **0.8.0-dev** — Nullable reference types (`T?`), `null`, `!`, local flow narrowing, `R006`/`T036`/`T037`.
- **0.9.0-dev** — Interface inheritance (`interface I extends A, B`) with flattened method sets.
- **0.10.0-dev** — Java-style `package`/`import`, multi-file packages, `-cp` source roots/vpk libraries, `vela.toml`, `.vpk` ZIP packaging, `VELC` bytecode codec, `vela build`/`list`, vpk run/check.
- **0.11.0-dev** — Sealed classes/interfaces with `permits`, non-instantiable sum roots, class/interface/record type patterns, typed wildcards, binding patterns, nested sealed exhaustiveness, runtime `IsInstance`, `T038`, `VELC` v2.
- **0.12.0-dev** — Interface default methods with bodies, virtual dispatch fallback, interface/class default conflict rules (`T039`), diamond specificity, package support.
- **0.13.0-dev** — Top-level `public` exports with package-private defaults, cross-package visibility enforcement (`M005`).
- **0.14.0-dev** — `is` type tests and `as` casts (nominal class/interface/enum/record targets, null-aware casts, flow narrowing, `T040`, `R007`, VELC v3).
- **0.15.0-dev** — `match` pattern guards (`pattern if expr => result`), guard-aware exhaustiveness/reachability, lazy fallthrough and binding scope for guards (`T007`), `examples/pattern_guards.vela`.
- **0.16.0-dev** — Built-in `Result<T, E>` (`Ok`/`Err`), `Ok`/`Err` match patterns, postfix `?` error propagation (`T041`), GC-traced result payloads, `MakeResult`/`ResultIsOk`/`ResultPayload` opcodes, VELC v4, `examples/result.vela`.
- **0.17.0-dev** — `Func<..., R>` function types, block lambdas and value-snapshot closures (`capture_count`), captured `this`, named function values, `MakeClosure`/`CallValue` indirect calls (`T042`), GC-traced `ClosureObj`, VELC v5, `examples/closures.vela`.
- **0.18.0-dev** — Built-in top-level test blocks `test "name" { ... }`, `vela test` runner (isolated VMs, `ok`/`FAIL`/summary, `--json`, `.vpk` support), test metadata in HIR/bytecode, VELC v6, `examples/test_blocks.vela`.
- **0.19.0-dev** — Foundational standard library (`std.math`, `std.collections`, `std.strings`, `std.testing`), automatic `std.*` source resolution with classpath override, `examples/stdlib.vela`.
- **0.20.0-dev** — `vela ast <file.vela>` and `front/ast_json` deterministic pretty JSON AST with kind discriminators, spans, escaping, and full node coverage; `docs/ast-json.md`, `examples/ast.vela`.
- **0.21.0-dev** — Top-level generic functions (`name<T, U>`) with structural type inference, cached monomorphized specializations, deferred lambda/empty-list target checking, recursive/mutual generic calls, `T043`, placeholder/specialization function layout, VELC v6; `examples/generics.vela`.
- **0.22.0-dev** — `vela repl` interactive/scripted REPL with TTY-only banner/prompts, multiline completeness/continuation, persistent validated imports/declarations (functions, generics, classes, interfaces, enums, records, tests), generated `main` wrappers for expressions/statements, fresh VM/heap per evaluation, stdlib/`-cp` resolution, error recovery, `:help`/`:reset`/`:quit`/`:exit`, `<repl>` diagnostics, and smoke coverage.
