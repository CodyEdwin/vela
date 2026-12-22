# Changelog

All notable changes to Vela are recorded here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
semantic versioning for the toolchain.

## [Unreleased] — 0.22.0-dev: interactive REPL

### Added

- **`vela repl` CLI:** line-oriented interactive and scripted REPL reading
  stdin and writing evaluation output to stdout. TTY sessions show a version
  banner and `vela> `/`...> ` prompts; piped/scripted input has deterministic
  output with no banner or prompts. `-cp`/`--classpath` entries are forwarded,
  `--json`, `--library`, `-o`/`--output`, and positional arguments are rejected
  as usage errors (exit 2), and the temporary snapshot workspace is cleaned up
  on exit.
- **Session model (new `src/cli/repl.{hpp,cpp}`):** persistent imports and
  top-level declarations (functions, generic functions, classes, interfaces,
  enums, records, and `test` blocks) validated by full snapshot compilation
  through `compile_project` with `require_main=false`. Invalid declarations
  roll back without modifying the session and render diagnostics; `package`
  declarations and `main` definitions are rejected with explicit REPL errors.
- **Evaluation:** input ending in `;` executes as statements in a generated
  `Void main`; other expression input compiles into `println(<expr>)` and
  prints its value. Each evaluation uses a fresh VM and GC heap (locals and
  runtime values do not persist), while session declarations/imports and
  `std.*`/classpath packages are visible. Compile and runtime errors render to
  stderr using `<repl>` as the source name and never end the session.
- **Multiline and commands:** lightweight completeness scanner tracks balanced
  delimiters, strings, comments, continuation operators, and
  control/declaration/function headers; `:help`, `:reset` (clears session state
  and pending multiline input), `:quit`, and `:exit` are recognized at line
  start (including during multiline entry); unterminated strings report `L002`
  immediately.
- **Project loader support:** optional `ProjectOptions::entry_display_name` so
  the REPL can report `<repl>` in diagnostics while compiling a temp snapshot.
- Smoke coverage in `scripts/smoke.sh` for expressions, statements, multiline
  declarations/expressions, nested interpolation strings, contextual `test`
  identifiers, trailing-comment statements, generics, stdlib imports,
  classes/records/enums/interfaces/tests, nullable multiline headers,
  invalid-declaration rollback, package/main rejection, compile/runtime error
  recovery, local scoping, `:reset`, `:help`, `:quit`/`:exit`, `-cp` vpk
  forwarding, usage errors, and pseudo-TTY banner/prompts.
  Updated README, spec Draft 0.22 §15, CLI help, AGENTS, architecture,
  diagnostics notes, packaging manifest example, and CMake/Make wiring.
  CLI version is now `0.22.0-dev`.

## [Unreleased] — 0.21.0-dev: generic functions

### Added

- **Syntax/AST/resolver:** top-level generic functions `ReturnType name<T, U>(...)`
  with `FunctionDecl::type_params`, parser errors for empty/malformed type
  parameter lists, resolver type-parameter scoping (no package qualification of
  type parameters in signatures/bodies/lambdas), and JSON AST `typeParams`.
- **Inference and diagnostics:** structural type-argument inference from call
  arguments (TypeParam binding with conflict detection, nested List/Result/Func
  recursion, concrete parameter types validated after substitution), deferred
  target checking for lambda and empty-list arguments, `T004`/`T001` arity/type
  checks, and new `T043` for duplicate/builtin-conflicting type parameters,
  conflicting/unbound inference, non-List argument inference mismatch, generic
  function values, and the 1024-specialization limit. Signature validation at
  declaration reports `T003`/`T013`; generic `main` is `T010`.
- **Monomorphization/runtime:** cached concrete specializations named
  `name<Type1, ...>` checked in a fixpoint queue with concrete body checking
  (operations must be valid per instantiation), recursive/mutual/nested generic
  calls, lambdas inside and around generic functions, cross-package generic
  functions with type-parameter shadowing, harmless placeholder functions at
  template indices, specialization layout after lambdas/tests with patched call
  indices, VELC v6 unchanged (ordinary concrete functions).
- New `tests/generics_tests.cpp` (14 tests, 304 total), `examples/generics.vela`
  + smoke run/test coverage; updated grammar, spec Draft 0.21 §14, diagnostics,
  `docs/ast-json.md`, README, AGENTS, architecture, packaging manifest version;
  CLI version is now `0.21.0-dev`.

## [Unreleased] — 0.20.0-dev: JSON AST output

### Added

- **AST serializer:** new front-layer `front/ast_json.{hpp,cpp}` exposing
  `ast_to_json(const Program&, const SourceManager&)`; deterministic 2-space
  pretty JSON with insertion-ordered fields, `kind` discriminators for every
  AST node family (Program, declarations, type refs, statements, expressions,
  patterns, match arms, lambda params, tests), explicit nulls for optional
  fields, JSON string escaping, and spans `{file, start:{offset,line,column},
  end:{offset,line,column}}` (null for invalid spans).
- **CLI `vela ast <file.vela>`:** parses a single source file without sema,
  package resolution, classpath, or `main` requirements and writes AST JSON to
  stdout. Lex/parse errors render normal text or `--json` diagnostics to stderr
  with exit 1; missing/unreadable files, directories, and `.vpk` inputs exit 2.
  `--json` continues to control error diagnostic formatting.
- New `tests/ast_json_tests.cpp` (8 tests, 290 total), `examples/ast.vela`, and
  smoke checks for AST JSON content, syntax-error text/JSON diagnostics, missing
  files, and `.vpk` rejection; new `docs/ast-json.md` schema reference; updated
  spec Draft 0.20 §13, README, AGENTS, architecture, packaging manifest
  version; CLI version is now `0.20.0-dev`.

## [Unreleased] — 0.19.0-dev: foundational standard library

### Added

- **`std.math`** (`stdlib/std/math/Math.vela`): `abs`, `min`, `max`, `clamp`
  (normalizes reversed bounds), `sign`, `gcd`, `lcm`, `pow` (negative exponents
  return `0`), plus `checkedDiv`/`checkedPow` returning `Result<Int, String>`
  for zero divisors and negative exponents. Documented wrapping `Int` behavior
  including `abs(INT_MIN)`.
- **`std.collections`** (`stdlib/std/collections/Collections.vela`):
  `range(start, end)`, `sumInts`, `minInt`/`maxInt` (`Result` with
  `Err("empty list")`), `indexOfInt`, `containsInt`, `reversedInts` for
  concrete `List<Int>` until user-defined generics exist.
- **`std.strings`** (`stdlib/std/strings/Strings.vela`): `repeat`, `join`,
  `surround`. **`std.testing`** (`stdlib/std/testing/Testing.vela`):
  `assertTrue`, `assertFalse`, `assertEqualInt`, `assertEqualString`,
  `assertEqualBool` with descriptive `R004` panic messages.
- **Automatic resolution:** project loader discovers the stdlib root from
  `VELA_STDLIB`, compile-time `VELA_STDLIB_DIR` (Make/CMake), or `./stdlib`,
  loading `std.*` packages only when not found in user classpath roots/archives.
  Loaded stdlib sources behave like normal packages and are embedded in `.vpk`
  archives (`sources/std/...`); missing std modules report `M001`.
- New `tests/stdlib_tests.cpp` (8 tests, 282 total), `examples/stdlib.vela` +
  smoke checks for run/test/`.vpk`; updated `stdlib/README.md`, spec Draft 0.19
  §10, packaging, README, AGENTS, architecture; CLI version is now `0.19.0-dev`.

## [Unreleased] — 0.18.0-dev: built-in test blocks and `vela test`

### Added

- **Test declarations:** contextual top-level `test "name" { statements }`
  blocks with non-empty plain string names (`P001`/`P002` on missing/empty/
  interpolated names, missing body, or `public`), unique across the compiled
  program (`T009`). `test` remains usable as an ordinary identifier elsewhere.
- **Test semantics:** each test body is type-checked as a hidden zero-parameter
  `Void` function in its package/import scope with its own locals (`return;`
  allowed, `break`/`continue` restricted to loops, `this` restricted to class/
  interface contexts, values rejected from `return`); normal diagnostics apply.
  Tests are compiled as `<test:name>` functions appended after regular
  functions and lambdas and are not callable from Vela. `assert` (`R005`) and
  `panic` (`R004`) fail tests.
- **CLI runner:** `vela test <file.vela|file.vpk>` compiles source with
  `require_main=false` (so test-only files work), runs every test in a fresh VM,
  captures output, and reports `ok <name>` / `FAIL <name>` plus `N tests,
  P passed, F failed` (failure diagnostics and captured output on stderr).
  Prints `no tests found` and exits 0 when there are no tests; exits 1 on
  compile/test failure and 2 on usage/I/O/archive errors. `--json` emits
  `{"ok":...,"passed":N,"failed":N,"tests":[{"name":...,"status":"pass"|"fail",
  "error":{...}?}]}`. `.vpk` archives carry tests so `vela test app.vpk` works.
- **Metadata/codec:** `HirProgram::tests` and `BytecodeProgram::tests`
  `{name, function_index}` metadata; `VELC` bumped to version 6 with tests
  encoded after `main_index` and validated on decode (out-of-range test indices
  rejected).
- New `tests/test_blocks_tests.cpp` (19 tests, 274 total), `examples/test_blocks.vela`
  + smoke coverage for pass/fail/JSON/no-tests/`.vpk`; updated spec Draft 0.18
  §4.8, grammar, diagnostics (`P001`/`P002`/`T009`), packaging VELC v6, README,
  AGENTS, architecture, and help; CLI version is now `0.18.0-dev`.

## [Unreleased] — 0.17.0-dev: closures and first-class functions

### Added

- **Function types:** built-in `Func<P1, ..., Pn, R>` types (last type argument
  is the return type; at least one argument required; `Void` allowed only as
  the final return type), nullable `Func<...>?`, nested function types,
  contravariant parameter / covariant return assignability, non-printable
  (`T001`), non-equality (`T005`), non-matchable (`T031`), and reserved `Func`
  type name (`T009`).
- **Lambdas and target typing:** block lambdas `(Type p, ...) { ... }` and
  `() { ... }` with explicit parameter types and no arrows. Expected `Func`
  contexts type-check parameter counts and contravariant parameter types,
  expected return types, and return paths (`T042`/`T008`/`T037`); `T042` covers
  missing target types, signature mismatches, non-callable values, and lambdas
  in field initializers. `break`/`continue` cannot target outer loops (`T020`).
- **Closures and captures:** lambdas snapshot all visible named locals by value
  in deterministic alphabetical order as immutable hidden parameters (`T006` on
  assignment inside the lambda); nested lambdas recursively snapshot enclosing
  lambda locals; lambdas in class/interface methods capture `this` after named
  captures so fields/methods stay live. Named top-level functions can be used
  as zero-capture function values.
- **Indirect calls:** local function values (`f(args)`), chained/expression
  calls (`maker(1)(2)`, `(obj.callback)(args)`), functions returning functions,
  higher-order functions, nullable `Func` narrowing/`!`, and `Result` `?`
  propagation inside `Result`-returning lambdas. Calls evaluate the callee then
  arguments left to right; arity/type mismatches are `T004`/`T001`.
- **Runtime/bytecode/codec:** GC-managed `ClosureObj` with traced captures,
  `MakeClosure`/`CallValue` opcodes with `R090` validation of function indices,
  capture counts, stack depth, arity, and non-Func values, lambda functions
  appended with hidden names `<lambda#N>` and `capture_count`, and `VELC`
  artifact version bumped to 5 with `Func` type and `capture_count`
  serialization.
- New `tests/closure_tests.cpp`, `examples/closures.vela` + smoke coverage;
  updated spec Draft 0.17, grammar, diagnostics (`T042`, `T036`/`T037`/`R090`),
  packaging, README, AGENTS, architecture; CLI version is now `0.17.0-dev`.

## [Unreleased] — 0.16.0-dev: `Result<T, E>` and `?` error propagation

### Added

- **`Result<T, E>` type:** built-in immutable result type with two type
  arguments (success and error payloads), `Void` payload rejection
  (`T003`/`T013`), nullable `Result<T, E>?`, invariant-independent covariant
  payload assignability, recursive `Ok(payload)`/`Err(payload)` printing via
  `print`/`println`/`toString`/interpolation, and rejection of `==`/`!=`
  (`T005`). `Result` is a reserved built-in type name.
- **Constructors:** `Ok(expr)`/`Err(expr)` require a `Result<T, E>` expected
  context (T041 otherwise), check arity (`T004`), reject `Void` payloads
  (`T011`), and check payload assignability (`T001`). `Ok`/`Err` are reserved
  built-in names (`T009`); nested and nullable contexts work
  (`Result<Animal, String> r = Ok(Dog());`).
- **Result patterns:** `Ok(name)`/`Err(name)` and `Ok(_)`/`Err(_)` match
  result variants, bind immutable typed payload locals, and support pattern
  guards. Exhaustiveness requires unguarded `Ok` and `Err` or a catch-all
  (`T033` missing `Ok`/`Err`/`Ok, Err`); guarded arms do not count as coverage
  and earlier unguarded coverage still makes later guarded arms unreachable
  (`T032`); non-Result scrutinees with result patterns are `T032`.
- **Error propagation `?`:** postfix `?` requires a non-nullable
  `Result<T, E>` operand in a function returning non-nullable `Result<U, F>`
  with `E` assignable to `F` (`T041` otherwise), yields `T` on `Ok`, and
  returns the original `Err` early on failure. Works in nested expressions,
  conditions, guards, arguments, and match arms; evaluation order/laziness is
  preserved.
- **Runtime/bytecode/codec:** GC-managed `ResultObj` with traced payload,
  `MakeResult`/`ResultIsOk`/`ResultPayload` opcodes with `R090` malformed
  stack/tag/non-result validation, codec serialization of both payload types,
  and `VELC` artifact version bumped to 4.
- New `tests/result_tests.cpp`, `examples/result.vela` + smoke coverage;
  updated spec Draft 0.16, grammar, diagnostics (`T041`, `T031`–`T033`,
  `T036`), packaging, README, AGENTS, architecture; CLI version is now
  `0.16.0-dev`.

## [Unreleased] — 0.15.0-dev: match pattern guards

### Added

- **Pattern guards:** any `match` pattern may be followed by `if expression`
  before `=>` (`Circle c if c.radius > 10 => ...`, `0 if ready => ...`,
  `Color.Red if urgent => ...`, `_ if allowed() => ...`). Guards are ordinary
  expressions checked as `Bool` (`T007` `match guard must be Bool, found ...`),
  evaluated only after the pattern matches and its bindings are installed, and
  can use those bindings. A `false` guard falls through to the next arm without
  evaluating the guarded arm's value; a `true` guard evaluates the value and
  returns it.
- **Guard-aware coverage and reachability:** guarded arms never contribute to
  exhaustiveness (`T033`) or reachability coverage (`T032`), so a guarded
  catch-all/subtype does not cover later arms or satisfy exhaustiveness, while
  guarded duplicates/subtypes remain reachable. Earlier unguarded coverage still
  makes later guarded arms unreachable.
- **Bytecode/compiler:** pattern guards lower to a guard expression plus a jump
  to the next arm after pattern tests and binding stores; guarded catch-alls do
  not terminate arm compilation. No new opcodes and no `VELC` format change.
- New `tests/pattern_guards_tests.cpp` (parser, sema, VM, cross-package, codec)
  and `examples/pattern_guards.vela` with smoke coverage; spec Draft 0.15,
  grammar, diagnostics, README, and AGENTS updated; CLI version is now
  `0.15.0-dev`.

## [Unreleased] — 0.14.0-dev: type tests and casts (`is`/`as`)

### Added

- **Type tests:** `expr is Type` returns `Bool` (`null` yields `false`) for
  nominal class/interface/enum/record targets, using runtime class hierarchy,
  flattened interface ids, and enum identity. `is` targets cannot be nullable
  (`T040`), operands may be nullable, and static impossibility/non-nominal
  operands or targets report `T040`; unknown targets report `T003`.
- **Casts:** `expr as Type` returns the value with target type on success,
  fails with runtime error `R007` (`type cast failed`) on mismatches, passes
  `null` through for nullable targets (`Dog?`), and fails on `null` for
  non-nullable targets. Casts chain left-to-right (`x as Animal as Dog`).
- **Precedence and flow narrowing:** `is`/`as` are implemented keywords binding
  tighter than comparisons/equality and looser than `+`/`-`. Locals/parameters
  narrow in the true branch of `if (x is T)` and right operand of
  `x is T && ...` (nullable values narrow to non-null target/current types);
  assignments clear narrowing.
- **Runtime/bytecode:** `IsInstance` now handles enum targets and returns false
  for null; new `CastInstance` opcode validates target indices/kinds and
  enforces R007/R090 safety. `VELC` artifact format bumped to version 3.
- New `examples/type_tests.vela`, `tests/type_tests_tests.cpp`, and smoke
  coverage; CLI version is now `0.14.0-dev`.

## [Unreleased] — 0.13.0-dev: top-level visibility

### Added

- **Top-level visibility:** optional `public` modifier before top-level
  `class`, `interface`, `enum`, `record`, `sealed class`/`sealed interface`, and
  function declarations. Top-level declarations are package-private by default
  and remain accessible from any file in the same package; `public` exports them
  to other packages. Top-level `private` is rejected with `P001`.
- **Cross-package enforcement:** single imports of non-public declarations,
  wildcard imports/uses of non-public declarations, fully qualified references,
  `extends`/`implements`, `permits`, and type patterns across packages require
  `public` and otherwise report `M005`. Package/import tests, `.vpk` classpath
  sources, and `examples/package_demo` were updated to export `public` API
  declarations.
- New `tests/top_level_visibility_tests.cpp`; updated package/packaging/default
  method tests and smoke fixtures. CLI version is now `0.13.0-dev`.

## [Unreleased] — 0.12.0-dev: interface default methods

### Added

- **Interface default methods:** interface methods may have bodies
  (`String greet() { return "hello {name()}"; }`). Default bodies are checked
  like methods with `this` typed as the interface, virtual dispatch for
  unqualified/`this.` calls to interface methods, access to parameters/locals and
  top-level functions, and return-path checking (`T008`). Private interface
  methods remain `T035`.
- **Inheritance and conflict rules:** subinterface declarations override
  inherited defaults; more-specific superinterface defaults win in diamonds;
  identically inherited declarations merge. Conflicting inherited defaults or
  abstract+default declarations require an explicit override (`T039`) in both
  interfaces and classes. Class/inherited class methods always override
  interface defaults; classes inherit unique defaults and default methods
  satisfy interface requirements (`T028` still checks signatures/missing
  abstract methods).
- **Runtime/bytecode:** default methods compile to ordinary HIR/bytecode
  functions with hidden `this`; class method tables receive fallback default
  function indices without changing `VELC` v2 layout. Private methods are
  excluded from virtual selector tables and continue to bind directly.
- New `examples/default_methods.vela` and `tests/default_methods_tests.cpp`
  (including cross-package and codec round-trip coverage); CLI version is now
  `0.12.0-dev`.

## [Unreleased] — 0.11.0-dev: sealed types and match patterns

### Added

- **Sealed types:** `sealed class Expr [permits Num, Add] { ... }` and
  `sealed interface Shape [extends ...] [permits Circle, Rect, Group] { ... }`.
  `permits` is contextual (not a keyword) and accepts qualified type names.
  Direct subtypes must be permitted; omitted `permits` implicitly permits direct
  subtypes in the same package and rejects cross-package subtypes (`T038`).
  Permitted interfaces of sealed interfaces must themselves be sealed; invalid,
  duplicate, wrong-kind, or non-direct permits are `T038`. Sealed classes are
  non-instantiable sum roots (`T038` on direct construction) while subclass
  constructors still chain to the parent.
- **Richer `match` patterns:** class/interface/record type patterns
  (`Circle c`, `com.example.Circle c`, `Type _`), bare binding patterns
  (`other => ...`) that capture the scrutinee, immutable per-arm binding locals
  typed as the pattern/scrutinee type, and fully qualified enum patterns.
  `match` scrutinees now include non-null class/interface/record types (`T031`
  message updated). Type compatibility/unknown-type/unreachability checks are
  `T032`; unsealed classes/interfaces require a catch-all or full-type pattern,
  while sealed types are exhaustively checked recursively (including nested
  sealed subinterfaces) with `T033` missing-subtype reporting.
- **Runtime/bytecode:** new `IsInstance` opcode for class-hierarchy and flattened
  interface-id runtime tests; HIR/bytecode classes carry transitive interface
  ids and `interface_count`; `VELC` artifact format bumped to version 2 with the
  new fields and validation. Malformed `IsInstance` bytecode is rejected as
  `R090`.
- New `examples/sealed_match.vela`, `tests/sealed_pattern_tests.cpp`, plus
  cross-package sealed tests in `tests/packages_tests.cpp`. CLI version is now
  `0.11.0-dev`.

## [Unreleased] — 0.10.0-dev: Java-style packages, imports, and .vpk packaging

### Added

- **Packages and imports:** `package a.b.c;` (optional, first declaration per
  file), single imports `import a.b.Name;`, wildcard imports `import a.b.*;`,
  semicolon requirements (`P006`), ordering diagnostics (`P001`), and
  fully qualified type names in type positions, `extends`, and `implements`.
  `package` and `import` are implemented keywords (`import` is no longer
  reserved).
- **Multi-file compilation:** a project loader discovers same-package siblings,
  follows imports through source roots and `.vpk` archives on `-cp`/
  `--classpath`, validates directory/package agreement (`M003`), detects
  unknown imports (`M001`), conflicting/ambiguous imports (`M002`), and archive
  errors (`M004`). New `middle/packages.*` package resolver qualifies top-level
  declarations and rewrites references before sema; entry `main` is selected
  from the entry file's package even when other packages define `main`.
- **Packaging (.vpk):** deterministic stored-only ZIP writer/reader
  (`format/archive.*`), `META-INF/MANIFEST.MF` (`format/manifest.*`),
  `META-INF/vela/program.velc` (`VELC` v1 binary codec with validation and
  source snapshots for runtime diagnostics), and embedded
  `sources/<package path>/*.vela` entries for classpath libraries.
- **Project tooling:** `vela.toml` (`[package]`, `[build]`/`[project]` with
  `main`, `source`, `output`, `library`, comments/strings/booleans),
  `vela build` (source file or project directory, `-o`/`--output`, `--library`),
  `vela list`, `vela run app.vpk`, `vela check app.vpk`, and `.vpk` classpath
  libraries under `-cp`.
- **Examples/tests:** `examples/package_demo/`, `tests/packages_tests.cpp`,
  `tests/format_tests.cpp`, `tests/packaging_tests.cpp`, and smoke coverage for
  project build/list/run and `.vpk` classpath libraries. CLI version is now
  `0.10.0-dev`; docs add `docs/packaging.md`.

## [Unreleased] — 0.9.0-dev: interface inheritance

### Added

- **Interface inheritance:** `interface Child extends ParentA, ParentB { ... }`.
  Unknown/class/self/duplicate/cyclic parents report `T029`; inherited methods
  are flattened into each interface's method set; incompatible redeclarations
  or conflicting inherited signatures report `T030`; classes implementing a
  derived interface must implement all ancestor methods (`T028`).
- Interface values are assignable to their superinterfaces, and class values
  implementing a derived interface are assignable to any ancestor interface.
  Calls through any interface-typed receiver dispatch virtually.
- New `examples/interface_inheritance.vela` and
  `tests/interface_inheritance_tests.cpp`; CLI version is now `0.9.0-dev`.

## [Unreleased] — 0.8.0-dev: null safety

### Added

- **Nullable reference types:** trailing `?` on `String`, `List<T>`, class,
  interface, enum, and record types (`String?`, `List<String?>`, `User?`,
  `Note?`, `Color?`). Applying `?` to `Int`, `Bool`, or `Void` reports `T036`.
  `null` is now an implemented keyword/literal assignable only to nullable
  reference types; non-null values widen implicitly to nullable bases.
- **Null assertions and comparisons:** postfix `x!` unwraps a nullable value,
  aborting with runtime error `R006` (`null assertion failed`) if it is `null`;
  `null` literal usage checked; `==`/`!=` support null tests for any nullable
  value and same-base nullable comparisons for strings, enums, and records.
- **Flow narrowing:** locals/parameters narrow to non-null in `if (x != null)`
  then-branches, `if (x == null)` else-branches, after guard-returning branches,
  in `&&`/`||` short-circuit right operands, and inside `while (x != null)`
  bodies. Assigning to a narrowed local clears narrowing. Fields are not
  narrowed; use `!` or a local copy.
- **Nullable misuse diagnostics:** `T037` for indexing, member access/assignment,
  or method calls on un-narrowed nullable receivers; nullable arguments to
  builtins/operators are rejected as `T001`/`T005`. Nullable values are not
  directly printable; `null` renders as `null` inside lists and records.
- New `examples/null_safety.vela` and `tests/null_safety_tests.cpp`; CLI version
  is now `0.8.0-dev`.

## [Unreleased] — 0.7.0-dev: member visibility

### Added

- **Member visibility:** class fields, primary constructor parameters, and class
  methods accept optional `public` or `private` modifiers (public by default).
  `private` fields and methods are accessible only within their declaring class;
  external access reports `T034`. Interface methods accept optional `public`;
  `private` interface methods report `T035`.
- Private methods are not inherited, are not overridden by subclass methods,
  cannot satisfy interface methods (`T028`), and bind directly instead of using
  virtual dispatch. A subclass method that reduces an inherited public method to
  `private` reports `T035`. Visibility modifiers at top level report `P001`.
- New `examples/visibility.vela` and `tests/visibility_tests.cpp`; CLI version is
  now `0.7.0-dev`.

## [Unreleased] — 0.6.0-dev: records

### Added

- **Record declarations:** `record Point(Int x, Int y);` (trailing comma
  allowed; `record Empty();` allowed). Record names share the top-level
  namespace (`T009`), components must have unique names (`T009`), and the
  declaration requires a terminating semicolon (`P006`).
- **Record values:** constructor-call syntax `Point(1, 2)`, immutable component
  reads `p.x` (`T025` on assignment), structural `==`/`!=` recursing through
  nested records, and `Name(component, ...)` formatting in `print`/`println`/
  `toString`/interpolation. Records work in variables, fields, parameters,
  returns, and `List<Record>`.
- New `examples/records.vela` and `tests/record_tests.cpp`; CLI version is now
  `0.6.0-dev`. `print`/`toString` type-error messages now list
  `Int, Bool, String, List, Enum, or Record`.
- Roadmap expanded to cover **TUI applications** alongside GUI
  (`docs/gui-roadmap.md`).

## [Unreleased] — 0.5.0-dev: enums and match expressions

### Added

- **Enum declarations:** `enum Color { Red, Green, Blue }` (comma-separated,
  optional trailing comma, `;` also accepted as separator). Constants accessed
  as `Color.Red`; duplicate value/name conflicts reported (`T009`); unknown
  constants are `T023`. Enum values are GC-managed `EnumObj` values, printable as
  `Enum.Value`, support `==`/`!=` by enum identity, and can be stored in
  variables, fields, lists, parameters, and returns.
- **`match` expressions:** `match (value) { pattern => expression, ... }` with
  integer (including negative), string, bool, enum-constant, and `_` wildcard
  patterns; comma-separated arms; common result type with expected-type
  propagation and `Never` arm support; duplicate/unreachable arm diagnostics
  (`T032`); non-exhaustive match diagnostics (`T033`) for enums, `Bool`, and
  `Int`/`String` without a wildcard; matchable-type validation (`T031`).
  Compiles to hidden scrutinee slot + equality tests + jumps.
- New `examples/enums.vela` and `tests/enum_match_tests.cpp`; CLI version is now
  `0.5.0-dev`.

## [Unreleased] — 0.4.0-dev: type-first syntax + inheritance

### Changed (breaking)

- **New Java-like, type-first syntax** (0.4.0):
  - Declarations are `[final] Type name = expression;`; `val`/`var` and local
    type inference are removed. Mutable is the default; `final` is immutable.
  - The `fun` keyword and `->` return arrow are removed: functions and methods are
    `ReturnType name(params) { ... }`; interface methods are `ReturnType name();`.
  - Parameters, constructor fields, and loop variables are type-first:
    `Int add(Int a, Int b)`, `class Point(final Int x, Int y)`,
    `for (Int i in 0..5)`.
  - Semicolons are required after statements, fields, and interface signatures;
    newlines are ordinary whitespace. `P006` now reports a missing semicolon.
  - `this` and class/interface/`extends`/`implements`/`final` keywords updated;
    `fun`, `val`, `var` are ordinary identifiers now.
  - `Void main()` is the required entry point; `T010` messages updated.
  - `for` loops require an explicit loop-variable type; list loop variables must
    be able to hold the element type (`T001`), range loop variables must be `Int`
    (`T018`).
  - `T006` note now refers to `final` and method locals instead of `val`/`var`.
- CLI version is now `0.4.0-dev`.

### Added (inheritance)

- **Class inheritance:** `class Child(...) extends Parent(args)`, constructor
  chaining, inherited fields/methods, field hiding, override signature validation
  (`T030`), hierarchy validation (`T029`), virtual dispatch through class and
  interface receivers with parent-chain table lookup, and inherited interface
  implementations. All constructor parameters are fields (`final` = immutable).
- New examples/tests: `examples/inheritance.vela`, `tests/inheritance_tests.cpp`.

## [0.3.0-dev] — M2 + M3 core (in progress)

### Added

- **Garbage-collected heap:** precise non-moving mark-and-sweep heap
  (`src/vm/heap.*`) with `GcObject`, `StringObj`, `ListObj`, root marking, and
  geometric collection thresholds. Runtime strings are now immutable heap objects;
  compile-time constants are materialised into heap values per run.
- **GC stress tests:** collection during string-heavy loops, live string
  preservation across calls, heap marking of nested lists, and repeatable VM runs
  (`tests/gc_tests.cpp`).
- `VmOptions::gc_threshold` and `Vm::heap()` so tests and embedders can configure
  and inspect heap behaviour; `Vm` now resets its heap and constant pools per run.
- **String interpolation:** `"value = {expr}"` with arbitrary single-line
  expressions, nested strings/interpolations, and `{{` / `}}` literal brace escapes.
  Interpolations desugar to `toString(...)` calls and string concatenation, with
  inner expressions re-lexed at their original source locations for precise
  diagnostics. New lexical codes `L006` (unmatched `}`) and `L007` (unterminated
  interpolation).
- **`toString(value)` builtin** for `Int`, `Bool`, and `String`, returning `String`;
  reserved like `print`/`println`.
- **Lists (`List<T>`) on the GC heap:** `ListObj` runtime object, generic `List<T>`
  type syntax (nested types supported), list literals `[1, 2, 3]` with inference,
  element type checking, empty literals via expected type, indexing `xs[i]`, index
  assignment `xs[i] = v`, `len(list)`, `push(list, value)`, and recursive list
  printing/interpolation. New bytecodes `MakeList`, `ListGet`, `ListSet`, `ListLen`;
  runtime `R003` for out-of-range indices; new diagnostics `T014`, `T015`, `T016`,
  `T018`, `T019`, `P009`; `T003` now validates type arguments.
- **`for` loops:** `for (x in list)` and half-open `for (i in start..end)`, lowered
  to explicit loop and hidden slots. Bounds/iterables are evaluated once; list
  length is checked each iteration; loop variables are immutable. Lexer additions:
  `[`, `]`, `..`.
- **Classes (core OOP):** top-level `class` declarations with primary constructor
  parameters (`class Point(val x: Int, var y: Int)`), typed body fields with
  initializers, methods, `this`, member field access/assignment, method calls
  (including chaining), implicit `this` for bare fields/methods, and constructor
  calls (`Point(1, 2)`). Defined initialization order with checks for reading fields
  before initialization (`T022`), rejecting `this` in field initializers (`T021`),
  immutable field assignment (`T025`), and unknown members/methods (`T023`, `T024`).
  Instances are GC-managed `InstanceObj`s; new bytecodes `Dup`, `NewObject`,
  `GetField`, `SetField`; class metadata in bytecode; generated initializer functions
  for body fields; class names share the top-level namespace with functions and
  built-in type names. `examples/classes.vela` added.
- **Class inheritance and virtual dispatch:** `class Child(...) extends Parent(args)`
  (parent args optional when the parent constructor takes none); all instance method
  calls dispatch virtually by selector with parent-chain lookup in the VM; inherited
  fields/methods, field hiding, override signature validation (`T030`), parent
  constructor arity/argument checks (`T004`/`T001`), and hierarchy validation
  (`T029` for unknown parents, extending an interface, self-extension, cycles).
  Constructor-only parameters (`class Dog(name: String) extends Animal(name)`) let
  subclasses forward values without storing duplicate fields. Constructors are now
  real functions taking `this` + arguments and run parent construction before child
  fields. Inherited interface implementations count for assignability.
- **Interfaces and virtual dispatch:** `interface` declarations with method
  signatures; `class ... implements A, B` clauses; implementation verification
  (missing methods and signature mismatches are `T028`, unknown/duplicate
  interfaces `T027`); implicit class-to-implemented-interface assignability in all
  typed contexts (lists remain invariant); dynamic dispatch through interface
  receivers via new `CallVirtual` bytecode and per-class method tables indexed by
  selector ids. Canonical `examples/shapes.vela` added.
- **`panic(message)` and `assert(condition)` builtins:** `panic` evaluates a
  `String` message and aborts with `R004` (`panic: <message>`); its expression has
  the bottom type `Never`, which is assignable to every type and counts as a return
  path. `assert` aborts with `R005` (`assertion failed`) when its `Bool` argument
  is false. Both are reserved builtin names; new tests in `tests/panic_tests.cpp`.
- **Loop control:** `break` and `continue` for `while`/`for` loops, with proper
  nested-loop handling; `continue` in `for` loops performs the advancement step.
  Using either outside a loop is `T020`.
- **Examples and smoke coverage:** `examples/lists.vela`, `examples/loops.vela`,
  `examples/fizzbuzz.vela`; GC tests for nested lists under pressure.

### Changed

- `Value` in `ir/value.hpp` now stores GC pointers for strings/lists; bytecode
  constants use the separate compile-time `ConstantValue` variant.
- **Breaking (pre-1.0):** unescaped `{` and `}` in string literals are now
  interpolation syntax; literal braces must be written `{{` and `}}`.
- `toString`, `print`, and `println` now accept `List` values (formatted as
  `[a, b]`); `len` and `push` are reserved builtin names. Builtin type-error messages
  list printable types as `Int, Bool, String, or List`.
- Version reported by the CLI is now `0.3.0-dev` (`M3-dev`).
- Lexer accepts `.` (member access) and `this` as a keyword; function/method calls
  accept trailing commas; `interface` and `implements` are now parsed.

## [0.1.0] — 2026-12-20 — M1 vertical slice

The first end-to-end slice of the compiler, VM, and CLI. This is a development
release: the M1 language subset is stable enough to write small programs, but
major features (OOP, generics, modules, GC) are still ahead.

### Added

- **Compiler pipeline:** hand-written lexer, recursive-descent parser, type checker
  and HIR lowering, bytecode compiler, stack-based VM, driven by `compile_program`.
- **Language subset:**
  - `fun` declarations with typed parameters, optional `-> ReturnType` (`Void`
    implicit), forward references, recursion, and duplicate/builtin-name checks.
  - `val` / `var` declarations with inference or explicit type; initializer required;
    `val` and parameters immutable.
  - Types `Int` (defined wrapping 64-bit two's complement), `Bool`, `String`
    (immutable UTF-8 bytes), `Void`; no implicit conversions or truthiness.
  - Expressions: `+ - * / %`, unary `- !`, `< <= > >=`, `== !=`, short-circuit
    `&& ||`, calls, grouping parentheses, string concatenation with `+`.
  - Statements: variable declarations, assignment, `if` / `else if` / `else`,
    `while`, `return`, nested blocks, expression statements; newline-terminated
    (semicolons rejected with a hint).
  - Lexical scoping, block shadowing, line and block comments, integer separators
    (`1_000_000`), string escapes (`\n \r \t \\ \" \0`).
  - Builtins `print` and `println`.
- **Diagnostics:** stable codes `L001–L005`, `P001–P008`, `T001–T013`, `R001–R002`,
  `R090–R091`, `I001–I002`; spans with carets; `did you mean` suggestions for names
  and types; text and JSON output; return-path checking; runtime stack traces with
  source locations.
- **CLI:** `vela run <file>`, `vela check <file>`, `vela version`, `vela help`,
  `--json`; exit codes 0/1/2. Runtime diagnostics go to stderr and keep stdout clean
  for program output.
- **Build/tests:** `Makefile` (including `SAN=1` and `SAN=ubsan`) and
  `CMakeLists.txt` (with `VELA_SANITIZE`, CTest unit + smoke tests),
  warnings-as-errors with RTTI disabled, header-only test harness, 77 unit tests,
  and `scripts/smoke.sh` covering examples, error exit codes, and JSON output.
  GitHub Actions workflow (`.github/workflows/ci.yml`) runs CMake/CTest on Linux,
  macOS, and Windows plus a sanitizer job.
- **Docs:** `README.md`, `docs/spec.md`, `docs/grammar.ebnf`,
  `docs/diagnostics.md`, `docs/architecture.md`, `AGENTS.md`, `LICENSE`.
- **Examples:** `hello.vela`, `factorial.vela`, `fibonacci.vela`, `tour.vela`.

### Known limitations

- No classes, interfaces, inheritance, records/enums, match, generics, modules,
  `for`, collections, closures, string interpolation, null safety, `Result`/`?`/
  `panic`, or test blocks yet.
- Strings are copied `std::string` values inside the VM; the GC-managed heap arrives
  in M2.
- AST/HIR use `unique_ptr` ownership rather than arenas yet.
- Bytecode is an in-memory instruction struct stream; no module serialization or
  verifier yet (the VM validates at runtime).
- No call-depth or memory limits; unbounded recursion can exhaust host memory.
- No formatter, REPL, LSP, package manager, or agent/MCP tooling yet.
- AddressSanitizer may be unavailable in constrained sandboxes; UBSan (`SAN=ubsan`)
  ran clean during M1 verification.
