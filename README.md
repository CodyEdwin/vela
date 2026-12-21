# Vela

**Vela** is a statically typed, object-oriented programming language designed to feel
familiar to Java developers while fixing Java's historical sharp edges — and to be
easy for AI agents to generate, check, and run safely.

The compiler, bytecode VM, and toolchain are written from scratch in C++23 with no
runtime dependencies beyond the C++ standard library. The language itself is also
called Vela; the compiler binary is `vela`.

> **Status: M1 complete, M2 in progress.** The full pipeline works end to end:
> lexer → parser → type checker → HIR → bytecode → GC-managed VM. The runtime has
> a precise mark-and-sweep heap for strings, plus string interpolation and
> `toString`; lists, closures, `for` loops, `Result`/`panic`, OOP, generics, modules,
> and the AI/agent tooling are planned next — see [Roadmap](#roadmap).

### New in M2 (in progress)

```vela
fun main() {
    val name = "Vela"
    val squares: List<Int> = []
    for (i in 1..6) {
        push(squares, i * i)
    }
    println("{name} squares: {squares}")
    println("first={squares[0]} last={squares[len(squares) - 1]}")
    println("nested: {"inner {1 + 2}"} and {{literal braces}}")
}
```

Outputs:

```
Vela squares: [1, 4, 9, 16, 25]
first=1 last=25
nested: inner 3 and {literal braces}
```

M2 also adds a precise mark-and-sweep garbage collector for heap strings and
lists, `toString`, `len`, `push`, list indexing/assignment, and `for` loops over
lists and half-open ranges (`for (i in start..end)`). See the [Roadmap](#roadmap).

## Quick start

Requires a C++23 compiler (GCC 13+, Clang 17+, or MSVC 19.3x+).

```sh
make            # builds bin/vela
make test       # runs the unit test suite
make smoke      # runs the example programs through the CLI
make check      # test + smoke
```

CMake is also supported (and is the primary build for CI):

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

On single-config generators (Make/Ninja) the binary is `build/vela`; on multi-config
generators (Visual Studio) it is `build/Release/vela.exe`. CTest runs the unit tests
and, on Unix, the smoke script against the built binary. CI (`.github/workflows/ci.yml`)
builds and tests on Linux, macOS, and Windows and runs a sanitizer job.

Sanitizer build: `make clean && make test SAN=1` (ASan+UBSan) or `SAN=ubsan`
(UBSan only); CMake: `-DVELA_SANITIZE=ON`.

## Usage

```sh
vela run examples/hello.vela      # compile and run
vela check examples/tour.vela     # type-check only
vela check --json bad.vela        # machine-readable diagnostics (stdout)
vela run --json broken.vela       # JSON diagnostics on stderr, program output on stdout
vela version
vela help
```

Exit codes: `0` success, `1` compile or runtime error, `2` usage or I/O error.

### Hello, Vela

```vela
fun main() {
    println("Hello, Vela!")
}
```

### A small tour of what works today

```vela
fun classify(n: Int) -> String {
    if (n < 0) {
        return "negative"
    } else if (n == 0) {
        return "zero"
    } else {
        return "positive"
    }
}

fun fib(n: Int) -> Int {
    if (n < 2) {
        return n
    }
    return fib(n - 1) + fib(n - 2)
}

fun main() {
    val greeting = "Hello"
    val name = "Vela"
    println(greeting + ", " + name + "!")

    var i = 0
    while (i < 10) {
        println(fib(i))
        i = i + 1
    }
    println(classify(-7))
}
```

More examples live in [`examples/`](examples): `hello.vela`, `factorial.vela`,
`fibonacci.vela`, `tour.vela`, `lists.vela`, `loops.vela`, and `fizzbuzz.vela`.

### Diagnostics

Compile errors are precise, carry a stable code, and suggest fixes:

```
error[T002]: undefined variable 'lenght'; did you mean 'length'?
 --> examples/typo.vela:3:13
  |
3 |     println(lenght)
  |             ^^^^^^
```

`--json` emits a single JSON document:

```json
{"ok":false,"diagnostics":[{"code":"T002","severity":"error","message":"undefined variable 'lenght'; did you mean 'length'?","file":"examples/typo.vela","line":3,"column":13,"endLine":3,"endColumn":19,"offset":42,"length":6,"notes":[]}]}
```

Runtime errors include a source location and a stack trace:

```
error[R001]: division by zero
 --> examples/div.vela:2:12
  |
2 |     return a / b
  |            ^
  = note: at main (examples/div.vela:8:13)
```

## What M1 includes

- `val` / `var` with inference and explicit type annotations; `val` and parameters are immutable
- Types `Int` (wrapping 64-bit two's complement), `Bool`, `String` (UTF-8, immutable), `Void`
- Top-level functions with forward references and recursion (`fun name(a: Int) -> Int { ... }`)
- Expressions: `+ - * / %`, unary `- !`, comparisons, `== !=`, short-circuit `&& ||`, calls, parentheses
- Statements: variable declarations, assignment, `if` / `else if` / `else`, `while`, `return`, nested blocks, expression statements
- Lexical scoping and shadowing; block comments and line comments
- Builtins `print` and `println`
- Type checking with `Void` safety, return-path checking, useful name suggestions
- Stack-based bytecode VM with runtime safety checks and stack traces
- Text and JSON diagnostics, CLI with `run` / `check`, unit tests and smoke tests

### Not implemented yet

Classes, interfaces, inheritance, `record`, `enum`, `sealed`, pattern matching,
user-defined generics, modules/imports, `Map` and other collections, closures,
`Result`/`?`/`panic`, null safety, standard library modules, formatter, package
manager, test blocks, capability sandbox, LSP, and `vela mcp`. Reserved keywords
such as `class`, `match`, and `import` are tokenized now but report a clear
"reserved for a future version" error.

GUI applications are a planned first-class use case; see
[`docs/gui-roadmap.md`](docs/gui-roadmap.md) for how native modules, a declarative
UI toolkit, and headless testing fit into the milestones.

## Design decisions (locked for v0.x)

1. **C++23** for implementation; no heavy dependencies.
2. **Newline-terminated statements**, no semicolons; braces always required. Newlines
   after a binary operator or `=` continue the expression; a newline inside `(...)`
   is ignored.
3. **Errors are values, panics are bugs** — `Result<T, E>` with `?` for recoverable
   failures and `panic` for programmer errors (planned for M2/M3). M1 runtime errors
   abort the program with a diagnostic; there is no catch mechanism yet.
4. **Custom stack bytecode VM** first; no native codegen or JIT in v1.
5. **No implicit conversions and no truthiness.** Conditions must be `Bool`.
6. **Linux-first**, portable C++ for macOS/Windows.
7. **Concurrency deferred** past v1.

## Roadmap

- **M0 — Foundations (done):** repo, build, CI-ready test setup, diagnostic engine, spec.
- **M1 — Hello world end-to-end (done):** lexer, parser, sema, HIR, bytecode, VM,
  primitives, functions, control flow, diagnostics, CLI.
- **M2 — Real programs:** GC-managed heap objects, lists/maps/arrays, `for`, closures,
  string interpolation, `Result`/`?`/`panic`.
- **M3 — OOP and safety:** classes, interfaces, records/enums/sealed types, exhaustive
  `match`, null safety, visibility, constructors.
- **M4 — Scale:** reified generics, modules/imports, standard library, built-in test blocks.
- **M5 — Tooling:** formatter, project manifest, dependency resolution, JSON AST/docs, REPL.
- **M6 — Agent layer:** capability manifests, sandbox limits, bytecode verifier, `vela mcp`.
- **M7 — Later:** LSP, debugger, structured concurrency, optional native backend.

## Project layout

```
src/
  common/   source files, spans, diagnostics, text/JSON rendering
  ir/       types, operators, typed HIR, bytecode definitions, runtime values
  front/    tokens, lexer, AST, parser, type checker (sema)
  middle/   bytecode compiler, compile pipeline
  vm/       stack VM, runtime errors and stack traces
  cli/      vela executable
stdlib/     planned core modules (partly written in Vela itself)
tests/      unit, conformance, diagnostic goldens, fuzz targets (M1: unit)
docs/       specification, grammar, diagnostics reference, architecture
examples/   sample programs
scripts/    smoke test runner
```

See [`docs/architecture.md`](docs/architecture.md) for how the pieces fit together and
[`AGENTS.md`](AGENTS.md) for contribution rules, including for AI agents.

## Documentation

- [`docs/spec.md`](docs/spec.md) — language specification for the M1 subset
- [`docs/grammar.ebnf`](docs/grammar.ebnf) — grammar
- [`docs/diagnostics.md`](docs/diagnostics.md) — diagnostic codes and JSON schema
- [`docs/architecture.md`](docs/architecture.md) — compiler/runtime design and C++ rules
- [`docs/gui-roadmap.md`](docs/gui-roadmap.md) — how GUI apps will be built on native modules and a Vela UI toolkit
- [`CHANGELOG.md`](CHANGELOG.md) — release notes

## License

MIT — see [`LICENSE`](LICENSE).
