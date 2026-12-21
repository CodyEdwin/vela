# stdlib

The Vela standard library lives here starting in M4. Most modules will be written
in Vela itself, with a small set of native primitives exposed to the VM.

Planned core modules:

- `std.core` — primitive helpers, `toString`, assertions
- `std.collections` — `List`, `Map`, `Set`
- `std.io` — console and file I/O (capability-gated)
- `std.json` — serialization driven by reified generics
- `std.testing` — support for built-in `test` blocks

Nothing in this directory is built yet; M1 programs use the `print` / `println`
builtins only.
