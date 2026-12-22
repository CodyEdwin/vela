# Vela Architecture

This document describes how the Vela compiler and runtime are structured, the C++
rules that keep them maintainable, and where the M1 implementation deliberately
differs from the long-term design.

## Implementation language and build

- **C++23**, no third-party runtime dependencies (standard library only).
- **Make** (`Makefile`) is a zero-dependency developer build; **CMake** is the
  primary build for CI and IDEs. Both compile with warnings-as-errors.
- Libraries follow the dependency direction of the pipeline:

```
vela_common  ←  vela_format  ←  vela_middle  ←  vela (CLI)
vela_common  ←  vela_front   ←  vela_middle
vela_common  ←  vela_vm      (vela_vm includes ir/bytecode.hpp only)
```

- `src/common`: source files (`SourceFile`, `SourceManager`, `Span`), diagnostics
  (`Diagnostic`, `DiagnosticBag`), text/JSON rendering, version constants.
- `src/ir`: shared intermediate representations — `builtins.hpp` (`BuiltinKind`),
  `operators.hpp` (`UnaryOp`, `BinaryOp`), `type.hpp` (`Type`), `hir.hpp` (typed,
  name-resolved HIR), `bytecode.hpp` (opcodes, instruction stream), `value.hpp`
  (runtime `Value`).
- `src/front`: `token`, `lexer`, `ast`, `ast_json` (pre-sema JSON AST
  serializer for `vela ast`), `parser`, `sema` (type checker + HIR lowering).
- `src/format`: `archive` (stored ZIP `.vpk` reader/writer), `bytecode_codec`
  (`VELC` v6 artifact encode/decode plus source snapshots), `manifest`
  (`META-INF/MANIFEST.MF` and `vela.toml` parsers).
- `src/middle`: `packages` (package/import resolution and qualified-name
  rewriting), `project` (source/classpath/.vpk loader with package validation),
  `bytecode_compiler` (HIR → bytecode), and `pipeline` (`compile_program`,
  `compile_units`).
- `src/vm`: stack VM, runtime errors and stack traces.
- `src/cli`: the `vela` executable (`run`, `check`, `test`, `repl`, `ast`,
  `build`, `list`, `version`, `help`, `--json`, `-cp`, `-o`, `--library`) and
  the REPL implementation in `cli/repl.cpp`.
- `tests/`: unit tests using the small header-only harness in
  `tests/test_framework.hpp`; `tests/test_helpers.hpp` compiles/runs snippets
  in-process and inspects diagnostics and runtime errors.

## Pipeline

```
source text
   │  SourceManager::add (BOM strip, CRLF/CR → LF, line index)
   ▼
SourceFile ──► Lexer ──► vector<Token>        lexical errors: L001–L005
   │
   ▼
Parser ──► CompilationUnits ──► PackageResolver ──► merged Program
   │                             syntax errors: P001–P008; package/import errors: M001–M003
   ▼
TypeChecker (sema) ──► HirProgram             type/name errors: T001–T037
   │
   ▼
BytecodeCompiler ──► BytecodeProgram
   │
   ▼
Vm::run ──► output + optional RuntimeError    runtime errors: R001, R002, R090, R091
```

Each phase is gated on the previous phase succeeding without errors: the pipeline
stops after lexing if any `L` error was recorded, after parsing if any `P` error,
and after sema if any `T` error. This avoids cascades from a broken token stream or
AST. Lexer, parser, and type checker all continue after individual errors within
their phase and are designed to report multiple diagnostics per run.

### Lexer

- Hand-written scanner over normalised source. Emits a `Newline` token for every
  line break (including one inside a block comment); always terminates with
  `EndOfFile`.
- Tokens carry `Span{file, begin, end}` byte offsets (`end` exclusive), an optional
  lexeme/decoded string, and an integer value.
- Reserved keywords are tokenized now so future syntax gets clear errors (`P007`)
  instead of being parsed as identifiers.
- Lexer never throws for malformed input; malformed constructs become diagnostics
  and scanning resumes.

### Parser

- Hand-written recursive descent; binary operators use precedence-climbing style
  loops (one function per precedence level). All AST nodes are `unique_ptr`-owned
  and tagged with `ExprKind` / `StmtKind`; no RTTI or `dynamic_cast` is used.
- Statements are semicolon-terminated; newlines are ordinary whitespace. Lexer
  emits no newline tokens. `expect_semicolon` reports `P006` with the expected
  `;` message and does not consume the offending token so the next declaration can
  parse. Stray semicolons are accepted as empty statements/members.
- Type-first declarations are disambiguated with lookahead: a type (possibly
  generic, e.g. `List<Int>`) followed by a name and `=` starts a variable/field
  declaration; a type followed by a name and `(` starts a function/method.
  Interface members and top-level declarations use the same type-first rule.
- Error recovery: blocks synchronize to the next `;` or `}`; top level
  synchronizes to the next class/interface/reserved keyword or a plausible
  type-name-`(` function start. Missing `}` produces `P003` and keeps the partial
  block.

### Type checker and HIR

- Two passes over functions: registration (names, signatures, duplicates,
  builtins, `main` shape) then body checking.
- Produces a typed HIR where every variable reference is a resolved frame slot
  (`HirLocal`) and every call is resolved to either a function index or a builtin.
  HIR statements are flattened per block; lexical scopes are used only during
  checking, because slot numbers are unique and persist for the whole function.
- Locals and parameters receive sequential slots starting at 0 (parameters first).
  Inner-block declarations get fresh slots; shadowing works by resolving names
  through a stack of scope maps. The initializer is checked before the new variable
  is inserted into the current scope.
- Flow analysis for return checking is intentionally simple and local:
  `check_statements` returns whether any statement always returns; an `if` always
  returns iff it has an `else` and both branches do; loops never do. It does not
  track constant conditions or `while (true)`. This is documented in the spec.
- Error recovery produces `HirErrorExpr` (type `Error`) so checking can continue
  without emitting cascaded type errors. A program with any error returns
  `std::nullopt` instead of HIR.
- Name suggestions use bounded Levenshtein distance with deterministic tie-breaking
  so diagnostics are reproducible.

### Bytecode

Stack machine with the `Instruction{op, a, b, offset}` layout:

- `offset` is the source byte offset for runtime error locations; decode it through
  the function's `FileId` and `SourceManager` for line/column.
- Locals and parameters live in the frame's base region of the operand stack.
  Caller pushes arguments left-to-right; `Call` sets the callee's `base` to the
  first argument and extends the stack with `Unit` for remaining locals.
- `Return` pops the result, truncates the stack to `base`, pops the frame, and
  pushes the result onto the caller.
- `&&` / `||` compile to jumps plus a constant result with short-circuit semantics.
  `if`/`while` use `JumpIfFalse`/`Jump` with absolute instruction indices patched
  after emission.
- `match` compiles each arm as pattern test (equality, `IsInstance`, or
  `ResultIsOk`) followed by binding slots and an optional guard jump: a failing
  pattern or guard jumps to the next arm, and only a passing arm evaluates its
  value. Guarded catch-alls do not stop arm compilation; unguarded catch-alls do.
- `ClosureObj` holds a function index and a vector of captured `Value`s; the GC
  traces every capture. `CallValue` validates the closure, capture count, and
  arity, then rewrites the stack region `[closure, args...]` into
  `[captures..., args...]` so the closure function's normal frame layout and
  `GetLocal` accesses work unchanged.
- `Result<T, E>` values are GC-managed objects with a variant bool and one
  payload `Value`; the GC traces the payload. `MakeResult` constructs `Ok`/`Err`,
  `ResultIsOk` tests the variant, and `ResultPayload` extracts the payload.
  Postfix `?` compiles to `Dup`, `ResultIsOk`, `JumpIfFalse` to an early `Return`
  of the original `Err` result object, `ResultPayload` on the success path, and
  a jump around the early-return branch. VELC v5 added `capture_count` to
  functions, serialized `Func` signatures, and validated the
  `MakeClosure`/`CallValue` opcode numbers. VELC v6 adds top-level test metadata
  `{name, function_index}` and validates test function indices on decode.
- Lambdas are compiled as hidden functions appended after ordinary functions.
  Their leading parameters are captured values (`HirFunction::capture_count`),
  followed by declared parameters; `MakeClosure` captures outer stack slots and
  `CallValue` calls the closure in place. `Func` types serialize parameter and
  return types in the function signature.
- The standard library lives in `stdlib/std/` as ordinary Vela packages. The
  project loader discovers its root from `VELA_STDLIB`, compile-time
  `VELA_STDLIB_DIR`, or `./stdlib`, and only falls back to it for `std.*`
  packages not found in user classpath roots/archives.
- Generic functions keep a zero-parameter placeholder HIR/bytecode slot at the
  template's registered index. Calls infer concrete type arguments and queue
  specializations; `process_generic_instances` checks each specialization with
  a `type_substitutions_` map (fixpoint for nested/recursive calls), and HIR
  layout is regular placeholders/functions, lambdas, test functions, then
  specialization functions; pending generic `HirCall` indices are patched at
  finalization. `VELC` v6 is unchanged because specializations are ordinary
  concrete functions.
- Top-level test blocks are checked as hidden `<test:name>` functions appended
  after ordinary functions and lambdas; `HirProgram::tests`/`BytecodeProgram::tests`
  carry `{name, function_index}` metadata. The `vela test` runner copies the
  bytecode program per test and points `main_index` at the test function so each
  test runs in a fresh VM.
- Every function ends with a default value of its return type and `Return`, so even
  paths sema proved unreachable leave the stack balanced.
- Constants are deduplicated within a function via `values_equal`.

### VM

- `Vm::run()` returns `std::expected<void, RuntimeError>`; guest runtime errors are
  values, not host exceptions.
- Malformed bytecode is handled defensively: constant/local indices, stack depth,
  jump targets, callee arity, builtin IDs, and operand types are all checked.
  Violations return `R090`/`R091` rather than invoking undefined behaviour.
- `RuntimeError.trace` is collected innermost-first. The top frame uses the failing
  instruction's offset; caller frames use the offset of the `Call` instruction they
  are currently executing (the one before their saved `ip`).
- Signed arithmetic wraps via unsigned operations to avoid C++ signed-overflow UB.
  Division overflow and `INT64_MIN % -1` are special-cased.

## C++ rules

| Area | Rule |
|---|---|
| User errors | Never host exceptions. Front end: `DiagnosticBag` + `std::optional`. VM: `std::expected<void, RuntimeError>`. |
| Host exceptions | Only allowed for fatal host failures such as `std::bad_alloc`. |
| RTTI | Disabled (`-fno-rtti` / `/GR-`). Dispatch through explicit `Kind` tags and `static_cast`. |
| Ownership | `std::unique_ptr` in AST/HIR trees; containers own their elements; no owning raw pointers, no manual `new`/`delete`. |
| Guest values vs host values | `ir/value.hpp`'s `Value` is the guest value. Never expose host object layout to guest semantics. |
| Static initialization | No non-trivial global constructors. |
| Determinism | Do not iterate `std::unordered_map` where output order is observable (bytecode order, diagnostics, docs); sort or make it deterministic. |
| Warnings | `-Wall -Wextra -Wpedantic -Wconversion -Wshadow=local -Werror` on GCC/Clang; `/W4 /WX /permissive-` on MSVC. `-Wshadow=local` keeps local-shadowing checks without constructor-parameter noise. |
| Tests | Every behaviour change needs a unit test; CLI/example changes update `scripts/smoke.sh`. |
| Diagnostic codes | Stable; add new codes to `docs/diagnostics.md` when introducing them. |

Sanitizers (`SAN=1` for Make, `-DVELA_SANITIZE=ON` for CMake) enable ASan and UBSan.
If AddressSanitizer cannot reserve shadow memory in a sandbox, use `SAN=ubsan`
(`make clean && make check SAN=ubsan`) to run UndefinedBehaviorSanitizer alone.

## M1 implementation notes and deliberate deviations

The long-term design in the roadmap calls for an arena-allocated AST, a GC-managed
heap, arena-allocated HIR, and a serialized/verified bytecode format. M1 keeps the
vertical slice small and correct, and defers these without changing the pipeline:

- **AST and HIR allocation:** `std::unique_ptr` trees, not `std::pmr` arenas yet.
  Arena allocation will be introduced with the module loader / larger AST or when
  profiling shows a need.
- **Runtime values and GC:** runtime strings live on a precise, non-moving
  mark-and-sweep heap (`src/vm/heap.*`). `Value` holds non-owning pointers to
  `StringObj`/`ListObj`; compile-time constants stay as `ConstantValue`
  (`std::string`) and are materialised into heap strings when a function is loaded.
  The VM collects at instruction boundaries, with the value stack and all
  materialised constant pools as roots. No collection happens inside an instruction,
  so raw pointers held across an allocation within one instruction are safe.
  M2/M3 extend this heap with lists (`ListObj`, `MakeList`/`ListGet`/`ListSet`/
  `ListLen` bytecodes) and class instances (`InstanceObj` holding a class id and
  field slots (`NewObject`/`Dup`/`GetField`/`SetField`/`CallVirtual`). Every class
  has a constructor function (`this` in slot 0 plus constructor parameters): it
  evaluates and calls the parent constructor first (if any), stores primary
  fields from parameters, then runs body-field initializers. Instantiation emits
  `NewObject` (allocate), `Dup`, argument evaluation, a direct constructor `Call`,
  and `Pop`. All source-level method calls compile to `CallVirtual`; the VM looks
  up the selector in the instance's class method table and walks `parent_index`
  until it finds an implementation. Interface and class method names are interned
  into `BytecodeProgram::selectors` before body compilation. List iteration and
  ranges are lowered to jumps plus hidden frame slots in sema/HIR, so the VM has
  no special loop opcodes. Enums are represented by `EnumObj` constants
  (`enum_index`, `value_index`, display string) materialized from
  `ConstantValue::EnumConstant`; `match` compiles to a hidden scrutinee slot,
  equality tests against pattern constants, jumps, and a typed fallback. Records
  reuse `InstanceObj` with a `is_record` flag and type-name metadata, giving
  structural equality and `Name(...)` printing without new opcodes. `private`
  methods are checked statically and emitted as direct `Call` instructions
  rather than `CallVirtual`, so subclass methods with the same name cannot
  intercept calls inside the declaring class. Nullable references are tracked in
  `Type::nullable`; sema narrows local slots in a side map, lowers `x!` to
  `HirNonNull`/`AssertNonNull` (runtime `R006` on a `NullValue`), and stores
  `NullValue` as a GC-inert constant. Interface inheritance is resolved during
  sema (`finalize_interfaces` validates parents/cycles and flattens inherited
  method signatures into each interface); virtual dispatch still uses method
  names/selectors, so no new opcodes are needed. Sealed hierarchies are validated
  in `finalize_sealed_types` (permit closure and non-instantiability). HIR/bytecode
  classes carry transitive interface ids (`interface_ids`, `interface_count`,
  encoded in `VELC` v2); class/interface type patterns lower to `IsInstance`
  opcodes (class id or interface id) that walk the runtime class chain, and
  binding/type patterns store into per-arm local slots. Interface default
  methods are compiled as ordinary functions with the receiver in slot 0;
  `finalize_interfaces` flattens most-specific defaults, classes resolve
  `effective_defaults` (class methods always win), and BytecodeCompiler seeds
  class method tables with inherited default function indices so `CallVirtual`
  dispatches without new opcodes. Private methods are omitted from virtual
  selector tables because their calls bind directly. The package resolver also
  tracks top-level `public` flags per symbol: same-package lookups see every
  declaration, while cross-package imports, wildcard searches, and qualified
  type references only resolve `public` symbols (otherwise `M005`). M5/M6 may
  tune the GC (generational/compaction) if benchmarks justify it.
- **Bytecode format:** in-memory `Instruction` structs. A compact byte encoding,
  module serialization (`.velc`), and a bytecode verifier come with the agent/sandbox
  milestone. Runtime checks in the VM provide safety in the meantime.
- **Call stack limits:** frames live on the host heap (`std::vector<Frame>`), so
  guest recursion does not consume the C++ call stack. There is no configured depth
  or memory limit yet; M6 adds sandbox limits.
- **Error model:** recoverable failures use `Result<T, E>` values with `Ok`/`Err`
  constructors, `Ok`/`Err` match patterns, and `?` early-return propagation;
  `panic`/`assert` remain for fatal bugs. There is no exception/unwinding
  mechanism; runtime errors such as division by zero abort with a diagnostic.
- **`main` requirement:** `TypeChecker::check` and `compile_program` accept
  `require_main` (default true). The CLI always requires `main`; this parameter is
  what future library/module compilation will use (and what the REPL passes as
  `false` when validating declarations).
- **`std::expected`/C++23:** requires GCC 13+, Clang 17+, MSVC 19.3x+. No fallback
  shim is provided.

### REPL

`vela repl` (`src/cli/repl.cpp`) is a line-oriented client of the existing
front end/middle end/VM rather than a separate interpreter. It keeps two source
buffers for the session: accumulated imports and accumulated top-level
declarations. Each new input is first parse-probed to classify it as an import,
declaration, or runtime input (statement if it ends with `;`, expression
otherwise). Declaration/import candidates are validated by writing the full
session snapshot to a temporary `repl.vela` inside a per-session temp directory
and compiling it through `compile_project` with `require_main=false`; on
failure the candidate is rolled back and diagnostics rendered with `<repl>` as
the entry source name (`ProjectOptions::entry_display_name`).

Runtime inputs are appended to a generated `Void main` wrapper (expressions
wrap the expression in `println(...)`) and compiled through the same project
loader, so classpath roots/archives and `std.*` resolution work unchanged. Each
evaluation constructs a fresh `Vm` and heap, so no runtime state is shared
between inputs. Multiline completeness is computed by a lightweight scanner
that tracks delimiters, interpolation-aware string literals, comments, trailing
operators, and declaration/control/function headers; it does not run sema.
Prompts and the
banner are emitted only when stdin is a TTY. The temp directory is removed on
exit, and `:reset` clears both source buffers and any pending multiline input.

`vela ast <file.vela>` uses the front-layer `ast_to_json` serializer from
`front/ast_json.*`. `vela test` compiles with `require_main=false` and runs
each test function in a fresh VM by copying the bytecode program and overriding
`main_index`.

## Testing strategy

- **Unit tests** (`tests/*.cpp`): source mapping and renderers, lexer tokens and
  errors, parser structure/precedence/recovery, sema diagnostics and suggestions,
  VM semantics, overflow/division edge cases, runtime traces, malformed bytecode.
- **In-process integration helper** (`tests/test_helpers.hpp`): compiles and runs
  snippets, returning output, error code/message, stack frames, and diagnostics.
- **Smoke script** (`scripts/smoke.sh`): runs the real `bin/vela` binary against
  examples, checks output and exit codes for compile and runtime errors, and
  validates `--json` output.
- **Sanitizers and fuzzing**: sanitizer builds in CI; libFuzzer targets for the
  lexer/parser and VM are planned (the lexer/parser accept arbitrary byte strings
  by design).

## Class type system notes

Class types are nominal by their package-qualified internal name (the package
resolver rewrites imported/same-package names before sema; unique per package,
not globally).
Methods are ordinary functions with the receiver as a hidden slot-0 parameter.
All method calls use `CallVirtual` with a selector id looked up in a per-class
`method_table`, walking parent classes for inherited implementations. The bytecode
compiler interns interface and class method names into `BytecodeProgram::selectors`
before compiling function bodies. Field offsets are assigned ancestors-first;
field hiding gives the subclass field a new slot while parent methods keep using
the parent slot. Interface default methods and interface extension are future
work. Field slots are indices in the instance's `fields` vector.

## Roadmap hooks

- Closures (`Func`, lambdas, `ClosureObj`, `MakeClosure`/`CallValue`) are
  implemented in 0.17; user-defined generics/modules remain future work.
- Remaining M3 (interfaces, inheritance, records/enums, pattern matching, null
  safety) adds virtual dispatch/interface tables, nominal subtyping, and nullable
  reference types to `Type` and the runtime class descriptors.
- M4 (generics/modules) adds runtime type descriptors and a module loader around
  `compile_program`; HIR already separates resolution from lowering.
- M5/M6 tooling builds on HIR and the deterministic diagnostic/suggestion
  infrastructure; `vela ast` and `vela repl` are implemented in 0.20/0.22, and
  `vela symbols`, `vela doc --json`, formatter, and `vela mcp` remain future work.
