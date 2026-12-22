# Vela Language Specification — Draft 0.22 (M3/M4 in progress)

This document specifies Vela as implemented by the current development milestone:
type-first Java-style declarations, required semicolons, functions without a
`fun` keyword, Java-style packages and imports, classes with inheritance,
interfaces with multiple interface inheritance, enums, records, sealed types,
`match` expressions with class/interface type patterns, binding patterns, and
pattern guards, interface default methods, top-level `public`/package-private visibility, type
tests and casts (`is`/`as`), `Result<T, E>` with `Ok`/`Err` and `?` error
propagation, function types (`Func<...>`) with block lambdas and closures,
built-in test blocks, generic functions with monomorphization, the foundational
standard library, JSON AST output, an interactive/scripted REPL (`vela repl`),
flow-sensitive null safety (`T?`, `null`, `!`), lists, loops, and
the built-in error primitives. It is the normative reference for what `vela` accepts
today. Features listed under "Out of scope" are not implemented.

Diagnostics referenced by code are listed in [`diagnostics.md`](diagnostics.md).
The grammar is summarised in [`grammar.ebnf`](grammar.ebnf).

## 1. Source text

- Source files are sequences of UTF-8 bytes. A leading UTF-8 BOM is stripped.
- Newlines are normalised: `\r\n` and `\r` become `\n` before tokenization. All
  offsets and line/column numbers refer to the normalised text.
- Newlines, spaces (`U+0020`), and tabs (`U+0009`) are ordinary whitespace.
  Statements are ended by semicolons, not by line breaks.
- Line comments start with `//` and run to the end of the line. Block comments
  are delimited by `/*` and `*/` and do not nest. Comments are whitespace. An
  unterminated block comment is `L005`.
- Identifiers are ASCII: a letter or `_`, followed by letters, digits, or `_`.
  Identifiers are case-sensitive. Type names are case-sensitive and capitalised
  by convention (`Int`, `Bool`, `String`, `Void`, `List`, class/interface names).
- Keywords are reserved and cannot be used as identifiers:

  Implemented: `as`, `break`, `class`, `continue`, `else`, `enum`, `extends`,
  `false`, `final`, `for`, `if`, `implements`, `import`, `in`, `interface`, `is`,
  `match`, `null`, `package`, `private`, `public`, `record`, `return`, `sealed`,
  `this`, `true`, `while`.

  Reserved for future milestones: `module`, `type`.

  `sealed` is a declaration modifier allowed before `class` or `interface`.
  `permits` is a contextual identifier in class/interface headers (not a
  reserved keyword). `public` before a top-level declaration exports it from its
  package; at top level `private` is `P001`.

  `public` and `private` are member visibility modifiers (allowed on class
  fields, class methods, primary constructor parameters, and interface methods);
  using them at top level is `P001`.

  Reserved keywords produce `P007` when used where a statement, class member, or
  top-level declaration is expected, and `P002` in expression position.
  `fun`, `val`, and `var` are **not** keywords; they are ordinary identifiers.

### 1.1 Integer literals

Decimal digits with optional `_` separators (no leading, trailing, or doubled
separator). The value must be in `0 .. 9223372036854775807`. Other forms are
`L004`. Negative numbers use unary `-`.

### 1.2 String literals and interpolation

A string literal is enclosed in double quotes and may not span lines. Supported
escapes: `\n`, `\r`, `\t`, `\\`, `\"`, `\0`. Any other escape is `L003` (the
escaped character is kept in the decoded value). An unterminated string is `L002`.
Strings are immutable UTF-8 byte sequences.

- `{{` produces a literal `{`; `}}` produces a literal `}`.
- An unescaped `{` starts an interpolation expression ending at the matching `}`.
  The source between braces is parsed as a full expression with accurate source
  locations. Nested braces and nested string literals (including nested
  interpolated strings) are allowed. Interpolations cannot contain a newline; a
  missing closing `}` before end of line is `L007`.
- An unescaped `}` outside an interpolation is `L006`; the character is kept.
- Semantics: `"a{x}b"` is exactly `"a" + toString(x) + "b"` (left-associative
  string concatenation, empty literal segments omitted). Every interpolated
  expression must have a printable type (`Int`, `Bool`, `String`, `List<...>`,
  enum, or record). A nullable expression must be narrowed or unwrapped with
  `!` first.
- Inside an interpolation, nested strings are written without escaping:
  `"outer {"inner"}"` prints `outer inner`.
- Empty interpolations (`"{}"`) and trailing tokens inside an interpolation are
  `P002`.

## 2. Grammar and statement termination

- Statements end with `;`. A missing semicolon is `P006`.
- Semicolons are required after `package` and `import` declarations,
  variable/field declarations, assignments, expression statements, `return`,
  `break`, `continue`, and interface method signatures. They are **not** written after `if`, `while`, `for`, function
  bodies, class bodies, or interface bodies.
- A stray `;` is accepted as an empty statement/declaration/member.
- Braces are mandatory for function bodies, `if`, `else`, and `while`/`for`
  bodies. Newlines may appear freely between tokens; expressions can span lines.
- `else` may appear on any line after the closing `}` of the `then` block.

The complete EBNF is in [`grammar.ebnf`](grammar.ebnf).

### 2.1 Packages and imports

```
package com.example.app;

import com.example.util.Helper;
import com.example.util.*;
import com.example.util.add;

Void main() {
    Helper h = Helper();
    println(h.label());
    println(add(1, 2));
}
```

- `package a.b.c;` names the package of the file. It is optional, must appear
  before imports and declarations, may appear at most once per file, and ends
  with `;` (`P006`). Package segments are identifiers separated by `.`.
- `import a.b.Name;` imports one top-level declaration (class, interface, enum,
  record, or function) from package `a.b`. `import a.b.*;` imports every
  top-level declaration of package `a.b`. Imports must appear after the optional
  package declaration and before any other declaration; a package or import in a
  later position is `P001`. Import declarations end with `;` (`P006`).
- Declarations in the same package are visible without imports, including
  declarations from other files of that package. The unnamed/default package
  cannot be imported by an import declaration (`M001`).
- **Top-level visibility:** top-level classes, interfaces, enums, records, and
  functions are **package-private by default** and accessible from any file in
  the same package. Prefixing a top-level declaration with `public`
  (`public class Helper`, `public Int add(...)`, `public sealed class Expr`)
  exports it to other packages. Cross-package single imports, wildcard imports,
  fully qualified type references, `extends`/`implements`, `permits`, and type
  patterns may only use `public` declarations; inaccessible references are
  `M005`. Top-level `private` is `P001`. Member visibility (`public`/`private`
  on fields/methods) is independent (§4.3, §4.4).
- Name resolution for unqualified top-level names: current package first, then
  single imports, then wildcard imports. An ambiguous wildcard reference is
  `M002` at the point of use. A single import that conflicts with another single
  import or with a declaration in the current package is `M002`. Unknown
  packages/declarations and malformed imports are `M001`.
- Fully qualified type names (`com.example.util.Helper`) are accepted anywhere a
  type name is accepted, including `extends` and `implements` clauses.
  Top-level functions, constructors, and enum constants are accessed through
  imports.
- Top-level declarations in a package share one namespace (types, functions,
  builtins, and built-in type names): duplicates/collisions are `T009`. Different
  packages may declare the same simple name; internally declarations are
  qualified (`com.example.util.Helper`) and that name is used in diagnostics,
  runtime record printing, and stack traces. Builtin/type-name conflicts are
  checked against the declared simple name.
- Same-package and imported declarations may refer to one another regardless of
  file order within the loaded compilation units.

### 2.2 Compilation units and source layout

- A Vela program is compiled from an entry source file plus same-package sibling
  files and transitively imported packages. Packages map to directories below a
  source root (`com/example/util/Helper.vela` for package `com.example.util`).
- Additional source roots and `.vpk` archives are supplied on the command line's
  classpath (`-cp`/`--classpath`). A file loaded from a package directory/archive
  must declare that package; a missing or mismatched package declaration is
  `M003`. The default package is never scanned automatically for siblings.
- The entry point is the top-level `Void main()` declared in the package of the
  explicitly compiled entry file. Other packages may declare their own `main`
  without affecting entry selection (§8).
- Package/import compilation and `.vpk` packaging options are described in
  [`packaging.md`](packaging.md).

## 3. Types

| Type | Description |
|---|---|
| `Int` | Signed 64-bit two's-complement integer. Arithmetic wraps; see §5.2. |
| `Bool` | `true` or `false`. |
| `String` | Immutable UTF-8 byte sequence. |
| `List<T>` | Mutable, growable sequence of `T`. See §5.5. |
| `Result<T, E>` | Immutable success (`Ok`) or failure (`Err`) value carrying a `T` or `E` payload. See §5.10. |
| `Func<P..., R>` | First-class function value taking the listed parameter types and returning `R` (last type argument is the return type). See §5.11. |
| class type | Nominal type named by a `class` declaration. Values are references to GC-managed instances. |
| interface type | Nominal type named by an `interface` declaration. Values reference implementing class instances. |
| enum type | Nominal type named by an `enum` declaration. Values are the enum's named constants. See §4.5. |
| record type | Nominal value type named by a `record` declaration. Values are immutable GC-managed tuples with structural equality and printing. See §4.6. |
| nullable type `T?` | Either a value of reference type `T` or `null`. Only `String`, `List<T>`, `Result<T, E>`, `Func<...>`, class, interface, enum, and record types can be nullable. See §5.8. |
| `Void` | No-value return type of functions and builtins. Only allowed as a function return type. |

Rules:

- There are no implicit numeric conversions and no truthiness; conditions must
  have type `Bool` (`T007`).
- Every variable, field, parameter, and loop variable has an explicit type.
- `Void` is not a first-class value. It may not be the type of a variable,
  parameter, field, list element, or range/list loop variable (`T013` or `T001`/
  `T011` as applicable), and a `Void` expression may not be used as a value.
- The internal bottom type `Never` is the type of `panic(...)`. It cannot be
  written in source. A `Never` expression is assignable to every type, and an
  expression statement whose expression has type `Never` counts as a return path
  for return-path checking.
- Printable types are `Int`, `Bool`, `String`, `List<T>`, `Result<T, E>`, enum
  types, and record types (lists print their elements recursively; results print
  as `Ok(payload)`/`Err(payload)` recursively; enum values print as
  `Enum.Value`; records print as `Name(field, ...)`). Nullable types are not
  directly printable; narrow or unwrap them first. `==`/`!=` are defined for
  `Int`, `Bool`, `String`, enum types, and record types, plus `null` tests and
  same-base nullable comparisons as described in §5.8; lists, `Result` values,
  function values, and class/interface instances reject equality (`T005`).
  Function values are not matchable (`T031`) and are rejected by
  `print`/`println`/`toString` (`T001`).
- A trailing `?` marks a reference type as nullable (`String?`, `Point?`,
  `List<Int>?`, `Result<Int, String>?`, `Color?`, `Note?`). `?` on `Int`, `Bool`,
  `Void`, or a non-type is `T036`. Nullable element types are allowed
  (`List<String?>`, `Result<Int?, String>`).
- The `null` literal has the internal type `Null`, which is assignable only to
  nullable reference types (§3.1).
- Built-in type names: `Int`, `Bool`, `String`, `Void`, `List`, `Result`,
  `Func`. `List` requires exactly one type argument (`List<Int>`), `Result`
  requires exactly two (`Result<Int, String>`) and neither payload may be `Void`
  (`T003`/`T013`), and `Func` requires at least one type argument
  (`Func<Int, String>`); `Func`'s last type argument is the return type and may
  be `Void`, while parameter types may not be `Void` (`T003`/`T013`). Other
  built-in types take none; class, interface, enum, and record types take none
  (`T003`). Type names can nest and may be package-qualified:
  `List<List<Int>>`, `Result<List<Int>, String>`, `Func<Int, Func<Int, Int>>`,
  `List<Shape>`, `List<Color>`, `com.example.util.Point`,
  `List<com.example.util.Point?>`.
- A class, interface, enum, or record name becomes a type name, qualified by its
  package when packaged (§2.1). Within a package, top-level names (types,
  functions, builtins, built-in type names) share one namespace:
  duplicates/collisions are `T009`. Classes/interfaces/enums/records may refer to
  themselves and to types declared later in the same package or imported
  packages.

### 3.1 Assignability

`from` is assignable to `to` when:

- they are identical types; or
- `from` is `Never` (and `to` is a valid type); or
- `from` is `Null` and `to` is a nullable reference type; or
- `to` is a nullable reference type and `from` is assignable to its non-nullable
  base type (`Dog` is assignable to `Animal?`, `String` to `String?`, and
  `Dog?` to `Animal?`); or
- `to` is an interface type and `from` is an interface type that equals or
  transitively extends `to`; or
- `to` is an interface type and `from` is a class type that implements `to`
  directly, through a superinterface, or through its ancestor chain; or
- `to` and `from` are class types and `from` is the same class or a descendant
  (via `extends`) of `to`; or
- `to` and `from` are `Result<T, E>` types and `from`'s value type is assignable
  to `to`'s value type and `from`'s error type is assignable to `to`'s error
  type (payloads are covariant because result payloads are immutable); or
- `to` and `from` are `Func` types with the same number of parameters, each
  `to` parameter type is assignable to the corresponding `from` parameter type
  (parameters are contravariant), and `from`'s return type is assignable to
  `to`'s return type (returns are covariant).

A nullable value is never assignable to a non-nullable type (`T001`). All other
combinations require identical types. `List<T>` is invariant
(`List<Rect>` is not assignable to `List<Shape>`) while `Result` payloads are
covariant; an individual element
of a `List<Shape>` literal or a `push` to it may be any class implementing
`Shape`. Assignability is checked for
variable initializers, assignments, field initializers/assignments, return
values, function/method/constructor arguments, list literal elements, index
assignment, and `push` values.

## 4. Declarations

### 4.1 Variables and fields

```
Int count = 0;
final Int limit = 10;
List<Int> values = [];
```

- Syntax: `[ "final" ] Type name "=" expression ";"`.
- `final` makes the binding immutable (`T006` on assignment). Without `final` the
  variable is mutable. Function parameters and loop variables are immutable.
- Every variable and field has an **explicit type**; there is no `val`, `var`, or
  local type inference. The initializer is required and must be assignable to
  the declared type (`T001`).
- `final` local variables/fields with mutable contents (e.g. `final List<Int>`)
  prevent rebinding, not element mutation.
- The initializer is checked before the variable enters scope, so
  `Int x = x + 1;` refers to an outer `x` if one exists (or is undefined).
- Declarations are block-scoped. Redeclaring a name in the same block is `T009`;
  shadowing in a nested block is allowed. Parameters have their own function
  scope; a local with the same name as a parameter is a duplicate.
- Class body fields use the same syntax at class-member level.

### 4.2 Functions

```
Int add(Int a, Int b) {
    return a + b;
}

Void greet(String name) {
    println("hello {name}");
}
```

- Syntax: `ReturnType name "(" [ parameters ] ")" block`. There is **no `fun`
  keyword and no `->`**. The return type is mandatory; use `Void` for functions
  that return no value.
- Parameters are `Type name`, comma-separated, with explicit types and immutable
  bindings. Duplicate parameter names are `T009`.
- Functions are top-level and mutually visible regardless of declaration order.
  Names must be unique (`T009`) and may not collide with builtins, classes,
  interfaces, or built-in type names.
- Top-level functions may declare type parameters after the name:
  `T identity<T>(T value) { return value; }` or
  `R combine<A, B, R>(A a, B b, R c) { return c; }`. Generic functions are
  inferred from call arguments and monomorphized (§14); methods cannot declare
  type parameters yet.
- There is no overloading in the current milestone.
- A non-`Void` function must return a value on every path. A block always returns
  if one of its statements always returns; an `if` always returns if it has an
  `else` branch and both branches always return; `while` loops never count as
  always returning; an expression statement of type `Never` (e.g. `panic(...)`)
  always returns. Violations are `T008`.
- `return;` is only valid in a `Void` function; `return expr;` is required in a
  non-`Void` function and the expression must be assignable to the return type.
  Return mismatches are `T008`.
- Unreachable statements after a guaranteed return are accepted and not
  diagnosed.

### 4.3 Classes

```
class Point(final Int x, Int y) implements Shape {
    final String label = "point";   // immutable field
    Int hits = 0;                   // mutable field

    Int area() {
        return x * y;
    }

    Void move(Int dx) {
        y = y + dx;                 // bare mutable field
        this.hits = this.hits + 1;  // explicit `this`
    }
}
```

Declaration syntax:

```
class Name [ "(" [ ctor_params ] ")" ]
          [ "extends" Parent [ "(" [ args ] ")" ] ]
          [ "implements" Interface { "," Interface } ]
"{" { field_decl | method_decl | ";" } "}"
```

- **Constructor parameters** in the header:
  `[ "public" | "private" ] [ "final" ] Type name`, comma-separated. Every
  constructor parameter becomes a field of the class, in order, at the front of
  the class's own fields. `final` parameters are immutable fields; plain
  parameters are mutable fields. There is no constructor-only parameter syntax.
- **Body fields:** `[ "public" | "private" ] [ "final" ] Type name "=" expression
  ";"`, explicit type and initializer required. They follow the primary fields in
  declaration order.
- **Methods** have the same syntax as top-level functions (return type first, no
  `fun`, no `->`) with an optional `public`/`private` modifier immediately
  before the return type. Method names must be unique within a class (`T009`);
  overloading is not supported. A method may call another method of the same
  class (or an inherited method, or itself) without qualification.
- **Visibility:** fields and methods are public by default; `public` may be
  written explicitly. A `private` field or method is accessible only inside its
  declaring class (including its constructor and field initializers), never
  from another class, subclass, or top-level function (`T034`). Private methods
  are not inherited, do not override inherited methods, and cannot satisfy
  interface methods (`T028`); a subclass method with the same name as an
  inherited private method is independent. A private method may not have the
  same name as an inherited public method (`T035`, reducing visibility), and a
  public method may still be overridden normally. Private methods bind directly
  at the call site instead of dispatching virtually, so a subclass method with
  the same name never intercepts calls inside the declaring class. Private
  constructor parameters still become instance fields and are initialized by
  the constructor normally.
- A class with no primary constructor parameters is constructed with `Name()`.
  Classes have exactly one constructor: the header parameter list (empty if
  omitted). There are no secondary constructors or static members in this
  milestone.
- Class names may not conflict with builtins, built-in type names, interfaces, or
  functions in the same package (`T009`). Duplicate class names in a package are
  `T009`.

#### Inheritance

```
class Animal(final String name) {
    String speak() { return "..."; }
    String describe() { return "{name}: {speak()}"; }
}

class Dog(String name, final String breed) extends Animal(name) {
    String speak() { return "woof"; }
    String info() { return "{describe()} ({breed})"; }
}
```

- `extends Parent` names a class (`T029` if unknown, if it is an interface, if a
  class extends itself, or if the inheritance graph contains a cycle). Parent
  arguments may be supplied as `extends Parent(args)`; parentheses are optional
  when the parent constructor takes no arguments. The argument count must match
  (`T004`) and each argument must be assignable to the parent's corresponding
  constructor parameter type (`T001`).
- A class may implement several interfaces with `implements I, J` (§4.4).
- **Field layout:** an instance's fields are its ancestors' fields in order
  (root first, each ancestor's primary fields then body fields), followed by its
  own fields. Inherited fields/methods are accessible in subclasses. A subclass
  may declare a field with the same name as an inherited field; it **hides** the
  inherited field. Inside the subclass the name refers to the subclass field;
  parent methods still access the parent field, and the hidden field's slot
  remains part of the layout.
- **Overriding:** a subclass method with the same name as an inherited method
  must have exactly the same parameter types (in order) and the same return type
  (`T030` otherwise). A matching method overrides the inherited one. There is no
  `override` keyword and no `super` expression in this milestone; call an
  inherited method through normal virtual dispatch or via a parent-typed value.
- **Construction order:**
  1. parent constructor arguments are evaluated left to right in the subclass
     constructor's scope (subclass constructor parameters are in scope; `this`
     and fields are not available in these arguments — `T021`/`T022`);
  2. the parent constructor runs (recursively: its own parent first, then its
     primary fields, then its body-field initializers);
  3. the subclass's primary fields are stored from its constructor parameters;
  4. the subclass's body-field initializers run in declaration order.
  While initializing body field `k`, inherited fields, primary fields, and body
  fields declared before `k` may be read; later fields are `T022`, and explicit
  `this` is `T021`. This guarantees no field is observed before initialization.
- **Virtual dispatch:** all instance method calls (through class-typed or
  interface-typed receivers, and unqualified calls inside methods) dispatch on the
  runtime class, walking the parent chain to find the most-derived override.
  Fields are accessed statically by slot.
- Class instances are GC-managed heap objects; fields are traced by the
  collector.

#### `this` and name resolution

- Inside a method, `this` has the enclosing class type and refers to the
  receiver. Outside a method, in field initializers, or in parent-constructor
  arguments, `this` is an error (`T021`).
- An unqualified name inside a method resolves as: local variables and
  parameters, then fields of the enclosing class or its ancestors via implicit
  `this` (`T022` if not yet initialized during construction), then undefined
  (`T002`).
- An unqualified **call** inside a method resolves as: builtins, then methods of
  the enclosing class or its ancestors (implicit `this`), then top-level
  functions, then class constructors.
- Bare assignment to a field follows the same name resolution: if no local or
  parameter exists, it assigns the resolved field (including inherited fields)
  and requires the field to be mutable (`T025` otherwise).

### 4.4 Interfaces

```
interface Shape {
    Int area();
    String name();
}

class Rect(final Int w, final Int h) implements Shape {
    Int area() { return w * h; }
    String name() { return "rect"; }
}
```

- An interface is declared as
  `interface Name [ extends Parent { "," Parent } ] { method signatures }`.
- An interface declares methods as either abstract signatures
  `[ "public" ] ReturnType name(params);` or public **default methods**
  `[ "public" ] ReturnType name(params) { ... }` (no semicolon after the body).
  It has no fields, constructors, or nested declarations. A field-like member is
  `P001`. Interface methods are public; marking one `private` is `T035`.
- **Default method bodies** are checked like methods: `this` has the interface
  type, parameters and locals are available, unqualified calls and `this.m(...)`
  calls dispatch virtually to interface members (abstract or default), and
  top-level functions can be called. A non-`Void` default must return on all
  paths (`T008`). Default methods are compiled as ordinary functions carrying
  the receiver as their hidden first parameter.
- Interface method names are unique within the interface (`T009`); parameter
  names are unique (`T009`); overloading is unsupported. Return types are
  mandatory (use `Void` for no result).
- Interface names follow the same top-level naming rules as classes (`T009`).
  They cannot be instantiated (`Shape()` is an undefined function, `T002`), and
  field access on an interface-typed value is `T023`; only declared methods may
  be called.
- A class `implements I, J, ...` after the constructor header and before `{`.
  Every named interface must exist and appear at most once (`T027`).
- For every method of every directly implemented interface, the class must
  provide (or inherit) a method with the same name, identical parameter types in
  order, and identical return type (`T028`). Additional methods/fields are
  allowed; one method may satisfy the same signature in several interfaces.
- **Interface inheritance:** an interface may extend one or more other
  interfaces (`extends Named, Sized`). Parent names must be interfaces
  (`T029` for unknown parents, classes/records, self-extension, duplicates, or
  cycles). An interface inherits all methods of its ancestors; its method set is
  the flattened union of its own methods and inherited methods.
- An interface may redeclare an inherited method only with an unchanged
  signature; an incompatible redeclaration, or inheriting incompatible
  signatures for the same method name from two parents, is `T030`. Identical
  signatures from multiple parents merge cleanly.
- **Inherited defaults:** an interface inherits default implementations from
  its superinterfaces. A declaration in the subinterface (default or abstract)
  overrides inherited declarations; a more-specific superinterface's default
  wins over a less-specific one (diamond inheritance of the same declaration
  merges cleanly). Inheriting two unrelated default implementations, or an
  abstract declaration and an unrelated default, for the same method requires
  an explicit declaration in the subinterface (`T039` otherwise).
- A class `implements I` must provide (or inherit from a superclass) every
  abstract method of `I` and of every interface `I` transitively extends, or
  inherit an unambiguous default implementation (`T028` if missing or if a
  class method has a mismatched signature). Class methods (declared or
  inherited from a superclass) always override interface defaults; a class with
  no class-chain method for a method name inherits a unique, most-specific
  default. Inheriting conflicting defaults (or an abstract and default
  declaration) from unrelated interfaces is `T039` unless the class overrides
  the method. A default method satisfies the corresponding interface
  requirement for the implementing class.
- A class value is implicitly assignable to every interface it implements,
  every ancestor of those interfaces, and every interface implemented by any
  class ancestor (§3.1). An interface value is implicitly assignable to every
  interface it transitively extends. Calls through any interface-typed receiver
  dispatch virtually. Assigning an interface value back to a class type requires
  a type test/cast, which is not implemented yet (`T001`).
- Interfaces are not printable and do not support `==`/`!=`.

### 4.5 Enums

```
enum Color {
    Red,
    Green,
    Blue,
}
```

- `enum Name { Value, Value, ... }` declares a nominal enum type at top level.
  Values are comma-separated identifiers with an optional trailing comma (a
  semicolon may also be used as a separator/terminator, Java-style). Bodies are
  otherwise empty; there are no enum fields, constructors, or methods yet, and
  enums cannot implement interfaces.
- Enum names follow top-level naming rules (`T009`). Value names must be unique
  within the enum (`T009`). An enum may be empty.
- Enum constants are accessed as `EnumName.Value` and have type `EnumName`. If
  `EnumName` is missing a value, the error is `T023` ("enum 'Color' has no value
  'Purple'"). If the name is shadowed by a local, parameter, or field, normal
  member access applies instead.
- Two enum values are equal (`==`) iff they are the same enum type and same
  constant. Enums are printable: `"Color.Red"` is the display form used by
  `print`, `println`, `toString`, and interpolation. Ordering comparisons and
  arithmetic on enums are `T005`.
- Enum values can be used anywhere a value of the enum type is expected:
  variables, fields, parameters, returns, list elements, and `match`.

### 4.6 Records

```
record Point(Int x, Int y);
record Line(Point start, Point end);

Point p = Point(1, 2);
println(p);             // Point(1, 2)
println(p.x);           // 1
println(p == Point(1, 2)); // true
```

- `record Name(Type component, ...);` declares an immutable product type at top
  level. Components are `Type name`, comma-separated, with an optional trailing
  comma; `record Empty();` is allowed. The declaration ends with `;` (`P006`).
- Record names follow top-level naming rules (`T009`) and may not collide with
  builtins, built-in type names, functions, classes, interfaces, or enums.
  Component names must be unique within the record (`T009`).
- `Name(args...)` constructs a record value. Argument count and types are checked
  like class constructors (`T004`, `T001`); components are stored in field order.
- Components are read with `value.component` (`T023` if missing). Because
  components are immutable, assigning `value.component = ...` is `T025`.
- Records have **structural equality**: two values of the same record type are
  `==` iff every component is equal (`==` recursively), and `!=` is its negation.
  Comparing records of different types is `T005`. Records are printable as
  `Name(c1, c2, ...)` using the display form of each component; lists of records
  format each element in the same way.
- Record values are GC-managed `InstanceObj`s flagged as records; they cannot
  extend classes, implement interfaces, or declare methods in this milestone.

### 4.7 Sealed types

```
sealed class Expr permits Num, Add {
}
class Num(final Int value) extends Expr { }
class Add(final Expr left, final Expr right) extends Expr { }

sealed interface Shape permits Circle, Rect {
}
class Circle(final Int radius) implements Shape { }
class Rect(final Int width, final Int height) implements Shape { }
```

- `sealed class` and `sealed interface` declare closed nominal hierarchies.
  After the `extends`/`implements` clauses and before `{`, an optional
  contextual `permits Type, Type, ...` clause lists the permitted direct
  subtypes (type names may be package-qualified).
- **Direct subtypes:** every direct subclass of a sealed class and every direct
  implementing class or extending interface of a sealed interface must be
  permitted. A permitted class of a sealed class must directly extend it; a
  permitted class of a sealed interface must directly implement it; a permitted
  interface of a sealed interface must directly extend it **and must itself be
  sealed**. Indirect descendants are allowed through a permitted subtype and are
  still instances of that permitted subtype.
- If `permits` is omitted, all direct subtypes declared in the same package as
  the sealed type are implicitly permitted. A direct subtype declared in another
  package without being listed in `permits` is `T038`.
- Invalid permits (unknown type, wrong kind such as an enum or interface for a
  sealed class, non-direct subtype, duplicate, unsealed permitted interface) and
  unpermitted direct subtypes are `T038`.
- **Sealed classes cannot be instantiated directly** (`Expr()` is `T038`);
  they act as non-instantiable sum-type roots. Subclass constructors may still
  call the sealed parent constructor via `extends`. Sealed interfaces cannot be
  instantiated (like all interfaces).
- Sealed hierarchies enable exhaustive `match` over class/interface patterns
  (§5.7). Permitted non-sealed classes may still be extended further, but their
  descendants remain values of the permitted subtype and are covered by a
  pattern for that subtype.

### 4.8 Test blocks

```
test "addition works" {
    assert(1 + 2 == 3);
}

test "closures capture values" {
    Int base = 10;
    Func<Int, Int> add = (Int x) { return x + base; };
    assert(add(5) == 15);
}
```

- A **test declaration** is a top-level declaration `test "name" { statements }`.
  `test` is a contextual identifier: it is recognized only at top level when
  followed by a string literal (or `{` for a malformed declaration), so it
  remains usable as a function, variable, or type name elsewhere.
- The test name must be a non-empty simple string literal without interpolation
  (`P002` for interpolation, `P001` for an empty/missing name). Test blocks cannot
  be marked `public` (`P001`) and must have a block body (`P001`).
- Test names must be unique across the compiled program (`T009`, including
  tests from multiple packages/units). Duplicate local names inside different
  tests are fine because each test has its own function scope.
- A test body is checked like a zero-parameter `Void` function in its file's
  package/import scope: it can call top-level functions, classes, closures,
  `Result`, etc., may use `return;` to stop early, and may not use `break`/
  `continue` outside a loop (`T020`), `this` outside a class/interface context
  (`T021`), or return a value (`T008`). All normal diagnostics apply. Test
  functions have synthetic hidden names (`<test:name>`) and are not callable
  from Vela code; they do not affect `main` or normal `vela run` execution.
- `assert(condition)` (`R005`) and `panic(message)` (`R004`) are the assertion
  primitives inside tests: a failing assertion aborts that test and marks it as
  failed.
- **Compilation/runner:** test declarations are compiled into hidden functions
  and recorded as test metadata `{name, function_index}` in HIR and bytecode
  (`VELC` version 6). `vela test <file.vela|file.vpk>` compiles with no `main`
  requirement (`require_main = false`) and runs each test in a fresh VM (heap
  and state isolated between tests), using the test function as the entry
  point. `vela check`/`vela run` still require `Void main()`.
- **Runner output:** plain mode prints `ok <name>` for each passing test and
  `FAIL <name>` for a failure, then the runtime diagnostic and captured test
  output on stderr, followed by `N tests, P passed, F failed` (singular `test`
  for one). A run with no test blocks prints `no tests found` and exits `0`.
  `--json` emits `{"ok":bool,"passed":N,"failed":N,"tests":[{"name":...,
  "status":"pass"|"fail","error":{"code":...,"message":...}?}]}` to stdout.
  Exit codes: `0` all passed or no tests, `1` compile error or any test failure,
  `2` usage/I/O/archive error. Test blocks embedded in `.vpk` archives via
  `vela build`/`--library` are runnable with `vela test app.vpk`.

## 5. Expressions

### 5.1 Precedence

Lowest to highest:

| Level | Operators | Associativity |
|---|---|---|
| 1 | `\|\|` | left |
| 2 | `&&` | left |
| 3 | `==`, `!=` | left |
| 4 | `<`, `<=`, `>`, `>=` | left |
| 5 | `is`, `as` | left |
| 6 | `+`, `-` | left |
| 7 | `*`, `/`, `%` | left |
| 8 | unary `-`, `!` | right |
| 9 | postfix: literals/names/calls/`(...)`/`[...]` literals, then `(args)` (calling a function value), `[index]`, `.field`, `.method(args)`, `!` (non-null assertion), `?` (error propagation) | left-to-right |

### 5.2 Operators

- `+` accepts `(Int, Int) -> Int` or `(String, String) -> String`.
- `-`, `*`, `/`, `%` accept `(Int, Int) -> Int`. Unary `-`: `Int -> Int`.
  Unary `!`: `Bool -> Bool`.
- `<`, `<=`, `>`, `>=`: `(Int, Int) -> Bool`.
- `==`, `!=` accept two operands of the same type and return `Bool`, where the
  type is `Int`, `Bool`, `String`, an enum type, or a record type (§3, §4.5,
  §4.6), or one/both operands are nullable as specified in §5.8. Comparing
  values of different incompatible types, lists, or class/interface instances is
  `T005`. Arithmetic, ordering, and `+` reject nullable operands (`T005`).
- `&&`, `||`: `(Bool, Bool) -> Bool`.
- Any other operand combination is `T005`.

Integer semantics (64-bit two's complement, wrapping):

- `+`, `-`, `*`, unary `-` wrap modulo `2^64`.
- `/` truncates toward zero; division by zero is runtime error `R001`.
- `%` is the remainder paired with truncating division; remainder by zero is
  runtime error `R002`.
- `INT64_MIN / -1` evaluates to `INT64_MIN`; `INT64_MIN % -1` evaluates to `0`
  (defined, no runtime error).

### 5.3 Evaluation and short-circuiting

- Binary operands and call arguments are evaluated left to right.
- `&&` does not evaluate its right operand when the left is `false`; `||` does
  not evaluate its right operand when the left is `true`. The right operand is
  still statically type-checked. Null checks on the left narrow the right
  operand (§5.8).

### 5.4 Names and calls

- A name expression must resolve to a visible local/parameter, a field (inside a
  method), or a field of `this`; otherwise `T002`.
- Calls have the form `callee(arg1, arg2, ...)` where `callee` is a name. A call
  resolves in order: builtins, methods of the enclosing class/ancestors (inside a
  method, implicit `this`), top-level functions, class or record constructors.
- Calling a class or record name invokes its constructor: `Point(3, 4)`.
  Argument counts and types are checked (`T004`, `T001`); the result is a fresh
  instance (for records, an immutable record value).
- Undefined function/class calls are `T002` with deterministic "did you mean"
  suggestions over functions, builtins, and classes.
- Method calls with a receiver are described in §5.6.

### 5.5 Lists

```
List<Int> xs = [1, 2, 3];
```

- List literal `[expr, ...]`; elements are evaluated left to right. A trailing
  comma is allowed. Without an expected type, the first element determines the
  element type and later elements must be assignable to it; with an expected
  `List<T>` (variable annotation, assignment, return, argument, index
  assignment, `push` value, loop element), every element must be assignable to
  `T` and the literal has type `List<T>`. Empty list literals require a known
  `List<T>` expected type (`T014`). A `Void` element is `T011`.
- Indexing: `xs[i]` requires `xs: List<T>` (`T015`) and `i: Int` (`T016`); result
  type is `T`.
- Index assignment: `xs[i] = value;` checks target list (`T015`), index `Int`
  (`T016`), and value assignable to `T` (`T001`; `Void` is `T011`). Evaluation
  order is target, index, value. Bounds are checked at runtime (`R003`, negative
  or `>= len`). Targets may chain: `matrix[i][j] = v;`.
- List contents are mutable even when the variable binding is `final`.
- `len(xs)` returns the element count; `push(xs, value)` appends and returns
  `Void`; `len(String)` returns the byte length. See §7.
- Printing a list formats it as `[`, elements separated by `, `, then `]`,
  recursively; strings inside lists are not quoted. Lists do not support
  `==`/`!=` (`T005`).

### 5.6 Members and method calls

- `receiver.field` reads a field. The receiver static type must be a class type
  (`T023` otherwise; interface-typed receivers have no fields). A nullable
  receiver is `T037` until narrowed or unwrapped. The class or an ancestor must
  declare the field (`T023` otherwise). A private field is only accessible
  inside its declaring class (`T034`). Result type is the field's declared type.
- `receiver.field = value;` assigns a field. Evaluation order is receiver, then
  value. The resolved field must be mutable (`T025` otherwise), accessible
  (`T034` for private fields from outside the declaring class), and the value
  assignable to its type (`T001`). The statement has no value.
- `receiver.method(args)` calls a method. The receiver must be a class or
  interface type (`T024` otherwise). For a class receiver, the method is looked
  up in the class and its ancestors; for an interface receiver, in that
  interface. Unknown methods are `T024`; calling a private method from outside
  its declaring class is `T034`. Argument counts/types are checked
  (`T004`/`T001`). Evaluation order is receiver then arguments left to right.
  Result type is the method's return type. Public class and interface method
  calls dispatch virtually at runtime; private method calls bind directly.
- Postfix operations chain left to right: `points[0].move(1)`,
  `p.with_label("P").describe()`, `a.b.c`, `make_point().x`.
- `this.field` / `this.method(...)` are member accesses on `this`.
- Class/interface instances are not printable (`T001`) and do not support
  `==`/`!=` (`T005`). Printing a list containing class instances renders each as
  `<instance>` at runtime. Record values print and compare structurally (§4.6).

### 5.7 Match expressions

```
String label = match (color) {
    Color.Red => "red",
    Color.Green => "green",
    Color.Blue => "blue",
};

String classify(Int n) {
    return match (n) {
        0 => "zero",
        -1 => "minus one",
        other => "other {other}",
    };
}

Int eval(Expr expr) {
    return match (expr) {
        Add a => eval(a.left) + eval(a.right),
        Num n => n.value,
    };
}

String shapeName(Shape shape) {
    return match (shape) {
        Circle c if c.radius > 10 => "big circle:{c.radius}",
        Circle c if c.radius == 0 => "point",
        Circle c => "circle:{c.radius}",
        Rect r if r.width == r.height => "square:{r.width}",
        Rect r => "rect:{r.width}x{r.height}",
    };
}
```

- `match (expr) { pattern [if guard] => expression, ... }` is an expression.
  Arms are comma-separated with an optional trailing comma; the whole match
  follows the normal expression grammar (for example
  `Int x = match (...) { ... };`).
- Patterns:
  - **literals:** integer (including negative, e.g. `-1`), string, `true`,
    `false`;
  - **enum constants:** `EnumName.Value` (a qualified enum name such as
    `com.example.Color.Red` is also accepted);
  - **class/interface type patterns:** `Type name` (e.g. `Circle c`,
    `com.example.Circle c`) matches when the runtime value is an instance of
    `Type` (including subclasses/implementors and further descendants) and binds
    `name` to that value with static type `Type`. `Type _` is a typed wildcard:
    it matches the same values without binding a local.
  - **binding pattern:** a bare identifier `name` matches any value and binds the
    scrutinee to immutable local `name` (type = scrutinee type). It is a
    catch-all like `_` but keeps the value.
  - **result patterns:** `Ok(name)` and `Err(name)` match a `Result<T, E>`
    scrutinee by variant and bind `name` to the immutable payload with static
    type `T` or `E`; `Ok(_)`/`Err(_)` match the variant without binding. See
    §5.10.
  - **wildcard** `_`.
  Pattern bindings are immutable locals scoped to their arm guard and
  expression; duplicate binding names in one arm are not an issue because an
  arm has one pattern, and bindings shadow outer locals/fields inside the arm
  (including in the guard).
- **Pattern guards:** any pattern may be followed by `if expression` before
  `=>` (e.g. `Circle c if c.radius > 10 => ...`, `0 if ready => ...`,
  `Color.Red if urgent => ...`, `_ if allowed() => ...`). The guard is an
  ordinary expression checked as `Bool` (`T007` otherwise, message
  `match guard must be Bool, found ...`), evaluated only after the pattern has
  matched and its bindings are installed. A `false` guard falls through to the
  next arm without evaluating the guarded arm's result expression; a `true`
  guard evaluates the result and ends the match. Guards may use pattern
  bindings (for example `c.radius` or a bound `value`), and may contain `match`,
  calls, or type tests.
- The scrutinee type must be `Int`, `Bool`, `String`, an enum type, or a
  non-nullable class/interface (including record) type (`T031` otherwise;
  nullable values, lists, and `Void` cannot be matched directly).
- Pattern compatibility (`T032`):
  - literal patterns require the corresponding primitive scrutinee; enum
    patterns require that enum type (unknown enum/value names are `T032`);
  - type patterns require a known class/interface/record type (`Int x`, enum
    type patterns, and unknown names are `T032`) that is assignable to the
    scrutinee type (a subtype or the same type); a pattern type that is not
    compatible is `T032`;
  - duplicate literal/enum patterns are unreachable (`T032`); a type pattern is
    unreachable if its type is covered by an earlier unguarded type pattern
    (e.g. `Circle c` twice, or `Child c` after `Base b`), and any arm after an
    unguarded catch-all (`_` or a binding pattern) or after exhaustive coverage
    is unreachable (`T032`);
  - guarded arms do not count as coverage: a guarded arm never makes a later
    arm unreachable (guarded duplicates and subtypes after guarded supertypes
    remain reachable), but an earlier unguarded arm that already covers the
    pattern still makes a later guarded arm unreachable (`T032`);
  - `Ok`/`Err` patterns require a `Result<T, E>` scrutinee (`T032` otherwise)
    and follow the same duplicate/guard rules independently for each variant.
- The scrutinee is evaluated once. Arms are tested top to bottom; the first
  arm whose pattern matches and whose guard (if any) evaluates to `true` has its
  expression evaluated and becomes the result. Evaluation is lazy: guards are
  evaluated only after their pattern matches, and unmatched arm expressions
  (including arms whose guard returned `false`) are not evaluated. Type patterns
  test the runtime class/interface identity and subtype relations.
- Result typing: all arm expressions must be assignable to a common result type.
  If the surrounding context supplies an expected type, arms are checked against
  it; otherwise the first non-`Never` arm's type becomes the result type. A
  mismatch is `T001`. Arms whose type is `Never` (e.g. `panic(...)`) fit any
  result type and do not determine the common type. If every arm is `Never`, the
  match has type `Never` (or the expected type when one is known).
- Exhaustiveness is required (`T033`); guarded arms never contribute to
  coverage (a guarded catch-all, literal, enum value, subtype, `Ok`, or `Err`
  does not count as covered — follow it with an unguarded arm or catch-all):
  - `Bool`: must cover `true` and `false`, or include a catch-all;
  - enum: must cover every enum value, or include a catch-all;
  - `Int` and `String`: must include a catch-all (`_`/binding);
  - `Result<T, E>`: must cover both `Ok(...)` and `Err(...)` with unguarded
    patterns, or include a catch-all; missing variants report
    `non-exhaustive match on Result: missing Ok` / `Err` / `Ok, Err`;
  - unsealed class/interface: must include a catch-all unless a type pattern
    matches the entire scrutinee type (a pattern of the same type covers all
    values);
  - **sealed class/interface:** a catch-all is not required when every direct
    permitted subtype is covered recursively. A subtype `D` is covered if some
    type pattern's type is a supertype-or-equal of `D` (e.g. a pattern for a
    superclass covers its subclasses), or if `D` is itself sealed and all of
    its permitted subtypes are covered. Missing coverage is reported as
    `non-exhaustive match on sealed type 'Shape': missing Circle` (nested
    sealed subinterfaces report their missing subtypes).
- A match whose arms all have type `Void` is a `Void` expression and may be used
  as an expression statement (e.g. arms that call `println`).
- The scrutinee is stored in a hidden local slot. Literal/enum arms compile to
  equality tests and jumps; type patterns compile to `IsInstance` class or
  interface checks (walking the runtime class hierarchy and flattened interface
  ids); catch-all/binding arms bind the scrutinee slot and jump to the result.
  A guard compiles after the pattern test/binding: a false jump targets the next
  arm, so bindings are installed before the guard runs and the arm value is
  skipped. A guarded catch-all does not terminate arm compilation; later arms
  remain reachable, while an unguarded catch-all does. The final arm value is
  the expression result.

### 5.8 Null safety

```
String? findName(Int id) {
    if (id == 1) {
        return "one";
    }
    return null;
}

String describe(String? value) {
    if (value == null) {
        return "missing";
    }
    return "name={value} ({len(value)})";
}

String? name = findName(1);
println(name!);
```

- **Nullable types** are written with a trailing `?` on `String`, `List<T>`,
  class, interface, enum, or record types; `Int?`, `Bool?`, and `Void?` are
  invalid (`T036`). `null` produces the null value. A nullable type can hold
  either a non-null value of its base type or `null`.
- **Safe use:** a nullable value cannot be printed, interpolated, indexed,
  iterated, passed where a non-nullable type is expected, or used with
  arithmetic/ordering. Using a nullable receiver for field access/assignment or
  method calls without checking is `T037`; other nullable type mismatches are
  reported as `T001`/`T005` with the nullable type name (`String?`).
- **Non-null assertion:** postfix `x!` evaluates `x`; if it is non-null, its
  value has the non-nullable base type. If it is `null`, execution aborts with
  runtime error `R006` (`null assertion failed`). Applying `!` to a non-null
  value is allowed as a no-op; applying it to the `null` literal is `T037`.
- **Equality:** `x == null` and `x != null` are valid for any nullable `x`.
  `null == null` / `null != null` are valid. Two values of the same nullable base
  type support `==`/`!=` when the base supports equality (`String?`, enum?,
  record?); a nullable value and a non-null value of the same comparable base
  type may also be compared (`String? == String`, `Color? == Color.Red`).
  Nullable lists and non-record class/interface values only support null tests
  (`T005` otherwise). At runtime, `null` equals only `null`; non-null values
  compare using their usual equality.
- **Flow narrowing:** the type checker narrows a nullable **local variable or
  parameter** to its non-null base type in these regions:
  - inside the `then` branch of `if (x != null)`; inside the `else` branch of
    `if (x == null)` (including `else if`);
  - after `if (x == null) { ... }` when the `then` branch always returns
    (`return`, `panic`, etc.) and there is no `else`;
  - after an `if`/`else` when one branch always returns, in the continuing
    branch (`if (x != null) { return ...; }` narrows after the `if`);
  - in the right operand of `x != null && ...` (and chained `&&`) and of
    `x == null || ...` (and chained `||`);
  - inside the body of `while (x != null) { ... }`.
  Assigning to the local clears its narrowing because the assigned value may be
  `null`. Narrowing applies to locals/parameters only; field access still
  requires a null check into a local or `!` on each use.
- **Type-test narrowing:** `x is T` narrows a local variable/parameter in the
  true branch of `if (x is T)`, in the right operand of `x is T && ...`, and in
  guard clauses the same way as null checks (§5.9). Assigning to the local
  clears the narrowing.
- **Nested nullable types:** `List<String?>` holds nullable elements; loop
  variables must be declared nullable to receive them when iterating unless
  narrowed. `List<Int>?` is a nullable list; unwrap/narrow before indexing,
  `len`, `push`, or iteration. Records can have nullable components
  (`record Note(String text, String? tag)`) and nullable values print as `null`
  inside lists and records. `toString(nullable)` is rejected until narrowed.

### 5.9 Type tests and casts

```
Bool isDog = animal is Dog;
Dog dog = animal as Dog;
Dog? maybeDog = maybeAnimal as Dog?;
if (animal is Dog) {
    println(animal.breed); // animal narrowed to Dog
}
```

- `expr is Type` is a `Bool` expression: `true` when the runtime value is a
  non-null instance of `Type`; `null` yields `false`. `expr as Type` returns the
  original value with static type `Type` if the runtime check succeeds.
- `is` and `as` bind tighter than comparisons/equality and looser than `+`/`-`,
  are left-associative, and their right operand is a type name
  (`Type name` / qualified / `?`, parsed like other type references):
  `a is Dog == true` is `(a is Dog) == true`; `a + 1 as Int` is
  `(a + 1) as Int`; `a as Animal as Dog` casts left to right.
- **Operand and target types:** both must have nominal reference types: class
  (including records), interface, or enum (`T040` otherwise; `Int`, `Bool`,
  `String`, `List<T>`, `Result<T, E>`, `Void`, and `null` operands/targets are not
  nominal).
  The operand may be nullable, and `as` targets may be nullable (`Dog?`, which
  includes null); `is` targets must be non-nullable (`T040` for `is Dog?`).
- **Static possibility (`T040`):** a test/cast is allowed when the operand and
  target may overlap: one is assignable to the other, two interfaces may be
  implemented by a common class, or a non-record class and an interface may
  overlap (a subclass could implement it). Unrelated classes/records/enums,
  records/enums against interfaces, class/enum pairs, etc. are rejected with
  `T040` because the test/cast can never succeed. Unknown target types are
  `T003`.
- **Runtime semantics:** `is` checks the runtime class hierarchy for class
  targets, transitive implemented interfaces for interface targets, and runtime
  enum identity for enum targets. `as` performs the same check:
  - matching value → returns the value unchanged with target type;
  - mismatched value → runtime error `R007` (`type cast failed`);
  - `null` with nullable target → returns `null`;
  - `null` with non-nullable target → runtime error `R007`.
- **Flow narrowing:** in the true branch of `if (x is T)` and the right side of
  `x is T && ...`, a local/parameter `x` narrows to the more specific of its
  static type and non-null `T` (e.g. `Animal?` narrows to `Dog` for `x is Dog`).
  Only locals/parameters narrow; fields require `as`/a local copy. Assigning to
  the local clears narrowing.
- `as` can be chained (`value as Animal as Dog`), with each cast checked at
  runtime. `is`/`as` never mutate the value; they operate on the existing
  reference.

### 5.10 Result and error propagation

```
enum ParseError { Empty, Negative }

Result<Int, ParseError> parse(Int n) {
    if (n < 0) {
        return Err(ParseError.Negative);
    }
    if (n == 0) {
        return Err(ParseError.Empty);
    }
    return Ok(n);
}

Result<Int, ParseError> parseDouble(Int a, Int b) {
    Int x = parse(a)?;
    Int y = parse(b)?;
    return Ok(x + y);
}

String describe(Result<Int, ParseError> result) {
    return match (result) {
        Ok(value) if value > 10 => "big:{value}",
        Ok(value) => "ok:{value}",
        Err(error) if error == ParseError.Negative => "negative",
        Err(error) => "empty",
    };
}
```

- **Type:** `Result<T, E>` is a built-in immutable result type with success
  payload type `T` and error payload type `E` (two type arguments, neither
  `Void`; `T003`/`T013`). `Result<T, E>?` is a nullable result and behaves like
  other nullable references for null tests, `!`, and `T036`/`T001`; `match` and
  `?` require a non-nullable result (unwrap or narrow first). Both payloads may
  themselves be nullable or generic (for example `Result<Int?, String>` or
  `Result<Result<Int, String>, String>`).
- **Constructors:** `Ok(expr)` and `Err(expr)` each take exactly one payload
  expression (`T004` otherwise) and are valid only in a `Result<T, E>` expected
  context (variable/field initializer, assignment, return, argument, list
  element, match arm, or nested constructor payload). The payload is checked
  against `T`/`E` (`T001` mismatch; `T011` for a `Void` payload) and the
  expression has the non-nullable type `Result<T, E>` from that context, so
  `Result<Animal, String> r = Ok(Dog());` and
  `Result<Int, String>? maybe = Ok(1);` both work. Without a result context,
  or with a non-result context, `Ok(...)`/`Err(...)` report `T041` (cannot infer
  the result type / requires a Result context). `Ok` and `Err` are reserved
  builtin names (`T009`).
- **Covariance:** `Result<T1, E1>` is assignable to `Result<T2, E2>` when `T1`
  is assignable to `T2` and `E1` is assignable to `E2` (payloads are immutable);
  this lets a narrow success/error result widen to a supertype result without
  runtime checks.
- **Printing and equality:** `Result` values are printable with `print`,
  `println`, `toString`, and interpolation as `Ok(payload)` or `Err(payload)`
  recursively (a payload that is a class instance renders `<instance>` as in
  lists). `==`/`!=` are not defined on `Result` (`T005`); use `match`, and
  nullable results support null tests/same-base nullable comparisons (§5.8).
- **Patterns:** `match` on `Result<T, E>` supports `Ok(name)`/`Err(name)` and
  `Ok(_)`/`Err(_)`, including pattern guards. `Ok(name)` binds `T` and
  `Err(name)` binds `E` (immutable locals scoped to the guard and arm value).
  Exhaustiveness requires unguarded `Ok` and `Err` arms or a catch-all;
  guarded arms do not count as coverage or make later arms unreachable
  (§5.7). Matching a non-`Result` scrutinee with `Ok`/`Err` is `T032`;
  nullable result scrutinees are not matchable (`T031`).
- **Error propagation `?`:** postfix `expr?` is valid when:
  1. `expr` has non-nullable type `Result<T, E>` (`T041` otherwise, including
     nullable or non-result operands), and
  2. the enclosing function's declared return type is non-nullable
     `Result<U, F>` with `E` assignable to `F` (`T041` otherwise; `?` is not
     allowed in `Void`, non-result, nullable-result, or field-initializer
     contexts).
  Its static result type is `T`. Evaluation evaluates `expr`; if the result is
  `Ok(payload)`, `?` produces `payload` and evaluation continues; if it is
  `Err(error)`, the enclosing function immediately returns that `Err` result
  value (an effective early `return`, preserving the original error payload and
  discarding any outer temporaries/arguments already evaluated). Thus
  `Ok(1)?` yields `1`, `Err("x")?` returns `Err("x")`, and chained statements
  such as `Int y = parse(b)?;` do not evaluate later subexpressions after a
  failure. `?` binds as a postfix operator alongside `!` (for example
  `10 + parse(a)? * 2` means `10 + ((parse(a)?) * 2)`), can appear inside
  conditions, guards, match arms, and nested calls, and a successful `?` does
  not itself create a runtime error code. `Err` propagation carries the runtime
  result object unchanged, so covariant error payloads remain type-safe.
- **Runtime representation:** results are GC-managed immutable objects with a
  variant tag and one payload value; the GC traces payloads. Constructors and
  `?`/patterns use `MakeResult`, `ResultIsOk`, and `ResultPayload` bytecode
  operations; malformed bytecode (bad tag, wrong stack, non-result value) is
  `R090`. `VELC` artifact version 4 serializes both result payload types.
- **Diagnostics:** `T041` covers invalid `Ok`/`Err` context and invalid `?`
  usage (non-result/nullable operand, non-result-returning function, or error
  type mismatch); `T003`/`T013` cover invalid result types; `T004`/`T001`/`T011`
  cover constructor arity/payloads; `T005` covers result equality; `T031`/`T032`/
  `T033` cover result matching.

### 5.11 Closures and function values

```
Func<Int, Int> makeAdder(Int amount) {
    return (Int value) { return value + amount; };
}

Int applyTwice(Func<Int, Int> f, Int value) {
    return f(f(value));
}

Int addOne(Int value) { return value + 1; }

Void main() {
    Func<Int, Int> addTen = makeAdder(10);
    println(addTen(5));                              // 15
    println(applyTwice((Int x) { return x * 2; }, 3)); // 12
    Func<Int, Int> reference = addOne;               // named function value
    println(reference(41));                          // 42
}
```

- **Function types:** `Func<P1, ..., Pn, R>` is a first-class callable type
  whose `n` parameter types are `P1..Pn` and whose return type is the last type
  argument `R` (`Func<Int, String>` takes one `Int` and returns `String`;
  `Func<Int>` takes no parameters and returns `Int`; `Func<Void>` takes no
  parameters and returns `Void`; `Func<Int, Void>` takes an `Int` and returns
  `Void`). At least one type argument is required (`T003`); `Void` is allowed
  only as the final return type (`T013`). Function types may nest
  (`Func<Int, Func<Int, Int>>`) and be nullable (`Func<Int, Int>?`). Function
  types are assignable contravariantly in parameters and covariantly in the
  return type, are not printable (`T001`), do not support `==`/`!=` (`T005`),
  and cannot be matched (`T031`). `Func` is a reserved built-in type name
  (`T009`).
- **Lambdas:** a lambda is a block with an explicit typed parameter list and no
  arrow: `(Int x, String s) { ... }` or `() { ... }`. Parameter types are
  required; parameters are immutable locals; duplicate names are `T009`.
  Return statements return from the lambda; a non-`Void` lambda must return a
  value on every path (`T008`). `break`/`continue` cannot target an enclosing
  loop (`T020`), and `this` is only valid in class/interface contexts as usual
  (`T021`). Lambdas are **target-typed**: the expected type must be a
  (possibly nullable) `Func` type (`T042` otherwise). The expected parameter
  count must match (`T042`); each expected parameter type must be assignable
  to the lambda's declared parameter type (the lambda may therefore accept a
  supertype, contravariantly); the lambda's return type is the expected `Func`
  return type, and return expressions are checked against it.
- **Named function values:** a top-level function name used as an expression
  produces a zero-capture function value with its declared signature (for
  example `Func<Int, Int> f = addOne;`). It can be assigned, passed, returned,
  and called through a function value; normal direct calls `addOne(1)` still use
  the direct call path. Function values can be compared against `null` only
  when nullable (and narrowed/`!`).
- **Calls through values:** `f(args)` is indirect when `f` resolves to a local
  variable/parameter of `Func` type; `expr(args)` as a postfix call invokes any
  expression that produces a function value (for example `outer(1)(2)`,
  `(obj.callback)(args)`, or a call on `maybe!` after narrowing/unwrapping a
  nullable `Func`). Calls evaluate the callee expression first, then arguments
  left to right. Argument count/type mismatches are `T004`/`T001`. Calling a
  value of non-`Func` type is `T042`; calling a nullable `Func` without
  narrowing or `!` is `T037`. `Result`-returning lambdas may use `?`
  propagation (§5.10), which returns early from the lambda frame.
- **Capture semantics:** when a lambda value is created, it snapshots **all
  visible named locals** from enclosing function scopes (parameters, loop
  variables, block locals, and captured locals of a nested lambda) by value in
  deterministic alphabetical order. Inside the lambda those captured bindings
  are immutable: assigning to a captured local is `T006`. Because capture is a
  snapshot, later assignments to the original outer variable do not affect an
  already-created closure; outer mutation before creation is visible in the
  captured value. Lambda parameters may shadow captured names. A lambda created
  inside a class or interface method additionally captures the receiver
  (`this`) after the named captures; fields and methods accessed in the lambda
  use that captured receiver, so field mutations through `this` remain live
  across calls. Nested lambdas recursively snapshot the enclosing lambda's
  parameters and captures. Capturing `this` in a field initializer is not
  allowed; lambdas in field initializers are rejected with `T042`.
- **Runtime/bytecode/codec:** each lambda is compiled as a hidden function with
  deterministic name `<lambda#N>` appended after ordinary functions; its leading
  parameters are the captured snapshots (`capture_count`), followed by declared
  parameters. Function values are GC-managed closure objects holding the
  function index and captured values (GC traces every capture). `MakeClosure`
  creates a closure from captured stack values; `CallValue` validates the
  closure, capture count, and arity (`R090` on malformed bytecode) and calls the
  closure function. `VELC` artifact version 5 (current format version 6) serializes `capture_count` and
  `Func` types (parameter types + return type).
- **Diagnostics:** `T042` covers lambda/function-value misuse (missing target
  type, signature mismatch, non-callable values, lambdas in field initializers);
  `T037` covers nullable function calls; `T008`/`T006`/`T020` cover lambda
  returns, immutable captures, and loop control inside lambdas; `T003`/`T009`/
  `T001`/`T005`/`T031` cover function type declarations and usage.

## 6. Statements

- **Variable declaration:** `[ "final" ] Type name "=" expression ";"` (§4.1).
- **Assignment:** `name = expression;` (`T002` undefined, `T006` immutable,
  `T001` type mismatch). Inside a method, a name that is not a local/parameter
  may resolve to a field (§4.3, §5.6).
- **Index assignment:** `target[index] = expression;` (§5.5).
- **Field assignment:** `receiver.field = expression;` (§5.6).
- Any other assignment target is `P009`.
- **`if (cond) { ... } else if (cond) { ... } else { ... }`:** condition must be
  `Bool` (`T007`); braces required; each branch has its own scope. No semicolon
  after the statement.
- **`while (cond) { ... }`:** condition must be `Bool`; body has its own scope;
  no semicolon after the statement. `continue` re-evaluates the condition;
  `break` leaves the loop.
- **`for (Type name in iterable) { ... }`:** typed loop variable, immutable
  (`T006` on assignment). The iterable expression is evaluated once; its type
  must be `List<T>` (`T019`). The declared variable type must be able to hold the
  element type — `T` must be assignable to the declared type (`T001` otherwise).
  The body has a new scope including the loop variable. The list length is
  re-read each iteration, so appended elements are visited; element updates via
  indexing are visible.
- **`for (Type name in start..end) { ... }`:** typed loop variable; the range is
  half-open `Int` values from `start` inclusive to `end` exclusive. Both bounds
  are evaluated once, left to right, before the first iteration; each must be
  `Int` (`T018`). The loop variable type must be `Int` (`T018`). If
  `start >= end` the body never runs. Since `name < end <= INT64_MAX`,
  incrementing cannot overflow. The loop variable is scoped to the loop.
- **`break;` / `continue;`:** only valid inside a loop (`T020`). `break` exits the
  innermost loop; `continue` skips to the next iteration. In a `for` loop,
  `continue` performs the loop's advancement step first. A `continue` in a `for`
  body cannot cause an infinite loop by itself.
- **`return;` / `return expression;`:** see §4.2.
- **Block:** `{ statements }` introduces a new scope; no semicolon after `}`.
- **Empty statement:** a stray `;` is accepted and does nothing.

There is no `switch`, `do-while`, labeled loop, or exception handling (`match` is
an expression; see §5.7).

## 7. Builtins

- `print(value)` writes one value to standard output.
- `println()` writes a newline; `println(value)` writes a value and a newline.
- `toString(value)` converts a printable value to `String` using the same
  formatting rules; for a `String` argument it returns the original string.
- `len(value)` returns the number of elements of a `List` or the byte length of a
  `String` as `Int`; other argument types are `T001`.
- `push(list, value)` appends `value` to `list` and returns `Void`; the first
  argument must be a `List` and the value assignable to its element type.
- `panic(message)` evaluates a `String` message and aborts with runtime error
  `R004` and message `panic: <message>`. Its type is the bottom type `Never`: it
  never returns and is assignable to any type.
- `assert(condition)` evaluates a `Bool`; returns `Void` when `true`, aborts with
  runtime error `R005` (`assertion failed`) when `false`. Assertions are not
  stripped in any build mode.
- `Ok(value)` / `Err(value)` construct a `Result<T, E>` value in an expected
  `Result<T, E>` context (§5.10); they are built-in constructors rather than
  ordinary function calls.
- Argument/type errors: wrong argument count is `T004`; wrong argument type is
  `T001`.
- Formatting: `Int` decimal with `-` for negatives; `Bool` `true`/`false`;
  `String` raw without quotes; `List` as `[elem, elem, ...]` recursively;
  `Result` as `Ok(payload)`/`Err(payload)` recursively; enum
  values as `EnumName.Value`; records as `Name(component, ...)` recursively;
  nullable values that are `null` render as `null` inside lists and records.
  Nullable values passed directly to `print`/`println`/`toString` are rejected
  (`T001`) until narrowed or unwrapped.
- Reserved builtin names (cannot be user function/class/interface/enum/record
  names; `T009`): `print`, `println`, `toString`, `len`, `push`, `panic`,
  `assert`, `Ok`, `Err`. `Result` is a reserved built-in type name.

## 8. Program entry point

For normal `run`/`check`/`build` (non-library) compilation, the compiler driver
requires a top-level function named `main` declared as
`Void main()` with no parameters and return type `Void`, in the package of the
explicitly compiled entry file. Missing or malformed entry `main` is `T010`.
Other packages may define `main`; those functions are ordinary package functions
and are not selected as the entry point. Libraries compiled with
`require_main = false` (for example `vela build --library`) do not have this
requirement; running such a `.vpk` directly reports `R091`.

## 9. Runtime errors

Runtime errors abort the program with a stable code, source location, and stack
trace notes. Output written before the error is kept.

| Code | Meaning |
|---|---|
| `R001` | Division by zero |
| `R002` | Remainder by zero |
| `R003` | List index out of range in `xs[i]` or `xs[i] = v` |
| `R004` | `panic(message)` executed |
| `R005` | `assert(condition)` failed |
| `R006` | Non-null assertion `x!` evaluated on `null` |
| `R007` | Type cast `as` failed (null or wrong runtime type) |
| `R090` | Invalid bytecode detected by the VM (never produced by the compiler) |
| `R091` | Missing or invalid entry point metadata (never produced by the compiler) |

There is no call-depth or memory limit yet; unbounded recursion can exhaust host
memory. Sandbox limits arrive with the agent/sandbox milestone.

## 10. Standard library

The standard library is written in Vela under `stdlib/std/` and is resolved
automatically for `std.*` packages. The loader searches user classpath roots
and archives first; if a `std.*` package is not found there, it loads the
package from the standard-library root selected from `VELA_STDLIB` (env path),
the build-time `VELA_STDLIB_DIR`, or `./stdlib`. A user classpath package with
the same `std.*` name replaces the bundled package rather than being merged.
Standard-library files are ordinary Vela packages (`public` declarations,
normal imports/visibility) and are embedded as `sources/std/...` when a built
`.vpk` uses them.

Current modules (concrete types because user-defined generics are not
implemented yet):

- **`std.math`** — `abs(Int)`, `min(Int, Int)`, `max(Int, Int)`,
  `clamp(Int value, Int low, Int high)` (normalizes reversed bounds),
  `sign(Int)`, `gcd(Int, Int)`, `lcm(Int, Int)`, `pow(Int base, Int exponent)`
  (negative exponents return `0`), `checkedDiv(Int, Int)` and
  `checkedPow(Int, Int)` returning `Result<Int, String>` (`Err("division by
  zero")`, `Err("negative exponent")`). Arithmetic follows wrapping `Int`
  semantics, including `abs(INT_MIN) == INT_MIN`.
- **`std.collections`** — `range(Int start, Int end)` half-open `List<Int>`,
  `sumInts(List<Int>)`, `minInt(List<Int>)`/`maxInt(List<Int>)` returning
  `Result<Int, String>` with `Err("empty list")`, `indexOfInt(List<Int>, Int)`
  (`-1` when absent), `containsInt(List<Int>, Int)`, `reversedInts(List<Int>)`.
- **`std.strings`** — `repeat(String, Int)` (count `<= 0` yields `""`),
  `join(List<String>, String separator)`,
  `surround(String text, String left, String right)`.
- **`std.testing`** — assertion helpers for `test` blocks: `assertTrue(Bool)`,
  `assertFalse(Bool)`, `assertEqualInt(Int expected, Int actual)`,
  `assertEqualString(String expected, String actual)`,
  `assertEqualBool(Bool expected, Bool actual)`. Failures panic (`R004`) with
  messages such as `panic: assertEqualInt failed: expected 1, found 2`.

Example:

```
import std.math.*;
import std.collections.*;
import std.strings.*;
import std.testing.*;

Void main() {
    List<Int> values = range(1, 6);
    println("{sumInts(values)} {gcd(48, 18)} {join(["a", "b"], "-")}");
}
```

## 11. Out of scope for this draft

Not implemented yet: generic classes/interfaces/records and generic methods, a
named `module` system beyond packages, static members,
secondary constructors, method overloading, `super` expressions, `this` escaping in field initializers,
`Map` and other collections, string indexing/slicing, field-level
flow-narrowing, smart casts, exceptions, concurrency, reflection, dependency
resolution, formatter, and metaprogramming.

## 12. Change control

- Diagnostic codes are stable identifiers; messages may improve, codes keep their
  meaning. New checks get new codes.
- Breaking syntax/semantic changes before 1.0 are recorded in `CHANGELOG.md`.
- Every accepted language rule should have tests in `tests/`.

## 13. JSON AST output

`vela ast <file.vela>` parses one source file (without type checking, package
resolution, classpath lookup, or a `main` requirement) and writes a
pretty-printed JSON syntax tree to stdout. The tree has deterministic field
order, `kind` discriminators, explicit nulls for optional fields, normal JSON
string escaping, and spans carrying source file, byte offsets, and 1-based
line/column positions (`null` when a span is absent). `.vpk` inputs are rejected
with exit code 2; missing/unreadable files exit 2; lex/parse errors render
normal text or `--json` diagnostics to stderr and exit 1. The complete node and
field schema is documented in [`ast-json.md`](ast-json.md). The library entry
point is `ast_to_json(const Program&, const SourceManager&)` in
`front/ast_json.hpp`.

## 14. Generic functions

```
T identity<T>(T value) {
    return value;
}

R combine<A, B, R>(A a, B b, R c) {
    return c;
}

List<T> repeated<T>(T value, Int count) {
    List<T> result = [];
    Int i = 0;
    while (i < count) {
        push(result, value);
        i = i + 1;
    }
    return result;
}

Void main() {
    println(identity(42));          // T = Int
    println(identity("text"));      // T = String
    println(repeated(3, 4));        // [3, 3, 3, 3]
    println(callWith((Int x) { return x * 2; }, 6)); // T inferred from 6
}
```

- **Syntax and scope:** a top-level function declaration may have one or more
  type parameters between its name and `(`: `ReturnType name<T, U>(params)`.
  Type parameters are identifiers scoped to that function's signature, body,
  and nested lambdas, and must be unique and may not collide with built-in type
  names (`T043`; duplicate/malformed lists are `T043`/`P001`/`P004`). Generic
  methods, generic classes/interfaces/records, bounded type parameters, and
  explicit call-site type arguments (`f<Int>(x)`) are not implemented in this
  milestone.
- **Signature validation:** at declaration, generic signatures are checked for
  unknown types, wrong built-in type arity, and invalid `Void` parameter/return
  uses (`T003`/`T013`) with each type parameter treated as an arbitrary
  nullable-able reference type. Generic `main` is rejected (`T010`). A generic
  function name cannot be used as a bare function value (`T043`).
- **Call inference:** calls infer type parameters by structural unification of
  each declared parameter `TypeRef` against the corresponding argument type:
  - a type parameter `T` binds to the argument type; repeated occurrences must
    agree (`conflicting type argument inference for 'T': ...`, `T043`);
  - `List<T>`, `Result<T, E>`, and `Func<P..., R>` recursively unify with the
    corresponding runtime type arguments (nullability must match for these
    containers); concrete parameter types (e.g. `String`, `Animal`,
    `List<Int>`) do not bind type parameters;
  - every declared type parameter must be bound by some argument (`cannot infer
    type parameter 'T' ...`, `T043`); calls with the wrong argument count are
    `T004`, and arguments not assignable to the substituted concrete parameter
    types are `T001`. Lambda and empty-list arguments are target-checked after
    inference using the substituted parameter type (so `apply((Int x) { ... }, 6)`
    and `pick([], "fallback")` work). Inference has no cross-argument widening:
    `choose(true, dog, cat)` requires arguments of a common static type.
- **Monomorphization:** each distinct generic function + concrete type-argument
  tuple produces one specialization function (cached/deduplicated), named
  `name<Type1, Type2>` (e.g. `identity<Int>`, `combine<Int, String, Bool>`).
  The generic template itself is not type-checked until instantiated: each
  specialization resolves all type parameters in the signature/body and
  type-checks the body concretely, so operations inside the body must be valid
  for each instantiated type (for example `value + 1` is valid for `Int` but
  reports `T005` for `String`). Generic bodies may call other generic functions
  (including recursively/mutually) and define lambdas; inference/instantiation
  is queued to a fixpoint with a safety limit of 1024 specializations (`T043`).
- **Runtime/bytecode/layout:** generic templates keep a harmless zero-parameter
  placeholder function at their registered function index; concrete
  specializations are appended after ordinary, lambda, and test functions, and
  calls are bound to the patched specialization indices. Specializations are
  ordinary bytecode functions with concrete types (no reified generic runtime
  values, no new opcodes, `VELC` version 6 unchanged). Generic functions cannot
  be used as first-class values because no instantiation is selected.
- **Diagnostics:** `T043` covers invalid generic declarations/inference/use;
  `T003`/`T013` cover signature types; `T004`/`T001` cover argument count/type
  mismatches; `T005` etc. surface concrete body errors per specialization.

## 15. REPL

`vela repl` is a line-oriented read-eval-print loop over standard input and
standard output. It compiles each accepted input through the normal compiler
pipeline (including package/classpath resolution and the standard library), so
the REPL accepts the same language and diagnostics as `vela check`/`vela run`.

- **Interactive vs. scripted mode:** when stdin is a terminal, the REPL prints a
  startup banner and `vela> ` / `...> ` prompts. When stdin is piped or
  redirected, no banner or prompts are written, making scripted output
  deterministic. `-cp`/`--classpath` entries are forwarded to compilation.
  `vela repl` takes no positional arguments and rejects `--json` and
  `--library`/`-o` with usage errors (exit 2).
- **Session state:** imports and top-level declarations persist for the
  session. Supported persistent inputs are `import` declarations and top-level
  function, generic function, class, interface, enum, record, and `test`
  declarations. Each new input is validated by compiling the full session
  snapshot with `require_main=false`; if validation fails, diagnostics are
  printed and the session is left unchanged. `package` declarations and
  definitions of `main` are rejected with explicit REPL errors. Because imports
  are stored separately from declarations, they are always emitted before
  declarations in generated snapshots.
- **Expression and statement evaluation:** an input ending in `;` is executed as
  statements inside a generated `Void main() { ... }` function and produces no
  value output of its own. Any other expression input is compiled inside a
  generated `Void main() { println(<expr>); }`, so its value is printed and the
  expression must have a printable type. Imports, declarations, and standard
  library packages from the session are visible to both forms. Every evaluation
  creates a fresh VM and heap: runtime values, heap objects, and local
  variables do not persist between inputs (only declarations and imports do).
- **Multiline input:** input continues while delimiters `()`, `[]`, `{}` or a
  block comment are unclosed, or while the last significant token is a
  continuation operator/delimiter, or while a control-flow/declaration header
  or `ReturnType name(...)` function header awaits its block. Strings cannot
  span lines; an unterminated string literal is reported (`L002`) instead of
  starting a continuation. Interactive continuation prompts are `...> `.
- **Commands:** `:help` prints REPL help, `:reset` clears accumulated imports,
  declarations, and any pending multiline input, and `:quit`/`:exit` leaves the
  REPL. Unknown `:...` commands report an error and continue. Commands are
  recognized at the start of a line, including during multiline entry.
- **Errors and recovery:** compile and runtime diagnostics use the normal text
  renderer (`<repl>` as the entry source name) and are written to stderr.
  Errors never terminate the session; the user can correct the input, reset, or
  continue. Normal EOF and `:quit`/`:exit` return exit code 0. The temporary
  workspace used for snapshot compilation is removed on exit.
- **Non-goals:** persistent runtime variables or VM heap state across inputs,
  definition of packages or `main`, JSON diagnostic mode for the REPL, line
  editing/history, embedded GUI/TUI widgets, and asynchronous evaluation.
