# Rendering source views

SourceView shapes and caches visible rows. It records background,
diagnostic and selection overlays, caret, and text through the JUI painter.
Markdown uses projected display offsets and retains the original source
ranges. The same layout drives hit testing and selection rectangles.

The canvas owns rendering scheduling. JUI resolves theme colors and records
geometry and text commands for JGE. Native text measurement, shape cache
storage and device resources have separate lifetimes.

[Editor rendering](../../../JuicerDesktop/docs/editor/rendering.md) · [JUI painter](../painter-foundation.md)
