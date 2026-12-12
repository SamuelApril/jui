# DirectWrite text layout

`Fonts.cpp` opens app-private and system font collections and resolves a shared
factory, font metrics and fallback. `Layout.cpp` creates immutable styled UTF-8
layouts and retains a byte map. `Geometry.cpp` answers wrapped rows, caret,
hit testing and disjoint selection regions. Single-line source layouts can
request indented wraps. The first row uses the full width, then a second
layout fits the continuation inside the measured leading indent. Carets,
selection geometry, and glyph drawing share the same offsets. `Draw.cpp` visits positioned glyph
runs and rules, preserves COLR layers and supplies grayscale glyph coverage at
the requested physical size through the existing rasterizer.
`RenderParameters.cpp` reads the Windows monitor's text gamma, contrast and
pixel geometry. Painter text and the desktop recorder share that policy.

All public types and calls are in [jui.h](../../../include/jui.h). Layouts
own their DirectWrite references. Glyph faces are borrowed during drawing and
can be retained by an atlas. The adapter reports retained arrays and effects
without estimating the OS allocations. This layer has no dependency on a window,
canvas or the editor document model.
