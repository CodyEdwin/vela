# GUI and TUI Applications in Vela — Roadmap

GUI and terminal (TUI) support are first-class goals for Vela, but they do
**not** belong in the compiler core. The core language stays small and
predictable; windows, terminal screens, events, rendering, widgets, and platform
integration live in modules built on three general-purpose primitives:

1. classes and interfaces (M3),
2. modules and package management (M4/M5),
3. a native-module / FFI boundary (M6, pulled forward if needed for GUI).

Both graphical and terminal interfaces share one state-driven UI model, layout
engine, widget vocabulary, and event model; only the backend and painter differ
(pixels vs. a terminal cell grid driven by ANSI/VT escape sequences). This
document records the intended architecture so earlier milestones do not paint us
into a corner.

## What "build a GUI app in Vela" should look like

A small declarative, state-driven UI. Sketch only — final syntax will follow the
language rules in `docs/spec.md`:

```vela
module counter

import std.ui.{App, Button, Column, Label, Text}

class CounterState {
    Int count = 0;
}

Void main() {
    // Closure/lambda syntax is illustrative; closures arrive in M4.
    App.run(CounterState(), (CounterState state, Ui ui) {
        Column(spacing: 8) {
            Label("Count: {state.count}");
            Button("Increment") {
                state.count = state.count + 1;
                ui.invalidate();
            }
        }
    });
}
```

The important properties for AI-assisted development:

- One obvious project layout and declarative view description.
- State is explicit; no hidden global UI state.
- Events are ordinary functions/closures.
- The compiler can check the whole app without launching a window (`vela check`).
- Headless/offscreen rendering and snapshot tests can run in CI without a display.

## Dependencies on the compiler/runtime

| Capability | Needed for | Milestone |
|---|---|---|
| Classes, methods, interfaces | Widgets, state objects, event handlers | M3 (classes/interfaces done) |
| Closures / first-class functions | Callbacks, declarative views | M3+ |
| Nullable types and `Result` | Event results, optional child nodes, error handling | M2/M3 (nullable types done; `Result` pending) |
| Modules + visibility | Clean `std.ui` boundaries, native module declarations | M4 (packages/imports + member visibility done; top-level visibility pending) |
| Package manager + native build step | Shipping platform backends | M5 (`.vpk` build done; dependency resolution pending) |
| Native modules / FFI | Talking to windowing and graphics APIs | M6 (or earlier) |
| Structured concurrency / event loop hooks | Responsive UIs, background work | post-v1 |
| Capability manifests | Sandboxed previews and agent-generated apps | M6 |

Iteration protocols over lists/ranges and generics are useful for widget
collections and typed state containers, but can be introduced incrementally.

## Native boundary

Vela should never call OS GUI APIs directly from the language core. Instead,
native modules expose a small C ABI:

- A `.vela` module declares native functions/classes (e.g.
  `native NativeHandle create_window(Int width, Int height);` — illustrative
  future syntax).
- A shared library (`.so`/`.dll`/`.dylib`) implements that ABI and is loaded by
  the VM with an explicit capability (`native.load`, `window`, `gpu`).
- Values cross the boundary through a restricted marshalling layer: primitives,
  strings, byte buffers, and opaque handles wrapped in Vela objects. Native
  libraries never see arbitrary GC pointers.
- C callbacks into Vela (event handlers, timers) are trampolines into VM
  closures, always invoked at a safe instruction boundary so the GC can move or
  collect normally.
- A native module is optional at build time: a headless `vela` build has no GUI
  dependencies; `vela build --with gui` or a package dependency requests the
  backend.

## Backend choice

### Graphical backend

Start with one portable backend that is easy to vendor and test:

- **Windowing/input:** SDL3 (Linux via Wayland/X11, macOS, Windows) behind a
  thin Vela wrapper. It gives us windows, input events, timers, clipboard,
  dialogs, and a 2D renderer with minimal platform-specific code.
- **Rendering:** draw through a small `Canvas` abstraction (rectangles, rounded
  rects, text, images, paths) implemented first on SDL's renderer/software
  surface and later on GPU APIs (Vulkan/Metal/OpenGL) if needed.
- **Text:** bundle a shape/measure backend (e.g. HarfBuzz + FreeType or a
  simpler bitmap/SDF font path for the first milestone); expose text metrics to
  the layout engine. Text shaping is a later optimization.
- **Windowing is a module, not a dependency of the core VM.** Third-party
  backends (e.g. a native toolkit wrapper) can implement the same backend
  contract.

### Terminal (TUI) backend

The TUI backend targets any ANSI/VT-compatible terminal and stays lightweight:

- **Terminal I/O:** a small native module (or later, a pure Vela module over a
  thin I/O builtin) provides raw-mode input, terminal size, resize events, and
  writing a frame buffer to stdout. No curses/ncurses dependency is required.
- **Cell-grid painter:** renders the shared layout/widget tree into a grid of
  cells (grapheme + style: fg/bg color, bold/underline/reverse), diffs against
  the previous frame, and emits minimal ANSI escape sequences. Alternate-screen
  and cursor-hide are opt-in per app; cleanup runs on normal exit and signals.
- **Widgets:** reuse the same Vela-level widget model and layout engine as the
  GUI backend (`Column`, `Row`, `Label`, `Button`, `TextInput`, `Checkbox`,
  lists, focus/tab order, scrolling). Focus rings and keyboard shortcuts are
  first-class.
- **Input:** keyboard events (including arrows/function keys decoded from
  escape sequences), mouse events where the terminal supports them, and paste.
- **Testing:** a headless virtual terminal renders to an in-memory cell grid so
  TUI snapshot/event tests run anywhere without a TTY, including CI.
- **Portability:** Unicode width/segmentation needs care; the first milestone
  can assume single-width ASCII/UTF-8 and degrade wide/combining characters
  predictably before adding full Unicode width tables.
- **Capability:** terminal access is gated by an explicit capability (for
  example `terminal`), so sandboxed/agent apps must request it.

## UI toolkit architecture (written mostly in Vela)

- **Immediate-mode core:** each frame builds a widget tree from the current
  state; inputs update state; the framework diffs layout and redraws. This keeps
  state flow one-directional and makes UIs easy to reason about and test. GUI
  and TUI backends consume the same tree through different painters.
- **Retained layout tree:** computed from the declarative description each frame
  (measure → arrange → paint). Widgets are plain Vela classes implementing an
  interface.
- **Headless test mode:** the same tree can be rendered to an offscreen buffer
  or simulated without a window. Snapshot/event tests are ordinary Vela tests.
- **Styling:** theme tokens and explicit style values; no global stylesheets in
  v1. Accessibility metadata (labels, roles, focus order) is part of widget
  definitions from the start, not bolted on later.
- **Assets:** images/fonts load through capability-gated file/embedded resources;
  hot reload can come later.

## Phased plan

- **G0 — Native module seam (with M6):** C ABI declaration syntax, native
  library loading, opaque `NativeHandle`, primitive/string marshalling, callback
  trampolines, capability gating, and unit tests that call a test native library.
- **G1 — Window and canvas:** SDL3 backend module; open a window, handle
  close/resize/key events, clear the screen, draw rectangles and text; run a
  headless mode in CI. Demo: `examples/gui/hello_window.vela`.
- **G2 — Layout and widgets:** measure/arrange engine, `Column`/`Row`/`Stack`,
  `Label`, `Button`, `TextInput`, `Checkbox`, scrolling, focus, keyboard
  navigation, hover/press states. Demo: counter and todo apps.
- **G3 — App model and polish:** application lifecycle, timers, clipboard,
  menus/dialogs, theming, DPI scaling, images, accessibility, packaging
  (`vela build` bundles the backend), and snapshot/headless test tooling.
- **G4 — Beyond CPU 2D:** GPU canvas backend, animation primitives, charts,
  richer text (shaping, bidirectional, emoji), optional native widget bridges.
- **T1 — Terminal backend (parallel with G1):** terminal I/O native module,
  cell-grid painter with ANSI diffing, alternate screen/cleanup, keyboard/resize
  events, and a headless in-memory virtual terminal for tests. Demo:
  `examples/tui/hello_tui.vela`.
- **T2 — Shared widgets on TUI (parallel with G2/G3):** layout engine and widget
  set running on the cell-grid painter, focus/keyboard navigation, text input,
  scrolling, styling/theming, and snapshot tests. TUI apps are ordinary Vela
  programs with no GUI dependency; a headless `vela` build can still run them.

## Non-goals for the core language

- No built-in UI keywords or HTML/XML-like syntax in the grammar. Any declarative
  UI syntax layers on top of ordinary expressions/functions/blocks and must
  desugar to normal Vela code; it must not make the core grammar ambiguous.
- No hidden global "current window" state in the standard library. Window/app
  handles are explicit values; this keeps tests headless and agent-generated code
  predictable.
- No dependency on a specific desktop toolkit or terminal library in the
  compiler or VM binary.

## Testing and quality gates for GUI work

- Headless mode must run on CI without a display (SDL dummy video driver or an
  offscreen surface).
- Every widget has unit tests for layout, hit-testing, and event handling.
- Golden image tests for rendering are optional and isolated from core `make
  check`; they run when the GUI backend is built.
- Native boundaries are fuzzed with malformed handles/strings as part of the
  sandbox milestone.
