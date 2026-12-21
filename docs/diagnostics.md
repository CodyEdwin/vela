# Vela Diagnostics Reference

Diagnostic codes are stable identifiers. Messages may be reworded; a code's meaning
does not change. New checks receive new codes. Unknown internal failures use the
`I` range.

## Output formats

### Text

`vela check file.vela` writes plain text to **stdout**.
`vela run file.vela` writes compile and runtime diagnostics to **stderr**, keeping
stdout clean for program output.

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
| `P001` | Expected a specific token (missing name, `(`, `)`, `=`, `{`, `,`, etc.) |
| `P002` | Expected an expression |
| `P003` | Expected `}` to close a block |
| `P004` | Expected a type name |
| `P006` | Statement/declaration must end with a newline; semicolons are rejected with a hint |
| `P007` | A keyword reserved for a future milestone was used where a statement/declaration/expression was expected |
| `P008` | Expected a top-level function declaration starting with `fun` |

The parser recovers at statement and top-level boundaries so multiple independent
syntax errors can be reported in one run. Compilation stops after the parsing phase
if any `P` error occurred.

## Type and name diagnostics (`T`)

| Code | Meaning | Typical message |
|---|---|---|
| `T001` | Type mismatch | `type mismatch: expected Int, found String` |
| `T001` | Assignment type mismatch | `type mismatch in assignment: expected Int, found String` |
| `T001` | Argument type mismatch | `argument 2 to 'add' expects Int, found String` |
| `T001` | Builtin argument type | `print expects Int, Bool, or String, found Void` |
| `T002` | Undefined variable or function, with a suggestion when one is close | `undefined variable 'lenght'; did you mean 'length'?` |
| `T002` | Function used as a value | `undefined variable 'helper'; 'helper' is a function — did you mean 'helper()'?` |
| `T003` | Unknown type name | `unknown type 'int'; did you mean 'Int'?` |
| `T004` | Wrong number of arguments | `function 'add' expects 2 arguments, found 1` |
| `T005` | Invalid operand type(s) for an operator | `operator '+' expects two Ints or two Strings, found Int and String` |
| `T006` | Assignment to an immutable variable or parameter | `cannot assign to immutable variable 'x'` (note explains `val` vs `var`) |
| `T007` | Condition is not `Bool` | `condition must be Bool, found Int` |
| `T008` | Return errors: missing return value, wrong return type, value returned from `Void`, or not all paths return | `function 'f' must return a value of type Int on all paths` |
| `T009` | Duplicate declaration (function, parameter, local), or a function name conflicting with a builtin | `duplicate function 'f'` |
| `T010` | Missing or invalid `main` | `program must define 'fun main()'` |
| `T011` | A `Void` expression used where a value is required (variable initialization) | `cannot bind a Void value to a variable; 'x' needs a value` |
| `T013` | `Void` used as a variable or parameter type | `type Void is only allowed as a function return type` |

Name suggestions use edit distance (threshold 1 for names up to four characters, 2
otherwise) over the visible names; ties are broken lexicographically, so results are
deterministic.

## Runtime diagnostics (`R`)

Runtime errors abort execution. They are reported as `error` diagnostics; the
innermost frame supplies the source span and each caller frame becomes a note
`at function (file:line:column)`.

| Code | Meaning | Message |
|---|---|---|
| `R001` | Integer division by zero | `division by zero` |
| `R002` | Integer remainder by zero | `remainder by zero` |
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

Warnings and additional ranges (`M` for modules, `G` for generics, `C` for
capabilities) will be documented here when implemented. Version 0.1.0 emits no
warnings.
