# Packages, Imports, and .vpk Packaging

Vela uses a Java-style package and import system together with a self-contained
archive format called **VPK** (Vela Package), the analogue of Java's JAR.

## Packages and imports

A source file may declare one package before its imports and declarations:

```vela
package com.example.app;

import com.example.util.Helper;
import com.example.util.*;
import com.example.util.add;

class Main {
    String describe(Helper helper) {
        return helper.label();
    }
}
```

- `package a.b.c;` is optional and must be the first declaration in the file.
- `import a.b.Name;` imports one top-level declaration (class, interface, enum,
  record, or function) from package `a.b`.
- `import a.b.*;` imports every top-level declaration of `a.b`.
- Top-level declarations are package-private by default; prefix them with
  `public` (`public class Helper`, `public Int add(...)`) to export them to
  other packages. Imports, fully qualified names, `extends`/`implements`,
  `permits`, and type patterns from another package require `public`; otherwise
  `M005`. Same-package access ignores top-level visibility. Top-level `private`
  is `P001`; member `public`/`private` is separate.
- Declarations in the same package are visible without imports, including across
  files in the same package directory.
- The unnamed (default) package cannot be imported by packaged files. Package
  files may import from packages on the classpath.
- Fully qualified names are accepted in type positions (`com.example.util.Helper
  helper`), `extends`, and `implements` clauses. Constructors, functions, and enum
  constants are normally brought into scope with imports.

Resolution order for an unqualified top-level name is:

1. the current package;
2. single-type/single-function imports;
3. wildcard imports.

Ambiguous wildcard imports are reported only when the ambiguous name is used
(`M002`). A single import that conflicts with another single import or with a
declaration in the current package is also `M002`. Unknown packages, unknown
imported declarations, and malformed imports are `M001`. Top-level declarations
within a package share one namespace; identical simple names in different
packages are distinct and safe.

Internally, packaged declarations are qualified (`com.example.util.Counter`),
which is what appears in diagnostic messages, runtime record printing, and stack
traces. The entry point is `main` in the package of the explicitly compiled entry
file; other packages may also define `main`, but it is not selected.

## Source layout and classpath

Packages conventionally mirror directories below a source root:

```
project/
  vela.toml
  src/
    com/example/app/Main.vela       package com.example.app;
    com/example/app/Extra.vela      package com.example.app;
    com/example/util/Tools.vela     package com.example.util;
```

Classpath entries are supplied with `-cp` / `--classpath` (multiple entries are
separated by `:` on Unix and `;` on Windows). An entry can be:

- a **directory** containing package directories (`src/` above), or
- a **`.vpk` archive** containing `sources/<package path>/*.vela` entries.

The loader adds the explicitly compiled entry file, its same-package siblings
(when its package is non-empty), and recursively every package referenced by an
import. When loading an imported package from a package directory, the file's
`package` declaration must match the directory (`M003`); the default package is
never auto-scanned for siblings.

## Standard library packages

`std.*` packages are resolved from a standard-library source root after user
classpath roots and archives; see spec §10. The root is selected from
`VELA_STDLIB`, the build-time `VELA_STDLIB_DIR`, or `./stdlib`. When an
application imports standard-library modules, `vela build` embeds the loaded
stdlib sources under `sources/std/...` alongside the application sources.

## vela.toml

`vela build` accepts a project directory containing `vela.toml`:

```toml
[package]
name = "com.example.app"
version = "1.2.3"

[build]
main = "src/com/example/app/Main.vela"
source = "src"          # optional source root added to the classpath
output = "app.vpk"      # optional default output path
library = false         # true builds a library with no entry point
```

- `[package] name` and `version` become manifest metadata.
- `[build] main` is the entry source file. For `library = true` it may be omitted;
  in that case every `.vela` file under `source` (or the project directory) is
  compiled.
- Relative paths are resolved against the project directory.
- `[project]` is accepted as an alias for `[build]`.
- The parser supports comments, quoted strings with basic escapes, and boolean
  `true`/`false`; unknown sections/keys and malformed values are rejected with a
  line number.

## CLI

```sh
vela run Main.vela                       # single file / source tree
vela check Main.vela                     # type-check only
vela run -cp src:lib.vpk Main.vela       # resolve imports through classpath
vela build Main.vela -o app.vpk          # package one source tree
vela build                               # build ./vela.toml project
vela build --library lib.vela -o lib.vpk # package a library (no main required)
vela run app.vpk                         # run packaged bytecode
vela check app.vpk                       # validate archive/bytecode
vela list app.vpk                        # list archive entries (jar-tf style)
```

`vela build` writes `built <path>` on success. Compile diagnostics go to stderr
for `run`/`build` and stdout for `check`; `--json` emits the same diagnostic JSON
document in all modes. If no `-o`/manifest `output` is given, project builds
write `<package-last-segment>.vpk` in the project directory and single-file builds
write `<file-stem>.vpk` in the current directory.

Exit codes: `0` success, `1` compile/runtime error, `2` usage/I/O/archive-format
error.

## VPK archive format

A `.vpk` is an ordinary ZIP archive (stored entries only, no compression or
encryption) with fixed timestamps and deterministic entry order, so standard
tools such as `unzip -l` can inspect it and builds are reproducible for identical
inputs. The archive contains:

| Entry | Purpose |
|---|---|
| `META-INF/MANIFEST.MF` | Java-like main-section headers (CRLF) |
| `META-INF/vela/program.velc` | Compiled bytecode artifact plus source snapshots |
| `sources/<package path>/<File>.vela` | Sources used when the archive is a classpath library |

### Manifest

`META-INF/MANIFEST.MF` is a simple main-section manifest:

```
Manifest-Version: 1.0
Vela-Version: 0.20.0-dev
Package-Name: com.example.app
Package-Version: 1.2.3
Main-Function: com.example.app.main
```

`Main-Function` is omitted for library packages. The parser rejects malformed
lines, duplicate headers, missing `Manifest-Version`, and unsupported manifest
versions.

### Bytecode artifact (`program.velc`)

The artifact is a little-endian binary file:

- Magic `VELC`, version `u32` (currently `6`; earlier versions are rejected as incompatible).
- Functions: name, arity, local count, capture count (`0` for ordinary
  functions, number of leading captured parameters for lambdas), source file
  id, return type, constant pool, instruction stream
  (`opcode:u8, a:i32, b:i32, offset:u32`).
- Classes: name, record flag, parent index, field count, constructor arity/index,
  transitive interface id list (used by runtime type tests), and virtual method
  table.
- Enums: name and ordered value names.
- Virtual dispatch selector names, `interface_count`, and `main_index` (`-1` for
  libraries).
- Test metadata: a list of `{name, function_index}` entries for top-level
  `test "name" { ... }` blocks. Decoding validates that every test function
  index is in range; `vela test app.vpk` runs these tests in fresh VMs.
- Source snapshots: name and text for every `FileId`; they let `vela run app.vpk`
  render compile-style runtime diagnostics and stack traces without the original
  source tree.

The decoder validates magic/version, lengths, counts, type nesting depth, opcode
numbers, boolean encodings, and trailing bytes, returning an error instead of
allocating on corrupt input. The VM continues to enforce all bytecode invariants
(`R090`/`R091`) at execution time.

### Using a VPK as a library

When a `.vpk` is placed on `-cp`, the compiler uses its `sources/` entries as the
source provider for imported packages and compiles them together with the
consumer program. This preserves full type safety and generic/package metadata
without requiring a separate binary linker yet. Running a `.vpk` directly
executes its embedded `program.velc` without recompiling.

### Archive diagnostics

| Code | Meaning |
|---|---|
| `M001` | Unknown package or declaration in an import, or invalid import syntax |
| `M002` | Conflicting imports, import/package name conflict, or ambiguous wildcard reference |
| `M003` | Source file's package declaration does not match its package directory |
| `M004` | A `.vpk` classpath archive could not be read or validated |

## Current limitations

- Stored-only ZIP entries (no deflate/zip64/encryption); malformed or unsupported
  archives are rejected with `M004`.
- VPK libraries are consumed from their embedded sources; binary-only library
  archives and compile-against-`.velc` linking are future work.
- There is no remote dependency resolver or repository yet; `vela.toml` has no
  `[dependencies]` section in this version.
- Top-level declarations support `public` vs package-private visibility; there
  is no file-private top-level modifier. Member visibility is implemented
  separately.
- The reserved `module` keyword is still for a future named-module system;
  packages are the current unit of namespacing and packaging.
