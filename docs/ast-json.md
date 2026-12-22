# JSON AST Output

`vela ast <file.vela>` parses a single Vela source file and prints its
pre-sema syntax tree as pretty-printed JSON (2-space indentation, one trailing
newline on stdout). It does not type-check, resolve packages/imports, or
require a `main` function. A `.vpk` archive is rejected because this command
inspects source syntax only.

```
vela ast examples/ast.vela > ast.json
vela ast --json broken.vela   # parse errors as JSON diagnostics on stderr
```

Exit codes: `0` success, `1` lex/parse error (diagnostics on stderr using the
normal text or `--json` diagnostic formats), `2` usage/I/O errors or a `.vpk`
input.

## Conventions

- Every node is an object with a `"kind"` discriminator and, except `Program`,
  a `"span"` field.
- Field order is deterministic (insertion order), so repeated runs over the
  same source produce identical bytes.
- Optional fields are always present as `null`: `package`, function/interface
  `returnType`/`body`, `guard`, `elseBranch`, `iterable`/range bounds, etc.
- Strings use standard JSON escaping (`json_escape`), including quotes,
  backslashes, control characters, and newlines in source strings/test names.
- Names, type names, and package qualifiers are emitted exactly as parsed,
  before package resolution/qualification.
- Operators include both the source symbol and an enum-style name:
  `UnaryExpr`: `"op": "-"|"!"`, `"opName": "Neg"|"Not"`;
  `BinaryExpr`: `"op": "+"|"-"|"*"|"/"|"%"|"=="|"!="|"<"|"<="|">"|">="|"&&"|"||"`,
  `"opName": "Add"|"Sub"|"Mul"|"Div"|"Mod"|"Eq"|"NotEq"|"Lt"|"LtEq"|"Gt"|"GtEq"|"And"|"Or"`.

### Spans

A valid span is:

```json
{
  "file": "examples/ast.vela",
  "start": {"offset": 0, "line": 1, "column": 1},
  "end": {"offset": 4, "line": 1, "column": 5}
}
```

`offset` is the 0-based byte offset in the normalized source (BOM stripped,
newlines normalized to `\n`); `line`/`column` are 1-based positions in that
source. `end` is exclusive. Invalid/missing spans are `null` (for example on a
synthetic `TypeRef{}` in library use).

## Node reference

Top-level `Program`:

| Field | Type | Notes |
|---|---|---|
| `kind` | string | `"Program"` |
| `package` | `PackageDecl` or null | `name`, `parts`, `span` |
| `imports` | `ImportDecl[]` | `name`, `segments`, `wildcard`, `span` |
| `functions` | `FunctionDecl[]` | top-level functions |
| `classes` | `ClassDecl[]` | classes |
| `interfaces` | `InterfaceDecl[]` | interfaces |
| `enums` | `EnumDecl[]` | enums |
| `records` | `RecordDecl[]` | records |
| `tests` | `TestDecl[]` | top-level `test` blocks (`name`, `body`, `span`) |

Declarations:

- `FunctionDecl`: `name`, `public`, `private`, `typeParams` (string array;
  type parameters for top-level generic functions), `params` (`Param[]`:
  `name`, `type`, `span`), `returnType` (`TypeRef` or null), `body`
  (`BlockStmt` or null), `span`.
- `TypeRef`: `name`, `args` (`TypeRef[]`), `nullable`, `span`.
- `ClassDecl`: `name`, `public`, `sealed`, `permits` (`InterfaceRef[]`),
  `ctorParams` (`ClassCtorParam[]`: `final`, `private`, `name`, `type`, `span`),
  `parent` (`ParentRef` `{name, args, span}` or null), `interfaces`
  (`InterfaceRef[]`), `fields` (`ClassFieldDecl[]`: `final`, `private`, `name`,
  `type`, `init`, `span`), `methods` (`FunctionDecl[]`), `span`.
- `InterfaceDecl`: `name`, `public`, `sealed`, `parents`, `permits`,
  `methods` (`InterfaceMethodDecl[]`: `name`, `private`, `params`,
  `returnType`, `body`, `span`), `span`.
- `EnumDecl`: `name`, `public`, `values` (`EnumValueDecl[]`: `name`, `span`),
  `span`.
- `RecordDecl`: `name`, `public`, `components` (`RecordComponent[]`: `name`,
  `type`, `span`), `span`.
- `TestDecl`: `name`, `body`, `span`.

Statements (`kind` names): `BlockStmt` (`statements`, `span`),
`VarDeclStmt` (`final`, `name`, `type`, `init`, `span`), `AssignStmt` (`name`,
`value`, `span`), `IndexAssignStmt` (`target`, `index`, `value`, `span`),
`MemberAssignStmt` (`receiver`, `member`, `value`, `span`), `IfStmt` (`cond`,
`thenBlock`, `elseBranch`, `span`), `WhileStmt` (`cond`, `body`, `span`),
`ForStmt` (`varType`, `name`, `isRange`, `iterable`, `rangeStart`, `rangeEnd`,
`body`, `span`), `BreakStmt`/`ContinueStmt` (`span`), `ReturnStmt` (`value`,
`span`), `ExprStmt` (`expr`, `span`).

Expressions (`kind` names): `IntLitExpr` (`value`), `BoolLitExpr` (`value`),
`StringLitExpr` (`value`), `NullLitExpr`, `NameExpr` (`name`), `ThisExpr`,
`UnaryExpr` (`op`, `opName`, `operand`), `BinaryExpr` (`op`, `opName`, `lhs`,
`rhs`), `CallExpr` (`callee`, `calleeSpan`, `args`), `CallValueExpr` (`target`,
`args`), `ListLitExpr` (`elements`), `IndexExpr` (`target`, `index`),
`MemberExpr` (`receiver`, `name`, `nameSpan`), `MethodCallExpr` (`receiver`,
`name`, `nameSpan`, `args`), `MatchExpr` (`scrutinee`, `arms`; `MatchArm`:
`pattern`, `guard`, `value`, `span`), `NonNullExpr` (`operand`), `IsExpr`/
`AsExpr` (`operand`, `type`), `TryExpr` (`operand`), `LambdaExpr` (`params`
(`LambdaParam[]`: `name`, `type`, `span`), `body`). All carry `span`.

Patterns are `"kind": "Pattern"` with `"patternKind"` one of `Wildcard`,
`IntLit` (`value`), `BoolLit` (`value`), `StringLit` (`value`), `EnumValue`
(`enumName`, `valueName`), `Type` (`typeName`, `bindingName`), `Binding`
(`bindingName`), `ResultOk`/`ResultErr` (`bindingName`), plus `span`.

## Library API

C++ embedders can call:

```cpp
#include "front/ast_json.hpp"
std::string json = vela::ast_to_json(program, sources);
```

No trailing newline is included by the library function; the CLI adds one.
