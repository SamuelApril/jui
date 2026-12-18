# Changelog

## 0.1.0 (unreleased)

First public release.

- Native Win32 windows, controls, layout and JSS styles from C and C++.
- Juicer GPU Engine with a Direct3D 11 backend, built into `jui.lib`.
- GPU painter, managed canvases, text layout, input, accessibility and services.
- Prebuilt SDK for Windows x64 (`/MT` and `/MD`, Release and Debug) with
  `find_package(JUI)` support.
- The loop style: `while (jui_window("Title")) { ... }`, with controls that
  return `true` when used (`if (jui_button("Save")) ...`), `jui_submitted()` for
  Enter, and `jui_textf`/`jui_format` for formatted text. The callback style
  (`jui_run`, click functions) still works.
- Classes on the control itself: `jui_button("Save", "primary")`. Built-in
  words `primary`, `danger`, `muted`, `success`, `grow` and `disabled` work
  without a stylesheet.
- Groups with braces: `jui_row() { ... }`, `jui_column`, `jui_grid(n)`,
  `jui_stack`, `jui_scroll`, `jui_section("Title")`.
- Stylesheets like HTML `<link>`: any number of `jui_stylesheet` calls, anywhere,
  cascading in order and active while declared; `@import`; paths found next to
  the program or in its parent folders; loaded before the first frame; live
  reload of every file; `file:line:column` errors; inline `jui_style`.
- `jui_draw(w, h) { ... }`: GPU shapes (rectangles, rounded rectangles,
  circles, rings, outlines, gradients and lines) inside the loop.
- A new default look: a neutral dark palette, a clear blue accent, 8 dp
  rounded controls and wider default windows.
- `jui.dll`: the whole C API for GCC, Clang and other languages.
- Starter examples: hello, todo, form, draw, tabs, a Python example and an
  SDK consumer project.
