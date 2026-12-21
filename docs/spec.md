# Vela Language Specification — Draft 0.3 (M2/M3 in progress)

This document specifies Vela as implemented by the current development milestone
(M2 plus the core of M3). It is the normative reference for what `vela` accepts
today. Features described in the roadmap are not part of this draft unless stated
otherwise.

Status: **implemented and tested** for the features described below. Anything not
listed under "Out of scope" is normative. Diagnostics referenced by code are listed
in [`diagnostics.md`](diagnostics.md).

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

  Keywords other than `break`, `class`, `continue`, `else`, `false`, `for`, `fun`,
  `if`, `implements` (only valid in a class header), `in` (only valid in a `for`
  header), `interface`, `return`, `this`, `true`, `val`, `var`, and `while` are
  reserved for future milestones. They produce `P007` when used where a statement
  or top-level declaration is expected; in expression position they produce
  `P002`.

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
- Every interpolated expression must have a printable type (`Int`, `Bool`, `String`,
  or `List<...>`); otherwise the `toString` call reports `T001`.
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
| `List<T>` | Mutable, growable sequence of `T` values. See §5.5. |
| class type | A nominal type named by a `class` declaration (e.g. `Point`). Values are references to GC-managed instances. See §4.3 and §5.6. |
| interface type | A nominal type named by an `interface` declaration (e.g. `Shape`). Values are references to instances of classes that implement the interface. See §4.4. |
| `Void` | Result type of expressions with no value. Only allowed as a function return type. |

Rules:

- There are no implicit conversions between types.
- There is no truthiness: conditions must have type `Bool`.
- `Void` is not a first-class value. It may not be the type of a variable or
  parameter (`T013`), and a `Void` expression may not be bound to a variable
  (`T011`), stored in a list (`T011`), returned as a value, or used as an operand.
- Type names are case-sensitive (`T003`). The built-in type names are `Int`, `Bool`,
  `String`, `Void`, and `List`. `List` requires exactly one type argument
  (`List<Int>`); other built-in types take none. An unknown name is `T003`.
- Printable types are `Int`, `Bool`, `String`, and `List<T>` (lists print their
  elements recursively). `==` and `!=` are defined for `Int`, `Bool`, and `String`
  only; lists and class instances currently reject equality with `T005`.
- There is an internal bottom type `Never`, the type of expressions that never
  produce a value (`panic(...)`). It cannot be written in source annotations.
  A `Never` expression is assignable to every type, so
  `val x: Int = panic("...")` and `return panic("...")` are valid, and an
  expression statement whose expression has type `Never` counts as a return path
  for return-path checking.
- Type names can be nested, e.g. `List<List<Int>>` or `List<Point>`.
- A class or interface name becomes a type name. Top-level names (classes, interfaces,
  functions, builtins, built-in type names) share one namespace: duplicates and
  collisions are `T009`. Class and interface types may not take type arguments
  (`T003`). They can refer to themselves and to types declared later in the file.
- **Assignability:** a value of class type `C` is implicitly usable where an
  interface type `I` is expected exactly when `C` directly lists `I` in its
  `implements` clause. All other combinations require identical types. In
  particular, there is no class inheritance yet, interfaces do not extend other
  interfaces, and `List<T>` is invariant (`List<Rect>` is not assignable to
  `List<Shape>`), although individual elements of a `List<Shape>` literal or a
  `push` to it may be any class implementing `Shape`.
- Assignability is checked for variable initializers, assignments, field
  initializers/assignments, return values, function/method/constructor arguments,
  list literal elements, index assignment, and `push` values.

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
- If the annotation or another expected-type context (assignment, return, argument
  of a known parameter type, index assignment) is `List<T>`, an empty list literal
  `[]` takes that type. An empty list literal with no `List<T>` expected type is
  `T014`.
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

### 4.3 Classes

```
class Point(var x: Int, var y: Int) {
    var label: String = "point"
    val origin_distance_squared: Int = x * x + y * y // may read primary fields

    fun translate(dx: Int, dy: Int) {
        x = x + dx         // mutable primary field
        this.y = y + dy    // explicit `this`
        label = "moved"    // mutable body field
    }

    fun describe() -> String {
        return "{label}({x}, {y})" // implicit fields inside interpolation
    }
}
```

Declaration syntax:

```
class Name [ ( ("val" | "var") param: Type, ... ) ] {
    ("val" | "var") field: Type = expression
    fun method(params) [ -> ReturnType ] { ... }
}
```

- **Primary constructor parameters** are declared in the class header with `val`
  or `var` and an explicit type. They become fields, in order, at the front of the
  field layout. `val` fields are immutable; `var` fields are mutable.
- **Body fields** are declared with `val`/`var`, an explicit type, and an
  initializer expression. They follow the primary fields in declaration order.
- **Methods** are declared like top-level functions. Inside a method, slot 0 is the
  implicit receiver `this`. Method names must be unique within a class (`T009`);
  overloading is not supported. A method may call another method of the same class
  (or itself, recursively) without qualification.
- A class with no primary constructor parameters is constructed with `Name()`.
  Classes have exactly one constructor: the primary parameter list (empty if
  omitted). There are no secondary constructors, static members, nested classes,
  inheritance, interfaces, abstract classes, or visibility modifiers yet.
- Field initializers run in a defined order after the constructor arguments have
  been stored into the primary fields:
  1. constructor arguments are evaluated left to right and assigned to the primary
     fields;
  2. body-field initializers are evaluated in declaration order and assigned to
     their fields.
  While initializing body field `k`, only primary fields and body fields declared
  before `k` may be read. Referring to a later field is `T022`; using `this`
  explicitly in a field initializer is `T021`. These rules guarantee that no field
  is observed before it is initialized.
- Field initializer expressions are type-checked against the field's declared type
  (`T001` on mismatch). `Void` is not a valid field type (`T013`).
- Methods and body-field initializers are checked after all class signatures have
  been registered, so methods may reference classes and methods declared later.
- Class instances are GC-managed heap objects; fields are traced by the collector.

`this`:

- Inside a method, `this` has the enclosing class type and refers to the receiver.
  Outside a method (`T021`), or inside a field initializer (`T021`), `this` is an
  error.
- An unqualified name inside a method is resolved as: local variables and
  parameters, then fields of the enclosing class via implicit `this`, then
  undefined (`T002`). A parameter or local with the same name as a field shadows
  the field; use `this.name` to access the field explicitly.
- An unqualified call inside a method is resolved as: builtins, then methods of the
  enclosing class (with implicit `this`), then top-level functions, then class
  constructors. A method therefore shadows a top-level function of the same name.
- Bare assignment to a field (`value = 1`) follows the same resolution; if no local
  or parameter with that name exists, it assigns the field and requires the field
  to be `var` (`T025` otherwise).

### 4.4 Interfaces

```
interface Shape {
    fun area() -> Int
    fun name() -> String
}

class Rect(val w: Int, val h: Int) implements Shape {
    fun area() -> Int {
        return w * h
    }
    fun name() -> String {
        return "rect"
    }
}
```

- An interface declares named method signatures only: `fun name(params) [-> Type]`.
  It has no fields, constructors, method bodies, or nested declarations. Writing a
  body for an interface method is a syntax error (`P001`); use a class instead.
- Interface method names must be unique within the interface (`T009`); parameter
  names must be unique (`T009`). Method overloading is not supported. Return type
  `Void` is the default when `-> Type` is omitted.
- Interface names follow the same top-level naming rules as classes (§3): unique,
  no collisions with builtins, built-in type names, classes, or functions (`T009`).
- A class implements interfaces with `implements I, J, ...` placed after the
  optional primary constructor parameter list and before the class body `{`.
  Every named interface must exist (`T027`) and appear at most once in the clause
  (`T027`).
- For every method of every implemented interface, the class must declare a method
  with the same name, the same number of parameters with identical parameter types
  in the same order, and the identical return type. A missing method or a signature
  mismatch is `T028`. The class may declare additional methods and fields, and may
  implement several interfaces; one class method can satisfy the same signature in
  multiple interfaces.
- Interfaces do not extend other interfaces and provide no default methods in this
  milestone. Classes do not extend classes yet, so the only subtype relation is
  "class implements interface". Interface types cannot be constructed (`Shape()` is
  an undefined function, `T002`), and field access on an interface-typed value is
  `T023`; only declared interface methods may be called.
- A value of interface type `I` may hold an instance of any class implementing `I`;
  assigning an unrelated class is `T001`. Calls through an interface-typed receiver
  dispatch to the runtime class's implementation (virtual dispatch, §5.6).
  Assigning an interface value back to a class type requires an explicit type test
  (not implemented yet), so it is `T001`.
- Interfaces themselves are not printable and do not support `==`/`!=`.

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
- Expected parameter types are used to type list literals passed as arguments, so
  `sum([])` is valid when `sum` takes a `List<Int>`.
- Calling a class name invokes its constructor: `Point(3, 4)`. Constructor argument
  counts are checked (`T004`) and arguments must match the primary constructor
  parameter types (`T001`). The result has the class type and is a fresh instance.
- A call whose name is not a builtin, method, function, or class is `T002`, with a
  deterministic "did you mean" suggestion over functions, builtins, and classes.
- A `MethodCallExpr` (`receiver.method(args)`) is described in §5.6.

### 5.5 Lists

List literal:

```
[expr1, expr2, ...]
```

- Elements are evaluated left to right. A trailing comma is allowed; newlines are
  ignored after `[`, after commas, and before `]`.
- Without an expected type, the element type is the type of the first element, and
  every later element must have the same type (`T001` otherwise). An empty list
  literal needs a `List<T>` expected type (`T014`).
- With an expected `List<T>` type, every element must have type `T` and the literal
  has type `List<T>`.
- A `Void` element is `T011`.
- There are no list comprehensions or spread syntax.

Indexing and index assignment:

- `xs[i]` requires `xs` to have type `List<T>` (`T015` otherwise) and `i` to have
  type `Int` (`T016` otherwise). Its type is `T`.
- `xs[i] = value` requires the target to be a list (`T015`), the index to be `Int`
  (`T016`), and the value to have the element type (`T001`; a `Void` value is
  `T011`). It evaluates the target expression, then the index, then the value, and
  stores the value in place. The statement's result is `Void`.
- Both operations check bounds at runtime. An index that is negative or greater than
  or equal to the list length is runtime error `R003`.
- Index targets may be chained: `matrix[i][j] = value` assigns into the inner list.
- A list's contents are mutable even when the variable binding is a `val`. `val xs`
  prevents rebinding `xs`, not `xs[i] = ...` or `push(xs, ...)`. Rebinding a `var`
  list with `xs = [...]` is allowed when the types match.

Builtins operating on lists:

- `len(xs)` returns the number of elements as `Int` (`List` only; `len` also accepts
  `String` and returns its length in bytes).
- `push(xs, value)` appends `value` to `xs` and returns `Void`. The value's type
  must match the list's element type (`T001`); the first argument must be a list
  (`T001`). Pushing a `Void` value is `T011`.

Printing a list formats it as `[`, elements separated by `, ` and formatted with
the normal printable rules, then `]`. Example: `[1, 2, 3]` and `[[1, 2], []]`.
Strings inside a printed list are not quoted.

Lists are compared neither structurally nor by identity with `==`/`!=` in M2
(`T005`). A `Map` type, slices, sorting, and higher-order list operations are not
implemented yet.

### 5.6 Members and method calls

- `receiver.field` reads a field. The receiver expression must have a class type
  (`T023` otherwise: "cannot access field ... on type ..."). The class must declare
  the field (`T023` otherwise). The expression's type is the field's declared type.
- `receiver.field = value` assigns a field. The target is evaluated first, then the
  value. The field must be mutable (`T025` otherwise: "cannot assign to immutable
  field ...") and the value must have the field's type (`T001`). Field assignment
  is a statement and has `Void` result.
- `receiver.method(args)` calls a method of the receiver's class or interface.
  If the receiver's static type is a class, the method must be declared by that
  class and the call is resolved statically. If the static type is an interface,
  the method must be declared by that interface and the call is dispatched to the
  runtime class's implementation (`CallVirtual`). Unknown methods or method calls
  on non-class/non-interface values are `T024`. The argument count must match
  (`T004`) and argument types must be assignable to parameter types (`T001`).
  Evaluation order is receiver, then arguments left to right. The call's type is
  the method's return type; a `Void` method call can be used as an expression
  statement or wherever a `Void` expression is allowed.
- Postfix operations chain left to right: `points[0].move(1)`, `p.with_label("P").
  describe()`, `a.b.c`, `make_point().x`. Indexing, member access, and method calls
  share the postfix precedence level (§5.1).
- `this.field` and `this.method(...)` are member accesses with `this` as receiver.
- Class instances are not printable in M2 (`print`/`println`/`toString` reject them
  with `T001`) and do not support `==`/`!=` (`T005`). Printing a list containing
  instances renders each instance as `<instance>` at runtime; use a method to
  produce display text.

## 6. Statements

- **Variable declaration:** see §4.1.
- **Assignment:** `name = expression`. The name must be a mutable variable in scope
  (`T002` if undefined, `T006` if immutable) and the value's type must match the
  variable's type (`T001`). Inside a method, a bare name that is not a local or
  parameter may refer to a field (§4.3, §5.6).
- **Index assignment:** `target[index] = expression` (§5.5).
- **Field assignment:** `receiver.field = expression` (§5.6).
- Any other assignment target is rejected with `P009`.
- **Expression statement:** evaluate an expression and discard its result. Calls to
  `Void` functions are valid expression statements. A literal or variable used as a
  statement is accepted and its value discarded.
- **`if (cond) { ... } else if (cond) { ... } else { ... }`:** the condition must be
  `Bool` (`T007`). Braces are required. Each branch has its own scope. At most one
  branch executes.
- **`while (cond) { ... }`:** the condition must be `Bool` (`T007`). The body has its
  own scope and runs while the condition is `true`. `continue` re-evaluates the
  condition; `break` leaves the loop.
- **`for (name in iterable) { ... }`:** iterates a list. The iterable expression is
  evaluated once; its type must be `List<T>` (`T019` otherwise). On each iteration
  `name` is bound to an immutable copy of the current element (type `T`). Assigning
  to `name` is `T006`. The body has a new scope including `name`. The length is read
  on every iteration, so elements appended during iteration are visited; element
  updates made through indexing are visible on later iterations.
- **`for (name in start..end) { ... }`:** iterates `Int` values from `start`
  (inclusive) up to `end` (exclusive): `name = start; while (name < end) { ...;
  name = name + 1 }`. Both bounds are evaluated once, left to right, before the
  first iteration; each must be `Int` (`T018` otherwise). The loop variable is
  immutable (`T006` on assignment). If `start >= end` the body never runs. Because
  `name < end <= INT64_MAX`, incrementing `name` cannot overflow. The loop variable
  is not in scope after the loop.
- **`break` / `continue`:** `break` exits the innermost enclosing `while` or `for`
  loop; `continue` skips the rest of the current iteration. In a `while` loop,
  `continue` jumps to the condition check. In a `for` loop, `continue` performs the
  loop's advancement step (range increment or list index increment) and then
  re-checks the loop condition. Both are only valid inside a loop (`T020`
  otherwise). A `continue` inside a `for` body still advances the loop variable,
  so it cannot cause an infinite loop by itself.
- **`return` / `return expr`:** see §4.2.
- **Block:** `{ statements }`. Introduces a new scope; statements execute in order.

There is no `for` over a generic iterable/iterator protocol yet, no `match`, and no
exception handling.

## 7. Builtins

- `print(value)` writes one value to standard output.
- `println()` writes a newline. `println(value)` writes one value followed by a
  newline.
- `toString(value)` converts a value to a `String` using the same formatting rules
  as `print`/`println`. It returns the original string unchanged when given a
  `String` (no copy is required at runtime).
- `len(value)` returns the number of elements of a `List` or the length in bytes of
  a `String` as `Int`. Any other argument type is `T001`; wrong arity is `T004`.
- `push(list, value)` appends `value` to `list` and returns `Void`. The first
  argument must be a `List`; the second must be assignable to its element type.
  See §5.5.
- `panic(message)` aborts the program with runtime error `R004` and message
  `panic: <message>`. It takes exactly one `String` argument (`T004` for wrong
  arity, `T001` for a non-String argument) and has the bottom type `Never`: it
  never returns a value and is assignable to any type. The message expression is
  evaluated before the abort (interpolation works).
- `assert(condition)` evaluates a `Bool` (`T004`/`T001` on bad arity/type). If the
  value is `true` it returns `Void`; if `false` it aborts with runtime error
  `R005` and message `assertion failed`. Assertions are ordinary runtime checks;
  they are not stripped in any build mode.
- The argument to `print`/`println`/`toString`, when present, must be a printable
  type: `Int`, `Bool`, `String`, or `List<...>`. The wrong argument count is `T004`;
  a `Void` or otherwise non-printable argument is `T001`.
- Formatting: `Int` in decimal with a leading `-` for negative values; `Bool` as
  `true` or `false`; `String` exactly as stored (no quotes or escaping); `List` as
  `[elem, elem, ...]` with elements formatted recursively.
- `print` and `println` return `Void`; `toString` returns `String`; `len` returns
  `Int`; `push` and `assert` return `Void`; `panic` has type `Never`. All seven
  names (`print`, `println`, `toString`, `len`, `push`, `panic`, `assert`) are
  reserved builtins and cannot be defined as user functions (`T009`).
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
| `R003` | List index out of range (negative or `>= len`) in `xs[i]` or `xs[i] = v` |
| `R004` | `panic(message)` executed | `panic: <message>` |
| `R005` | `assert(condition)` failed | `assertion failed` |
| `R090` | Invalid bytecode detected by the VM (never produced by the compiler) |
| `R091` | Missing or invalid entry point metadata (never produced by the compiler) |

There is no call-depth or memory limit yet; unbounded recursion can exhaust host
memory. Sandbox limits arrive in M6.

## 10. Out of scope for M1

The following are planned and intentionally not accepted yet: class inheritance,
interface inheritance and default methods, `record`, `enum`, `sealed`, pattern
matching, type tests/casts, user-defined generics beyond the built-in `List<T>`,
modules and imports, visibility modifiers, static members, secondary constructors,
method overloading/overriding, `this` escaping in field initializers, `Map` and
other collections, string indexing/slicing, closures, nullable types, `Result`/`?`/
`panic`, exceptions, concurrency, reflection, test blocks, and any form of
metaprogramming.

## 11. Change control

- Diagnostic codes are stable identifiers. Messages may improve; codes do not change
  meaning. New diagnostics get new codes. See [`diagnostics.md`](diagnostics.md).
- The grammar is expected to grow; changes that break M1 programs must be called out
  in `CHANGELOG.md`.
- Every accepted language rule should have at least one test in `tests/`.
