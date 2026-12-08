# Drawing

DirectWrite measures and shapes UTF-8 labels converted to UTF-16. JUI
rasterizes the positioned runs with grid-fitted, two-axis grayscale coverage
at the physical DPI. Cached metrics and packed R8 masks serve drawing.
The JGE fragment shader loads one mask byte per covered glyph pixel and
computes the coverage of rounded boxes. One batched triangle list draws the opaque background,
controls and text through the JGE swapchain. Input state patches the
affected button vertices while reusing label geometry and the mask texture.
The current JGE surface presents a full frame.

The renderer reads the window palette and local color overrides from the
retained tree. Group fills precede their children in the same triangle list.
Local colors and theme changes use the same JGE pipeline.
JSS color updates patch retained background and label vertex ranges. Adding a
previously absent fill rebuilds scene geometry; width/gap changes use layout.
Vertex-buffer uploads and presentation remain whole-scene/full-frame.
Checkbox indicators and their check marks are evaluated in the same
pixel shader as the other controls.

`Shapes.hlsli` holds the shared shape math: the rounded-box distance and
normal, and Evan Wallace's closed-form rounded-box shadow. Each fill carries
its radius, border width and color, and a two-stop gradient; shadows are a
separate quad cut out under their item. `Effects.hlsl` adds the backdrop
passes: a dual-filter (Kawase) blur pyramid, frosted and liquid glass, and the
copy of the composed frame to the window. Scenes without blur or glass keep the
single pass; with them, `Scene::render` draws into a frame target in segments
and allocates the targets only while such items exist. Labels are keyed by
font (size, weight, family), not by control kind.

`Motion.{h,cpp}` implements JSS transitions: easing curves, premultiplied color
blending and the CSS reversing rule. The scene keeps one `Motion` per item
that declares a transition, draws such an item from the look its motion has
reached, and reports `moving()` so the window renders frames only until every
motion settles.

The device, pipeline and font formats are shared by JUI windows on one
owner thread. Each window retains its own bounded label cache, vertex
buffer and surface. The GPU texture grows with the live masks and the layout
cache drops the previous DPI's masks when the scale changes.

`ListScene.cpp` reads and draws only rows intersecting each virtual viewport,
including selection/check state and horizontal clipping. Cache exhaustion retries
the current visible working set instead of retaining every previously scrolled
label. Strings remain bounded to 4096 entries/64 KiB. Packed mask storage
grows lazily to at most 4 MiB of live CPU mask data and 4 MiB of GPU texture.
List color
restyles rebuild visible geometry while retaining layout. These bounds exclude
caller model data, transient candidates, vertices and graphics-driver memory.
Tables share the cache and request only cells intersecting the column and row
clips. Headers use the same horizontal geometry as the body.

[DirectWrite glyph analysis API](https://learn.microsoft.com/en-us/windows/win32/api/dwrite_2/nf-dwrite_2-idwritefactory2-createglyphrunanalysis).

## Painter

`PainterRegion.cpp` records shader regions: an application pixel shader
(`jui_shader_create`) on one quad, in order with other quads, with its own
b1 data copied into the recording. Regions never merge into a batch.
`PainterBlob.cpp` draws one smooth shape over up to 120 boxes with `Blob.hlsl`:
a smooth-minimum union of rounded-box distances with an optional inner edge
and outer glow, through the same region path and a pipeline the painter
creates on first use. `Paint::blob` splits taller shapes into bands that
share context rows, so band seams are invisible.
`Painter.cpp` owns fixed storage, pipelines and submission; `PainterGeometry.cpp`
validates and records ordered quads; `Painter.hlsl` draws shapes, inside strokes,
gradients, images and R8 masks. `Painter.h` is private storage. The painter
and the retained control scene are built into `JUI::NativeUI`.

`PainterText.cpp` records positioned glyphs and rules from JUI layouts. A
fixed-grid client can call `jui_text_face_glyphs` and
`jui_painter_glyph_run` with explicit cell positions. `GlyphAtlas` caches
physical coverage by face, size, phase and coverage mode. Active painters on
a device share an atlas generation and retain it for recorded draws.
`jui_painter_opaque_text` selects three-channel coverage and dual-source
blending for eligible opaque surfaces. That pipeline and its atlas pages are
created on first use. `TextCoverage.hlsli` handles monitor-aware correction.
`PainterGeometry.cpp` records procedural dots, waves, dashes, dither fills and
checkerboards with caller-defined physical cell size.
Geometry capacity can grow explicitly while retaining the pipeline and text
resources. [Rendering notice](licenses/README.md).

`jui_painter_upload_bitmap` uploads sampled premultiplied BGRA8 pixels to the
painter's device. The caller owns the `JuiBitmap` handle and keeps it alive
through any recorded scene that borrows it. `jui_bitmap_destroy` releases the
handle. `jui_painter_hardware` reports the adapter class cached by the painter
for settings such as opaque LCD glyph coverage.

Drawing.cpp implements the optional C++ geometry and painter API in jui.h,
including polylines (dashed or solid) and triangles. `Curve.cpp` implements
`jui::drawing::Curve`: cubic segments flattened once into a cached polyline
with cumulative lengths for sampling, distance and bounds. `Painter.hlsl`
fills `JUI_PAINT_TRIANGLE` quads as the unit triangle under their transform.
It converts logical coordinates to the canvas’ physical scale and forwards
ordered shapes and clip changes to the painter. Label.cpp owns UTF-8 layout,
metrics, placement and cluster-boundary ellipsis for short labels and manually
laid out text. Tree.cpp implements the canvas tree's row geometry, input and
viewport drawing. It reads flat rows supplied by the caller, reuses a fixed
64-entry cache of shaped labels and holds no branch or selection model.

TabScene draws the tab strip, selected indicator, optional close controls and overflow affordance from the retained item records.

`Icon.cpp` implements `jui::drawing::Icon`. It rasterizes its SVG source once
per physical size and tint through `jui_svg_rasterize`, uploads one bitmap
and reuses it for each draw. `release()` drops the texture with the view's
drawing resources.

### Text composition (November 2026)

Both text paths now composite grayscale coverage the same way:
`TextCoverage.hlsli`'s `correctedAlpha` applies the monitor's DirectWrite gamma
ratios and grayscale enhanced contrast, with Microsoft Terminal's
light-on-dark adjustment. Before this, the retained form scene
(`Scene.hlsl`: labels, buttons, lists, tables, tabs) blended raw linear
coverage, which leaves light text on dark themes thin and grey. `Window.cpp`
passes `jui_win32_text_parameters` for the window's monitor into
`Scene::render`; zero parameters reduce to raw coverage.

Painter glyphs use four horizontal subpixel phases (`glyphPhases`), as Skia
and WebRender do, instead of 64. Spacing stays even and the atlas holds at
most four rasterizations of a glyph per size instead of 64.

Form text uses `JUI_SYSTEM_UI`: Segoe UI Variable (Small, Text or Display
optical size) on Windows 11, otherwise Segoe UI.

Glyphs use each font's recommended DirectWrite rendering and grid-fit mode
at the run's pixel size (outline and aliased recommendations become natural
symmetric), as Zed's Windows renderer does.

Subpixel (ClearType-style) text is automatic in every JUI surface. Canvases
and the form scene use three-channel coverage with dual-source blending
(`lcdMain` in Painter.hlsl and Scene.hlsl) whenever the background is
opaque, the device is hardware, and the monitor reports horizontal RGB or
BGR stripes in landscape orientation outside a remote session. It does not
depend on the Windows ClearType switch; the monitor's tuned ClearType level
is used when present. Otherwise text is grayscale with the same gamma and
contrast correction. The form scene chooses its mode at layout time with
`Scene::textPolicy`, and its label cache drops masks when the mode changes.
Form trees paint only the visible list rows and use theme roles for disclosure
and selection. Indentation is shared with the canvas tree.

Extended form inputs keep one DirectWrite layout for drawing, caret geometry
and hit testing. The text cache rasterizes masks around the visible region
and shares the existing coverage memory limit with the rest of the form.

List icons share the form text atlas and use a separate bounded SVG key budget.

`Drawing.cpp`'s `Paint` keeps its origin and scale as doubles; `zoom` composes a
camera mapping, and `save`/`restore` keep it together with the clip.

The virtual list renderer draws inset, rounded highlights for menu rows.
Standard lists keep their existing selection paint.

The canvas painter and form scene share the rounded-box shadow shader. Canvas callers can draw the shadow on the parent surface behind a native child.

Table label ellipsis uses the leading caret of a shaped text cluster so a
shortened label keeps complete glyph clusters.
