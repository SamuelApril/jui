# Windows GPU backend

JGE's Windows backend owns Direct3D 11 resources, surface creation and
submission. JUI integrates managed canvases with native HWNDs and provides
a painter for shapes, layered text and bitmaps. The host reports size,
visibility and presentation state.

A surface rebuild follows size or device changes. Callers keep source and
editor state independent of GPU resource identity. If a frame cannot be
recorded or presented, the canvas reports that result to its host through
the native callback.

Run the JUI window fixtures and the native editor render tests for the target
configuration. Use separate hardware and WARP runs when applicable.
[Painter foundation](../painter-foundation.md) ·
[Native editor verification](../../../JuicerDesktop/docs/editor/verification.md)
