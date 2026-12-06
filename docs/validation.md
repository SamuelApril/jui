# Native UI verification

Use the [framework tests](<../../src/frameworks/Juicer Native UI/tests/README.md>)
and the native application fixture appropriate to the view.

- Validate control identity, labels, focus, keyboard action, pointer
  capture, resizing, and window lifetimes through the native host.
- For rendering, verify the intended theme, DPI, font, and display.
  Record the driver and whether the backend used hardware or WARP.
- For text, include grapheme boundaries, mixed directions, selection,
  IME, and wrapped lines.
- For worker results, exercise cancellation, owner destruction and a
  superseding request.

Run timing checks separately from compilation and packaging. Record which
part of the path was timed. [Performance verification](../performance/README.md)
· [JSS checks](stylesheets-validation.md)
