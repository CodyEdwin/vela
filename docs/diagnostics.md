# Vela Diagnostics Reference

Diagnostic codes are stable identifiers. Messages may be reworded; a code's meaning
does not change. New checks receive new codes. Unknown internal failures use the
`I` range.

## Output formats

### Text

`vela check file.vela` writes plain text to **stdout**.
`vela run file.vela` writes compile and runtime diagnostics to **stderr**, keeping
stdout clean for program output.
`vela repl` also writes compile and runtime diagnostics to **stderr** as text,
using `<repl>` as the source file name; errors leave the session running and do
not change the exit code (`0` on normal EOF or `:quit`/`:exit`). If the temporary
REPL workspace cannot be created, `vela repl` reports an error and exits with
code `2`.

```
error[T002]: undefined variable 'lenght'; did you mean 'length'?
 --> examples/typo.vela:3:13
  |
3 |     println(lenght)
  |             ^^^^^^
  = note: ...
```

The header contains severity, code, and message. When the diagnostic has a valid
span, the renderer prints `--> file:line:column`, the source line, carets under the
span (multiple lines highlight the first line to its end), and any notes. Tabs in
the prefix are preserved so carets align. Diagnostics without a location print only
the header and notes.

### JSON

`--json` emits one JSON document with this shape:

```json
{
  "ok": false,
  "diagnostics": [
    {
      "code": "T001",
      "severity": "error",
      "message": "type mismatch: expected Int, found String",
      "file": "examples/bad.vela",
      "line": 4,
      "column": 21,
      "endLine": 4,
      "endColumn": 26,
      "offset": 57,
      "length": 5,
      "notes": []
    }
  ]
}
```

- The document is compact (no pretty-printing) and followed by a newline.
- `ok` is `true` iff no diagnostic in the array has severity `error`.
- `severity` is `"error"`, `"warning"`, or `"note"`.
- `file` is the path passed to the CLI. `line` and `column` are 1-based; `endLine`
  and `endColumn` are exclusive end positions. `offset` is the 0-based byte offset in
  the normalised source and `length` is the span length in bytes.
- Location fields are `null` when the diagnostic has no source span.
- `notes` is an array of plain strings (stack-trace callers, previous declaration
  locations, hints).
- `vela check --json` writes the document to **stdout**.
- `vela run --json` writes the document to **stderr**, so stdout remains exactly the
  program's output. On success nothing is written to stderr.

## Exit codes

| Code | Meaning |
|---|---|
| `0` | Success |
| `1` | Compile error or runtime error |
| `2` | CLI usage error or file I/O error |

## Lexical diagnostics (`L`)

| Code | Meaning | Example message |
|---|---|---|
| `L001` | Unexpected character | `unexpected character '&'; did you mean '&&'?` |
| `L002` | Unterminated string literal | `unterminated string literal (strings cannot span lines)` |
| `L003` | Invalid string escape | `invalid escape sequence '\q'` |
| `L004` | Invalid integer literal | `integer literal is too large for Int (maximum is 9223372036854775807)` |
| `L004` | Invalid digit separator | `invalid digit separator in integer literal` |
| `L004` | Invalid integer suffix | `invalid suffix on integer literal` |
| `L005` | Unterminated block comment | `unterminated block comment` |
| `L006` | Unmatched `}` in a string literal | `unmatched '}' in string literal; use '}}' to write a literal '}'` |
| `L007` | Unterminated `{...}` interpolation | `unterminated interpolation in string literal (interpolations cannot span lines)` |

Lexing always continues after an error. The token stream always ends with
`EndOfFile`. Compilation stops after the lexing phase if any `L` error occurred.

## Syntax diagnostics (`P`)

| Code | Meaning |
|---|---|
| `P001` | Expected a specific token (missing name, `(`, `)`, `=`, `{`, `,`, etc.), including malformed `test` declarations (missing/empty name, missing body, public test) |
| `P002` | Expected an expression, including interpolated test names in `test` declarations |
| `P003` | Expected `}` to close a block |
| `P004` | Expected a type name |
| `P006` | Missing semicolon after a statement or signature | `expected ';' after statement, found '}'` |
| `P007` | A keyword reserved for a future milestone was used where a statement/declaration/expression was expected |
| `P008` | Expected a top-level declaration starting with a return type, `class`, or `interface` | `expected a declaration starting with a return type, 'class', or 'interface', found '123'` |
| `P009` | Invalid assignment target (only variables, list elements, and fields are assignable) | `invalid assignment target; only variables, list elements, and fields can be assigned` |

The parser recovers at statement and top-level boundaries so multiple independent
syntax errors can be reported in one run. Compilation stops after the parsing phase
if any `P` error occurred.

## Type and name diagnostics (`T`)

| Code | Meaning | Typical message |
|---|---|---|
| `T001` | Type mismatch | `type mismatch: expected Int, found String` |
| `T001` | Assignment type mismatch | `type mismatch in assignment: expected Int, found String` |
| `T001` | Argument type mismatch | `argument 2 to 'add' expects Int, found String` |
| `T001` | Builtin argument type or general type mismatch | `print expects Int, Bool, String, List, Enum, or Record, found Void` |
| `T001` | List element mismatch | `list element type mismatch: expected Int, found String` |
| `T001` | Push type mismatch / non-list first argument | `cannot push String to List<Int>` / `push expects a List as its first argument, found Int` |
| `T001` | `len` argument type | `len expects a List or String, found Int` |
| `T001` | Constructor/method argument or field initializer/assignment mismatch | `constructor argument 1 of 'Point' expects Int, found String` / `field 'x' initializer type mismatch: expected Int, found String` |
| `T001` | `panic`/`assert` argument type | `panic expects a String message, found Int` / `assert expects Bool, found Int` |
| `T002` | Undefined variable or function, with a suggestion when one is close | `undefined variable 'lenght'; did you mean 'length'?` |
| `T002` | Function used as a value | `undefined variable 'helper'; 'helper' is a function — did you mean 'helper()'?` |
| `T003` | Unknown type name, wrong number of type arguments, or type arguments on a non-generic type | `unknown type 'int'; did you mean 'Int'?` / `type 'List' requires exactly one type argument, e.g. List<Int>` |
| `T004` | Wrong number of arguments | `function 'add' expects 2 arguments, found 1` |
| `T004` | Wrong constructor/method argument count | `class 'Point' constructor expects 2 arguments, found 3` / `method 'Point.distance' expects 1 argument, found 0` |
| `T005` | Invalid operand type(s) for an operator | `operator '+' expects two Ints or two Strings, found Int and String` |
| `T006` | Assignment to an immutable variable, parameter, or loop variable | `cannot assign to immutable variable 'x'` (note explains `final` and parameters; loop variables are immutable) |
| `T007` | Condition (including a `match` guard) is not `Bool` | `condition must be Bool, found Int` / `match guard must be Bool, found Int` |
| `T008` | Return errors: missing return value, wrong return type, value returned from `Void`, or not all paths return | `function 'f' must return a value of type Int on all paths` |
| `T009` | Duplicate declaration (class, function, field, method, parameter, local, test name), or a function/class name conflicting with a builtin or each other | `duplicate class 'Empty'` / `duplicate field 'a' in class 'Dup'` / `duplicate test 'same'` |
| `T010` | Missing or invalid `main` (generic `main` is invalid) | `program must define 'Void main()'` / `main must be declared as 'Void main()' with no parameters and return type Void` |
| `T011` | A `Void` expression used where a value is required (list element, push, index assignment, `Ok`/`Err` payload) | `cannot store a Void value in a list` / `cannot store a Void value in a Result` |
| `T013` | `Void` used as a variable, parameter, or list element type | `type Void is only allowed as a function return type` |
| `T014` | Empty list literal without a known `List<T>` type | `cannot infer the type of an empty list; add an element or a List<T> annotation` |
| `T015` | Indexing or index assignment on a non-list value | `cannot index a value of type Int; only List supports indexing` |
| `T016` | List index is not `Int` | `list index must be Int, found String` |
| `T018` | `for` range bound or loop variable is not `Int` | `for range start must be Int, found String` / `for range loop variable must be Int, found String` |
| `T019` | `for` iterable is not a `List` | `for-in expects a List, found Int` |
| `T001` | `for-in` loop variable cannot hold the list element type | `for-in loop variable of type Int cannot hold list element type String` |
| `T020` | `break` or `continue` outside a loop | `'break' can only be used inside a loop` |
| `T021` | Invalid use of `this` (outside a method, in a field initializer, or in a parent constructor call) | `'this' is only valid inside a method` / `'this' cannot be used in a field initializer` / `'this' cannot be used in a parent constructor call` |
| `T022` | A field is read in an initializer before it has been initialized | `field 'later' is used before it is initialized` |
| `T023` | Unknown field, unknown enum constant, or member access on a non-class value | `type 'Point' has no field 'z'` / `enum 'Color' has no value 'Purple'` / `cannot access field 'x' on type Int` |
| `T024` | Unknown method or method call on a non-class value | `type 'Point' has no method 'foo'` / `cannot call method 'foo' on type Int` |
| `T025` | Assignment to an immutable (`final`) field | `cannot assign to immutable field 'value'` |
| `T027` | `implements` clause names an unknown interface or repeats an interface | `unknown interface 'Nope'` / `class 'A' implements interface 'I' more than once` |
| `T028` | Class does not implement an interface method (including inherited interface methods) with the required signature | `class 'Missing' does not implement method 'name' required by interface 'Shape'` |
| `T029` | Invalid `extends` clause (unknown parent, class/interface mismatch, self-extension, duplicate parent, cycle) | `unknown parent class 'Nope'` / `unknown parent interface 'Nope'` / `interface 'Self' cannot extend itself` / `cyclic interface inheritance involving 'A'` |
| `T030` | Method override or interface method redeclaration/merge has an incompatible signature | `method 'B.f' overrides 'A.f' with an incompatible signature` / `interface method 'C.same' conflicts with inherited method from 'B' with an incompatible signature` |
| `T031` | `match` scrutinee is not matchable (only `Int`, `Bool`, `String`, enum, non-null class/interface/Result) | `cannot match on a value of type List<Int> (matchable: Int, Bool, String, enum, class, interface, Result)` |
| `T032` | Invalid, mismatched, unknown, or unreachable `match` pattern (literals, enum constants, class/interface type patterns, result `Ok`/`Err` patterns, bindings); guard-aware reachability | `unreachable match arm` / `unknown type 'Nope' in match pattern` / `match pattern of type Int does not match scrutinee type Color` / `match pattern type 'Int' must be a class or interface type` |
| `T033` | Non-exhaustive `match` (literals, enums, unsealed classes, sealed hierarchies, `Result<T, E>` needing unguarded `Ok`/`Err`); guarded arms do not count toward coverage | `non-exhaustive match on 'Color': missing Green` / `non-exhaustive match on Base: add a wildcard '_' arm` / `non-exhaustive match on sealed type 'S': missing B` |
| `T034` | Access to a `private` field or method from outside its declaring class | `field 'balance' of class 'Account' is private` / `method 'Account.log' is private` |
| `T035` | Invalid visibility declaration or override | `interface method 'Named.hidden' cannot be private` / `method 'Bad.name' cannot reduce visibility of inherited method 'Account.name'` |
| `T036` | `?` applied to a type that cannot be nullable | `type 'Int?' is invalid: only String, List, Result, Func, class, interface, enum, and record types can be nullable` |
| `T037` | Nullable value used without a null check, or invalid non-null assertion | `cannot access field 'name' on nullable type User?; check for null or use '!'` / `cannot index a nullable value of type List<Int>?; check for null or use '!'` / `cannot apply '!' to null` |
| `T038` | Invalid sealed type declaration, unpermitted subtype, or direct instantiation of a sealed class | `unknown permitted type 'Nope' in sealed class 'S'` / `class 'B' extends sealed class 'S' but is not permitted; add it to 'permits'` / `sealed class 'Expr' cannot be instantiated directly` |
| `T039` | Conflicting/ambiguous interface default methods or default/abstract declarations in an interface or class | `interface 'K' inherits conflicting default methods for 'd' from 'I' and 'J'; override 'd' in 'K'` / `class 'C' inherits abstract and default declarations for 'd'` |
| `T040` | Invalid type test/cast operand or target, nullable `is` target, or impossible test/cast | `type test requires a nominal class, interface, enum, or record operand, found Int` / `type test between 'Animal' and 'Size' can never succeed` / `type test target cannot be nullable; test for null separately` |
| `T041` | Invalid `Result` constructor context or `?` error-propagation usage | `cannot infer the Result type of 'Ok(...)'; add a Result<T, E> annotation` / `error propagation '?' can only be used in a function returning Result<T, E>; current return type is Int` / `error propagation '?' error type mismatch: expression has Int, but the function returns Result<Int, String>` |
| `T042` | Invalid lambda, function type/value, or indirect call usage | `cannot infer the type of a lambda; add a Func<..., R> annotation` / `lambda parameter 'd' of type Dog cannot accept expected parameter type Animal` / `cannot call a value of type Int; only Func values are callable` / `lambdas are not allowed in field initializers` |
| `T043` | Invalid generic function declaration, type-parameter use, inference, or instantiation | `duplicate type parameter 'T'` / `conflicting type argument inference for 'T': Int vs String` / `cannot infer type parameter 'T' for generic function 'make'; use it in a parameter type` / `generic function 'identity' cannot be used as a value` / `argument type Int does not match parameter type List` / `too many generic function instantiations (limit 1024)` |

Name suggestions use edit distance (threshold 1 for names up to four characters, 2
otherwise) over the visible names; ties are broken lexicographically, so results are
deterministic.

## Module and package diagnostics (`M`)

| Code | Meaning | Message |
|---|---|---|
| `M001` | Unknown package or declaration in an import, or malformed import | `unknown package 'missing.pkg' in import` / `cannot import 'missing.pkg.Thing': unknown package 'missing.pkg'` / `package 'p.a' has no declaration 'Nope'` |
| `M002` | Conflicting imports, import/package conflict, or ambiguous wildcard reference | `import of 'Thing' from 'p.b' conflicts with import from 'p.a'` / `imported declaration 'Thing' conflicts with declaration in package 'p.own'` / `reference to 'Tool' is ambiguous between packages 'p.a' and 'p.b'` |
| `M003` | Source file package declaration does not match its package directory | `package declaration 'wrong.pkg' does not match package directory 'com.example.util' for file '...'` |
| `M004` | A `.vpk` classpath archive could not be read or validated | `cannot read archive 'broken.vpk': missing ZIP end-of-central-directory record` |
| `M005` | Reference or import of a package-private top-level declaration from another package | `declaration 'Hidden' in package 'p.lib' is not public and cannot be imported` / `declaration 'Hidden' in package 'p.lib' is not public` |

## Runtime diagnostics (`R`)

Runtime errors abort execution. They are reported as `error` diagnostics; the
innermost frame supplies the source span and each caller frame becomes a note
`at function (file:line:column)`.

| Code | Meaning | Message |
|---|---|---|
| `R001` | Integer division by zero | `division by zero` |
| `R002` | Integer remainder by zero | `remainder by zero` |
| `R003` | List index out of range in `xs[i]` or `xs[i] = v` | `list index 5 out of range (length 3)` |
| `R004` | `panic(message)` executed | `panic: <message>` |
| `R005` | `assert(condition)` evaluated to `false` | `assertion failed` |
| `R006` | Non-null assertion `x!` evaluated on `null` | `null assertion failed` |
| `R007` | Type cast `as` failed (null to non-null target or mismatched runtime type) | `type cast failed` |
| `R090` | The VM detected malformed or internally inconsistent bytecode (defence in depth; compiler output never triggers this) | `invalid bytecode: ...` |
| `R091` | Entry point metadata is missing or invalid | `program has no valid entry point` |

`INT64_MIN / -1` and `INT64_MIN % -1` are defined and do not raise runtime errors
(see `docs/spec.md` §5.2).

## Internal diagnostics (`I`)

| Code | Meaning |
|---|---|
| `I001` | `compile_program` was given an invalid source file id |
| `I002` | Bytecode generation failed unexpectedly |

## Reserved for future milestones

Warnings and additional ranges (`G` for generics, `C` for capabilities) will be
documented here when implemented. The current development version emits no
warnings.

## Syntax history

Version 0.4.0 replaced `val`/`var` with `final` and type-first declarations
(`Int x = 1;`), removed the `fun` keyword and `->` return arrow
(`Int add(Int a, Int b) { ... }`), made semicolons required, and made newlines
ordinary whitespace. `P006` now reports missing semicolons (it previously
rejected semicolons).
