# Shared painter and offscreen composition

Implemented 14 November 2026, following the [JUI architecture](architecture.md).
This records the additive foundation before the [desktop shell cutover](desktop-shell.md).
At this foundation checkpoint application screens had not migrated.
The existing JUI scene, editor, terminal and browser retain their rendering paths.
The complete framework plan remains open.

## Programmed capabilities

The painter is built into `JUI::NativeUI` and declared in the public C
[header](<../../src/frameworks/Juicer Native UI/include/jui.h>).
It uses JGE for GPU operations, independently of JUI control and window hosting
or DirectWrite. Parent and standalone CMake builds include the target. Existing
public descriptor layouts and ABI versions are unchanged.

The painter records solids, vertical gradients, rounded fills, inside borders,
BGRA8 premultiplied images and R8 masks. Affine transforms map local geometry into
physical pixels; rectangular clips intersect the target. Rounded edges use
derivative-scaled coverage with an outside geometry margin for transformed edges.
This is the primitive rasterizer; general paths remain separate work.

Caller colors are quantized to premultiplied RGBA8 before interpolation. Gradients
and blending currently use UNORM output space. Images must contain premultiplied
color. Profiles, LCD coverage and optical text correction remain future services.
Passing pixel checks does not establish the final typography/color-quality policy.

Adjacent operations sharing a texture and clip merge without reordering. Fixed
quad/batch capacities reserve CPU arrays and a GPU vertex buffer at creation.
Recording has no heap allocations. Capacity exhaustion returns `JGE_LIMIT` without
discarding earlier draws. Nonfinite geometry, singular transforms and unsupported
texture formats fail admission. Assets stay borrowed through render/reset. All
operations remain synchronous on the device owner.

Unchanged scenes reuse uploaded geometry. `jui_painter_stats` reports CPU logical
capacity, GPU vertex capacity, upload count/bytes and quad/batch counts. CPU capacity
includes the painter and arrays, excluding allocator overhead. GPU vertex capacity
excludes textures and driver overhead. Six 56-byte vertices cost 336 bytes per quad
in each geometry copy. Instancing and partial updates require workload comparisons.

## Offscreen resources and integration

[jui.h](<../../src/frameworks/Juicer Native UI/include/jui.h>)
adds renderable R8/BGRA8 images and CLEAR/PRESERVE load operations. One backing
image has sampled and render-target views, with no CPU mirror. Storage counts in
JGE's texture budget. Sampled-only textures cannot become targets implicitly.

Core validation checks all draws before clearing. Self-sampling, foreign-device
resources, invalid vertex ranges and invalid clips fail. Window and texture passes
share D3D11's ordered draw path and release bindings afterward. A later draw can
sample a preceding target without a CPU wait. Offscreen work without presentation
uses existing submit/completion APIs when submission or completion is needed.

`jge_texture_info` returns immutable storage dimensions and format.
`jge_d3d11_texture_interop` lends the existing native image and views on the owner
while its JGE handle stays alive. A future Direct2D/browser adapter can query a
compatible DXGI surface. External batches must finish and unbind before returning
to JGE. The browser adapter and cross-device sharing are not implemented here.

The implementation follows the comparative [JUI verification](validation.md) and
Microsoft's [output-target](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-omsetrendertargets)
and [sampled-resource](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-pssetshaderresources)
binding rules. Feedback is rejected before modifying pixels instead of depending
on D3D11 silently clearing a conflicting binding.

## Verification

Exercise canvas recording, bitmap and native text drawing, clipping, presentation completion and window lifetime. Use the relevant [native UI fixtures](<../../src/frameworks/Juicer Native UI/tests/README.md>).
