# Vela

**Vela** is a statically typed, object-oriented programming language in the Java
family, designed to feel immediately familiar to Java developers while removing
Java's historical sharp edges — and to be easy for AI agents to generate, check,
and run safely.

The compiler, bytecode VM, and toolchain are written from scratch in C++23 with
no runtime dependencies beyond the C++ standard library. The compiler binary is
`vela`.

> **Status: 0.22.0-dev (M3/M4 in progress).** The full pipeline works end to end:
> lexer → parser → type checker → HIR → bytecode → GC-managed VM. The language
> has Java-style type-first declarations, required semicolons, classes,
> inheritance, interfaces with multiple interface inheritance and virtual
> dispatch, enums with exhaustive `match` expressions, records with structural
> equality, `private`/`public` member
> visibility, flow-sensitive null safety (`T?`, `null`, `!`), sealed type
> hierarchies with class/interface type patterns, binding patterns, and pattern
> guards in `match`, interface default methods, Java-style packages/imports with
> top-level `public`/package-private visibility, `is`/`as` type tests and casts,
> `Result<T, E>` with `Ok`/`Err` constructors, result patterns, and `?` error
> propagation, `.vpk` packaging and classpath libraries, `List<T>`, `for` loops,
> function types with block lambdas and closures, built-in `test "name" { ... }`
> blocks with a `vela test` runner, foundational standard library modules
> (`std.math`, `std.collections`, `std.strings`, `std.testing`), JSON AST
> output (`vela ast`), user-defined generic functions with monomorphization,
> an interactive/scripted REPL (`vela repl`), string interpolation, and
> `panic`/`assert`. Generic classes and the AI/agent tooling are next — see
> [Roadmap](#roadmap). GUI and terminal (TUI) applications are first-class
> long-term targets; see [`docs/gui-roadmap.md`](docs/gui-roadmap.md).

## A taste of Vela

```vela
interface Shape {
    Int area();
}

class Point(final Int x, Int y) implements Shape {
    final String label = "point";
    Int hits = 0;

    Int area() {
        return x * y;
    }

    Void move(Int dx) {
        y = y + dx;
        hits = hits + 1;
    }
}

class Animal(final String name) {
    String speak() {
        return "...";
    }

    String describe() {
        return "{name}: {speak()}";
    }
}

class Dog(String name, final String breed) extends Animal(name) {
    String speak() {
        return "woof";
    }
}

Int add(Int a, Int b) {
    return a + b;
}

Void main() {
    Point p = Point(3, 4);
    p.move(2);
    println("{p.label} area={p.area()} hits={p.hits}");

    List<Shape> shapes = [p, Point(1, 2)];
    for (Shape shape in shapes) {
        println("area = {shape.area()}");
    }

    Animal a = Dog("Rex", "lab");
    println(a.describe());

    Int total = add(5, 2);
    println("total = {total}");
}
```

## Syntax at a glance

- **Type-first declarations**, no `val`, `var`, or `fun`:
  - `Int count = 0;` (mutable)
  - `final Int limit = 10;` (immutable)
  - `Int add(Int a, Int b) { return a + b; }`
  - `T identity<T>(T value) { return value; }` (generic functions)
  - `Void main() { ... }`
  - `class Point(final Int x, Int y) { ... }`
  - `record Point(Int x, Int y);`
  - `package com.example.app;` / `import com.example.util.Helper;`
  - `for (Int i in 0..5) { ... }` / `for (Shape s in shapes) { ... }`
- **Semicolons are required** after statements, fields, and interface method
  signatures. Newlines are ordinary whitespace.
- **Braces are mandatory** for `if`, `else`, `while`, and `for` bodies.
- **Types are case-sensitive and capitalised**: `Int`, `Bool`, `String`,
  `Void`, `List<T>`, class/interface/enum/record names, and nullable `T?`
  reference types.
- **No `new`:** constructors are called like functions, `Point(3, 4)`.
- **String interpolation:** `"Hello, {name}! sum = {1 + 2}"`, with `{{`/`}}` for
  literal braces. `+` only concatenates `String + String`.
- **Functions and closures:** `Func<Int, String>` function types, block
  lambdas `(Int x) { return x + 1; }` / `() { ... }`, target-typed closures
  capturing visible locals by value snapshot, captured `this` for live
  field/method access, named top-level functions as values, and indirect calls
  `f(args)` / `maker(1)(2)`.
- **Error handling:** `Result<T, E>` with `Ok(value)`/`Err(error)`, `match`
  patterns `Ok(v)`/`Err(e)` (including guards), postfix `?` propagation inside
  `Result`-returning functions, plus `panic("message")` (`Never`, `R004`) and
  `assert(condition)` (`R005`). No exceptions.
- **Null safety:** `String? name = null;`; checks like `if (name != null)` narrow
  locals in the branch (also `&&`/`||` short-circuit guards, `while`, and guard
  clauses that return); `name!` unwraps with runtime `R006` on `null`; nullable
  types cannot be printed/indexed/called without narrowing or `!`.
- **Lists:** `List<Int> xs = [1, 2, 3];`, `xs[0]`, `xs[0] = 5;`, `len(xs)`,
  `push(xs, 4)`.
- **OOP:** classes with primary constructors, fields, methods, `this`, single
  inheritance with virtual dispatch, interfaces with `implements`, multiple
  interface inheritance (`interface Described extends Named, Sized`), and
  default methods with bodies, field hiding, overriding with exact signature
  matching, `private`/`public` member visibility, and sealed hierarchies with
  type/binding patterns in `match`. No abstract classes, `super`, or secondary
  constructors yet.
- **Enums and `match`:** `enum Color { Red, Green, Blue }`; constants are
  `Color.Red`; `match (value) { pattern [if guard] => expression, ... }` with
  literal, enum-constant, type, binding, `Ok`/`Err` result, and `_` wildcard
  patterns plus optional `if` guards (Bool `T007`; guarded arms fall through on
  false and do not count toward exhaustiveness/reachability coverage);
  exhaustive checking for enums, `Bool`, sealed hierarchies, and `Result` (both
  unguarded `Ok` and `Err` or a catch-all); required wildcard for
  `Int`/`String`; arm result type checking. Bindings are visible in both the
  guard and the arm value.
- **Records:** `record Point(Int x, Int y);` creates immutable tuple values with
  component access (`p.x`), structural equality (`p == Point(1, 2)`), and
  `Name(x, y)` printing, usable in lists/fields/returns.
- **Visibility:** `private` fields/methods and primary constructor fields are
  accessible only inside their declaring class; members are public by default
  (`public` optional). Private methods bind directly, are not inherited, and
  cannot implement interface methods.
- **Packages and imports:** `package com.example.app;`, top-level declarations
  package-private by default with `public` exports, single imports
  `import com.example.util.Helper;`, wildcard imports `import com.example.util.*;`,
  multiple files per package, source roots/classpath (`-cp`), package-aware
  `extends`/`implements`/type names, and cross-package visibility diagnostics
  (`M005`).
- **Type tests and casts:** `x is Dog` (runtime type check returning Bool; null
  is false), `x as Dog` (runtime cast; failed cast is `R007`), nullable casts
  `x as Dog?` (null passes through), class/interface/enum/record targets,
  `T040` static validation, and flow narrowing for `if (x is Dog)` and
  short-circuit guards.
- **Results and `?`:** `Result<Int, String> r = Ok(1);`, `Err("bad")`,
  covariant payloads, nullable `Result<T, E>?`, printable `Ok(...)`/`Err(...)`,
  `Ok(v if ...)`/`Err(e)` patterns, postfix `?` (`Int x = parse(s)?;`) in
  `Result`-returning functions that returns the original `Err` early, and
  `T041` diagnostics for invalid `Result` contexts or `?` usage.
- **Closures:** `Func<P..., R>` function types, block lambdas with explicit typed
  parameters, target typing and contravariant parameter assignability, snapshot
  captures of visible locals (immutable inside the lambda), nested closures,
  captured `this` fields/methods, named function values, `CallValue` calls with
  left-to-right callee-then-args evaluation, nullable `Func` narrowing/`!`, and
  Result `?` inside lambdas.
- **Standard library:** importable `std.math`, `std.collections`, `std.strings`,
  and `std.testing` modules resolved automatically from `stdlib/std/` (with
  `VELA_STDLIB`/`VELA_STDLIB_DIR`/`./stdlib` discovery and classpath override),
  including math helpers, concrete `List<Int>` utilities, string helpers, and
  test assertion helpers.
- **Tests:** top-level `test "name" { ... }` blocks compiled as hidden
  zero-parameter functions (using `assert`/`panic`), unique names (`T009`),
  checked by `vela check`/`vela run` and executed by `vela test file.vela` or
  `vela test app.vpk` in isolated VMs with `ok`/`FAIL` output, summaries,
  `--json`, and failure diagnostics. Tests are embedded in `.vpk` metadata.
- **Sealed types and patterns:** `sealed class Expr permits Num, Add`, `sealed
  interface Shape permits Circle, Rect, Group`; sealed classes are
  non-instantiable sum roots; `match` supports `Circle c => ...` type patterns,
  `Type _` typed wildcards, `other => ...` binding patterns, and `if` guards
  (`Circle c if c.radius > 10 => ...`); exhaustive checking for sealed
  hierarchies, including nested sealed interfaces, with guarded arms excluded
  from coverage.
- **Interface default methods:** `interface Greeter { String greet() { ... }
  }`; classes inherit/override defaults, superinterface overrides and diamonds
  resolve by specificity, conflicting defaults (or abstract+default pairs)
  require an override (`T039`), default methods can call abstract/default
  methods via implicit `this`, and dispatch works through class and interface
  receivers across packages.
- **Packaging:** `vela build` compiles a source tree or `vela.toml` project into
  a deterministic ZIP-based `.vpk` (manifest + bytecode artifact + embedded
  sources); `vela run app.vpk` executes packaged bytecode; `vela list app.vpk`
  inspects entries; `.vpk` files work as classpath libraries.
- **REPL:** `vela repl` starts an interactive shell or runs piped scripts.
  Imports and top-level declarations (functions, generics, classes,
  interfaces, enums, records, tests) persist after validation; expressions
  print their values and `;`-terminated statements execute in a generated
  `main`, each with a fresh VM/heap. Multiline blocks/expressions continue
  automatically, `-cp` and `std.*` imports work normally, errors recover, and
  `:help`, `:reset`, and `:quit`/`:exit` manage the session.

## Quick start

Requires a C++23 compiler (GCC 13+, Clang 17+, or MSVC 19.3x+).

```sh
make            # builds bin/vela
make test       # runs the unit test suite
make smoke      # runs the example programs through the CLI
make check      # test + smoke
```

CMake is also supported and is the primary build for CI:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

On single-config generators the binary is `build/vela`; on multi-config
generators (Visual Studio) it is `build/Release/vela.exe`. CTest runs unit tests
and (on Unix) the smoke script against the built binary.

Sanitizer build: `make clean && make test SAN=1` (ASan+UBSan) or `SAN=ubsan`
(UBSan only); CMake: `-DVELA_SANITIZE=ON`. CI (`.github/workflows/ci.yml`)
builds/tests on Linux, macOS, and Windows and runs a sanitizer job.

## Usage

```sh
vela run examples/hello.vela      # compile and run
vela check examples/tour.vela     # type-check only
vela run -cp src:lib.vpk Main.vela  # resolve packages via source roots/.vpk archives
vela build examples/package_demo   # project build using vela.toml -> app.vpk
vela build Main.vela -o app.vpk   # single source tree build
vela build --library lib.vela -o lib.vpk  # library package (no main required)
vela run app.vpk                  # run packaged bytecode
vela check app.vpk                # validate archive and bytecode
vela test examples/test_blocks.vela  # compile and run top-level test blocks
vela run examples/stdlib.vela       # use std.math/collections/strings/testing
vela test --json app.vpk          # machine-readable test results from a .vpk
vela list app.vpk                 # list archive entries
vela ast examples/ast.vela        # parse and print the AST as JSON
vela repl                         # interactive REPL (:help, :reset, :quit)
vela repl -cp src:lib.vpk         # REPL with classpath roots/archives
vela check --json bad.vela        # machine-readable diagnostics (stdout)
vela run --json broken.vela       # JSON diagnostics on stderr, program output on stdout
vela version
vela help
```

Exit codes: `0` success/all tests passed/no tests found, `1` compile or test
failure, `2` usage/I/O/archive error.

### Interactive REPL

```sh
vela repl
```

```
vela> 1 + 2
3
vela> Int add(Int a, Int b) {
...>     return a + b;
...> }
vela> add(20, 22)
42
vela> import std.math.*;
vela> abs(-7)
7
vela> :reset
session reset
```

- **Persistent session:** imports and top-level declarations (functions,
  generic functions, classes, interfaces, enums, records, and `test` blocks)
  are validated incrementally and kept for later inputs. Invalid declarations
  report diagnostics and leave the session unchanged. `package` declarations
  and `main` definitions are rejected inside the REPL.
- **Expressions and statements:** an input without a trailing `;` is evaluated
  as an expression and its value is printed (it must be printable). Input
  ending in `;` runs as statements inside a generated `Void main`. Each input
  runs in a fresh VM and heap, so local variables and runtime values are local
  to that input; only declarations and imports persist.
- **Multiline input:** unclosed `()`, `[]`, `{}`, block comments, continuation
  operators, or control/declaration/function headers continue onto the next
  line with a `...> ` prompt. Pipelines and scripts can pipe input directly
  (`vela repl < script.txt`); the banner and prompts appear only when stdin is
  a terminal, so piped output is deterministic.
- **Imports and classpath:** `-cp`/`--classpath` entries and `std.*` modules
  resolve through the normal project loader. Compile and runtime errors print
  to stderr and never exit the session.
- **Commands:** `:help`, `:reset` (clear session state and pending multiline
  input), `:quit`, and `:exit`. `--json`, `--library`, `-o`/`--output`, and
  positional arguments are rejected with usage errors.

### Hello, Vela

```vela
Void main() {
    println("Hello, Vela!");
}
```

More examples live in [`examples/`](examples): `hello`, `factorial`,
`fibonacci`, `tour`, `lists`, `loops`, `fizzbuzz`, `classes`, `shapes`,
`inheritance`, `enums`, `records`, `visibility`, `null_safety`,
`interface_inheritance`, `sealed_match`, `default_methods`, `type_tests`,
`pattern_guards`, `result`, `closures`, `test_blocks`, `stdlib`, `ast`,
`generics`, and the `package_demo` multi-file project. See
[`docs/packaging.md`](docs/packaging.md) for packages, imports, `vela.toml`, and
the `.vpk` format.

### Diagnostics

Compile errors carry a stable code, precise spans, and fix suggestions:

```
error[T002]: undefined variable 'lenght'; did you mean 'length'?
 --> examples/typo.vela:3:13
  |
3 |     println(lenght);
  |             ^^^^^^
```

`--json` emits one JSON document:

```json
{"ok":false,"diagnostics":[{"code":"T001","severity":"error","message":"type mismatch: expected Int, found String","file":"examples/bad.vela","line":2,"column":14,"endLine":2,"endColumn":21,"offset":28,"length":7,"notes":[]}]}
```

Runtime errors include a source location and a stack trace:

```
error[R001]: division by zero
 --> examples/div.vela:2:12
  |
2 |     return a / b;
  |            ^
  = note: at main (examples/div.vela:9:13)
```

## What works today

- **Frontend:** lexer, recursive-descent parser, AST, diagnostics with spans,
  multi-error recovery, deterministic "did you mean" suggestions.
- **Syntax:** type-first declarations, `final`, required semicolons, comments
  (`//`, `/* */`), integer separators, string escapes/interpolation/nesting.
- **Types:** `Int` (wrapping 64-bit), `Bool`, `String` (UTF-8 bytes),
  `List<T>`, `Void`, classes, interfaces, enums, records, nullable `T?`
  reference types, and internal bottom type `Never`. Assignability covers
  class-to-interface, subclass-to-superclass, non-null to nullable widening, and
  exact nominal matches for enums/records; lists are invariant and null cannot
  flow to non-nullable types.
- **Functions:** top-level functions, recursion, forward references, return-path
  checking, no overloading.
- **Control flow:** `if`/`else if`/`else`, `while`, typed `for` over lists and
  half-open ranges (`0..n`), `break`, `continue`, nested blocks and shadowing.
- **Lists:** literals with inference/expected types, indexing, index assignment,
  `len`, `push`, bounds checks (`R003`), recursive printing/interpolation.
- **OOP:** classes with primary constructor fields, body fields, methods, `this`,
  member access/assignment, method chaining, single inheritance, field hiding,
  constructor chaining/initialization order, virtual dispatch, interfaces with
  implementation verification, and GC-managed instances.
- **Interface inheritance:** `interface Child extends ParentA, ParentB` with
  transitive method-set flattening, `T029` parent/cycle validation, `T030`
  incompatible redeclaration/merge checks, full ancestor method requirements
  (`T028`), and interface-to-superinterface assignability.
- **Enums + range matching:** top-level `enum` declarations with comma-separated
  constants, `Enum.Value` access, printing/equality, and `match` expressions with
  literal/enum/wildcard patterns, exhaustiveness checks, duplicate/unreachable arm
  checks, and common result typing.
- **Records:** top-level `record` declarations with immutable components,
  constructor-call syntax, field reads, structural `==`/`!=`, and
  `Name(component, ...)` printing (including nested records and lists).
- **Visibility:** `private`/`public` modifiers on class fields, methods, and
  primary constructor parameters; `private` access control (`T034`), private
  methods kept non-inherited/non-virtual, visibility-reduction checks (`T035`),
  and public-only interface methods.
- **Null safety:** nullable reference types (`String?`, `List<Int>?`, `User?`,
  `Note?`, `Color?`), `null` literal, null comparisons, local flow narrowing
  through `if`/`else`, guard returns, `&&`/`||`, and `while`, postfix `!`
  non-null assertion (`R006`), nullable list elements/record components, and
  nullable-misuse diagnostics (`T036`/`T037`).
- **Builtins:** `print`, `println`, `toString`, `len`, `push`, `panic`, `assert`.
- **Top-level visibility:** optional `public` on top-level classes, interfaces,
  enums, records, and functions; package-private default; same-package access
  preserved; cross-package imports, wildcard uses, fully qualified names,
  `extends`/`implements`, `permits`, and type patterns enforce visibility with
  `M005`; `.vpk` classpath libraries honor the same rules.
- **Interface default methods:** interface methods may have bodies; compiled as
  ordinary functions with hidden `this`, inherited/overridden through interface
  and class hierarchies, specificity-based diamond resolution, conflict
  diagnostics (`T039`), class/interface method-table fallback, package support,
  and codec round-trip coverage.
- **Type tests and casts:** `is` type tests (class hierarchy, flattened
  interfaces, enum identity, null-safe false), `as` casts with nullable target
  handling, `R007` runtime cast failures, `T040` static validation, local flow
  narrowing, and VELC v3 `IsInstance`/`CastInstance` opcodes.
- **Result and error propagation:** built-in `Result<T, E>` (two non-Void
  payloads, nullable results, covariant payloads, recursive printing, no
  equality), contextual `Ok(x)`/`Err(e)` constructors, `Ok`/`Err` match patterns
  with guard-aware exhaustiveness/reachability, `?` early-return propagation
  with error-type checking, GC-traced payload objects, `R090` malformed
  bytecode checks, and VELC v4 `MakeResult`/`ResultIsOk`/`ResultPayload`
  opcodes.
- **Closures and function values:** `Func<P..., R>` types (nullable,
  contravariant params/covariant return), block lambdas `(Type x) { ... }`,
  target typing and `T042`/`T008`/`T037` validation, snapshot captures of
  visible locals and captured `this`, nested lambdas, named function references,
  indirect `CallValue` calls with callee-then-args evaluation, GC-traced
  `ClosureObj` captures, `R090` malformed `MakeClosure`/`CallValue` checks, and
  VELC v5 serialization with function `capture_count` and `Func` types.
- **Test blocks and runner:** contextual top-level `test "name" { ... }` blocks
  compiled as hidden `<test:name>` functions with metadata `{name,
  function_index}` in HIR/bytecode; duplicate names `T009`; `vela test` for
  `.vela` and `.vpk` inputs with fresh per-test VMs, captured failure output,
  `ok`/`FAIL` + summary output, `--json`, and no-main test-only compilation;
  VELC v6 test metadata encoding/validation.
- **Generic functions:** top-level `T identity<T>(T value)` / multi-type-param
  functions inferred from call arguments, monomorphized into cached concrete
  specializations (`identity<Int>`, `repeated<String>`), nested `List`/`Result`/
  `Func` inference, deferred lambda/empty-list target checking, recursive and
  mutually recursive generic calls, concrete body checking per instantiation,
  `T043` diagnostics, and placeholder/specialization function layout.
- **JSON AST:** `vela ast <file.vela>` parses one source file without sema/main
  and prints deterministic pretty JSON with `kind` discriminators, spans
  (file/offset/line/column), escaped strings, and every AST node family
  (expressions, patterns, statements, declarations, tests); see
  [`docs/ast-json.md`](docs/ast-json.md).
- **Standard library:** `std.math` (abs/min/max/clamp/sign/gcd/lcm/pow and
  checkedDiv/checkedPow Result helpers), `std.collections` (range/sumInts/
  minInt/maxInt/indexOfInt/containsInt/reversedInts), `std.strings`
  (repeat/join/surround), and `std.testing` (assertTrue/assertFalse/
  assertEqualInt/assertEqualString/assertEqualBool with descriptive panics),
  resolved automatically from `stdlib/std/` as a fallback after user classpath
  roots/archives; `.vpk` archives embed loaded stdlib sources.
- **Sealed types and patterns:** `sealed class`/`sealed interface` with optional
  contextual `permits` lists, direct-subtype validation and same-package implicit
  permits (`T038`), non-instantiable sealed classes, class/interface/record type
  patterns (`Type name`, `Type _`), bare binding patterns, immutable per-arm
  binding locals, runtime `IsInstance` class/interface tests, sealed hierarchy
  exhaustiveness (including nested sealed interfaces), pattern guards (`if`
  expressions evaluated after pattern/binding match with lazy fallthrough and
  guard-aware exhaustiveness/reachability), and pattern diagnostics
  (`T031`/`T032`/`T033`/`T007`).
- **Packages/imports:** optional `package` declaration, single and wildcard
  `import`s, multi-file packages with same-package visibility, Java-like
  resolution precedence, package-qualified internal names, source roots and
  `.vpk` archives on `-cp`, `M001`–`M004` diagnostics, fully qualified type
  names/`extends`/`implements`.
- **Packaging/toolchain:** `vela build` (source file or `vela.toml` project,
  `--library`, `-o`), deterministic stored-only ZIP `.vpk` writer/reader,
  `META-INF/MANIFEST.MF`, `VELC` v6 bytecode codec with validation and embedded
  source snapshots, `vela run app.vpk`, `vela check app.vpk`, `vela list`, and
  `.vpk` classpath libraries.
- **Runtime:** precise non-moving mark-and-sweep GC for strings, lists,
  `Result` values, closures, class instances, records, and enum values; stack
  traces;
  malformed-bytecode checks
  (`R090`/`R091`).
- **REPL:** `vela repl` line-oriented interactive/scripted session with
  TTY-only banner/prompts, multiline completeness/continuation, persistent
  imports and top-level declarations validated by full snapshot compilation
  (functions, generics, classes, interfaces, enums, records, tests), generated
  `main` wrappers for expressions/statements, fresh VM/heap per evaluation,
  work through normal classpath/stdlib resolution, error recovery, and
  `:help`/`:reset`/`:quit`/`:exit` commands.
- **CLI:** `run`, `check`, `test`, `repl`, `ast`, `build`, `list`, `version`,
  `help`, `--json`, `-cp`/`--classpath`, `-o`/`--output`, `--library`.
- **Quality:** unit tests per subsystem, smoke tests through the real CLI,
  UBSan-clean test run, CMake + Make builds, warnings-as-errors, `-fno-rtti`.

### Not implemented yet

Generic classes/interfaces/records and generic methods, bounded type
parameters, explicit type arguments, a named `module` system beyond packages,
static members, secondary constructors, `super`, `Map` and other collections,
field-level flow narrowing/smart casts, expanded standard library modules,
dependency resolution/repositories, formatter, capability sandbox, LSP, and
`vela mcp`. Reserved keywords such as `module` and `type` produce a clear
"reserved for a future version" error.

GUI and terminal (TUI) applications are planned first-class use cases; see
[`docs/gui-roadmap.md`](docs/gui-roadmap.md).

## Design decisions (locked for v0.x)

1. **C++23** implementation; no heavy dependencies; everything custom.
2. **Java-like type-first syntax**, but not Java: no `val`/`var`/`fun`, no `new`,
   no `->` return arrow, no JVM bytecode. Java-style packages/imports and a
   classpath are supported. `final` marks immutable bindings.
3. **Semicolons required**; newlines are ordinary whitespace.
4. **No implicit numeric conversions or truthiness**; conditions must be `Bool`.
5. **Errors are values, panics are bugs:** `Result<T, E>` with `Ok`/`Err`,
   result patterns, and `?` propagation for recoverable errors; `panic`/`assert`
   for bugs. No exceptions.
6. **Custom stack bytecode VM** with precise GC; no native codegen/JIT in v1.
7. **Linux-first** but portable C++ for macOS/Windows.
8. **Concurrency deferred** past v1.

## Roadmap

- **M0 — Foundations (done):** repo, builds, diagnostics, test harness, spec.
- **M1 — Hello world end-to-end (done):** lexer/parser/sema/HIR/bytecode/VM.
- **M2 — Real programs (done):** GC heap, strings/interpolation, `List<T>`,
  loops/ranges, `break`/`continue`, `toString`/`len`/`push`/`panic`/`assert`.
- **M3 — OOP and safety (in progress):** classes, inheritance, interfaces
  (including interface inheritance), virtual dispatch, field hiding,
  constructors, enums, `match` (including sealed types, class/interface type
  patterns, binding patterns, and `if` guards), records, member visibility,
  null safety, error handling (`Result`/`?`), and interface default methods
  (done).
- **M4 — Scale (in progress):** Java-style packages/imports, multi-file
  compilation, classpath `.vpk` libraries, and closures/first-class functions
  built-in test blocks, foundational standard library modules, and generic
  functions with monomorphization (done); generic classes/records/interfaces,
  generic methods, and additional library modules still to come.
- **M5 — Tooling (in progress):** `.vpk` packaging, bytecode codec,
  `vela.toml` project manifest, `vela build`/`list`, archive validation,
  JSON AST output, and the `vela repl` interactive/scripted REPL (done);
  dependency resolution and formatter still to come.
- **M6 — Agent layer + native modules:** capability manifests, sandbox limits,
  bytecode verifier, C-ABI native modules, `vela mcp`; GUI and TUI groundwork
  per `docs/gui-roadmap.md`.
- **M7 — Later:** LSP, debugger, structured concurrency, optional native backend.

## Project layout

```
src/
  common/   source files, spans, diagnostics, text/JSON rendering
  ir/       types, operators, typed HIR, bytecode, runtime values, builtins
  front/    tokens, lexer, AST, parser, type checker (sema)
  format/   stored ZIP (.vpk) archive, bytecode codec, manifest/project files
  middle/   bytecode compiler, package resolver, project loader, pipeline
  vm/       GC heap (strings/lists/instances), stack VM, stack traces
  cli/      vela executable and REPL
stdlib/     planned core modules (partly written in Vela itself)
tests/      unit, conformance, diagnostic goldens, fuzz targets
docs/       specification, grammar, diagnostics, architecture, packaging, GUI/TUI roadmap
examples/   sample programs
scripts/    smoke test runner
```

See [`docs/architecture.md`](docs/architecture.md) and [`AGENTS.md`](AGENTS.md).

## Documentation

- [`docs/ast-json.md`](docs/ast-json.md) — JSON AST schema and `vela ast`
- [`docs/spec.md`](docs/spec.md) — language specification (Draft 0.22)
- [`docs/grammar.ebnf`](docs/grammar.ebnf) — complete grammar
- [`docs/diagnostics.md`](docs/diagnostics.md) — diagnostic codes, JSON schema
- [`docs/architecture.md`](docs/architecture.md) — compiler/runtime design
- [`docs/packaging.md`](docs/packaging.md) — packages, imports, `vela.toml`, `.vpk`
- [`docs/gui-roadmap.md`](docs/gui-roadmap.md) — GUI and TUI plan
- [`CHANGELOG.md`](CHANGELOG.md) — release notes

## License

MIT — see [`LICENSE`](LICENSE).
