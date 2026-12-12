# Direct3D 11 backend

`Device.cpp` creates a BGRA-capable device and its immediate context, then
queries DXGI for adapter information and the associated factory.

`Surface.cpp` draws each window frame into a private BGRA8 image. Present
copies the image into the window's `IDCompositionSurface` (BeginDraw,
CopySubresourceRegion, EndDraw). A new size creates a new composition surface
that replaces the old one in the same commit as its first frame, so a window
never shows an empty or stretched frame. Zero-size suspension releases the
image and keeps the last composed surface until the next frame replaces it.

`Composition.cpp` owns the thread's `IDCompositionDesktopDevice` and one visual
per HWND on the path from a presenting window to its top-level window. A
commit copies each window's client offset, clip, visibility and sibling
z-order from the live HWNDs into the visuals, then calls `Commit` once. A
surface update or visual change becomes visible only at that commit
([composition surface](https://learn.microsoft.com/en-us/windows/win32/directcomp/composition-surface)),
so JUI geometry frames (`jui_win32_geometry_begin/end`) defer the commit and
publish window moves and repaints together. Outside a frame each present
commits at once; a WinEvent hook re-commits when a registered window moves,
resizes, shows, hides, changes z-order or changes parent without repainting.
Before each commit the tree is reconciled with `SetParent` moves: a window
created under one parent (a parked editor view, a tab dragged out to a frame)
moves its visual under its current parent, or onto its own target when it
became top level. Several surfaces may present to one window (one view per
workspace); the last to present owns its content. A top-level window's
visual is not clipped and carries a backdrop beneath its whole tree
(`jge_win32_surface_backdrop`, a 1x1 surface in the theme window colour
scaled to cover the window), so area a resize exposes before content
presents shows the theme colour rather than whatever is behind the window
(those windows have no redirection bitmap). JUI windows that fill their
top-level window supply it from `--window`. Each top-level
window gets a topmost target: the tree composes above child HWNDs. Content
that renders itself joins the tree instead of presenting to a child HWND:
`jge_win32_composition_content` shows a composition swap chain (the browser
page) beneath a window's children and `jge_win32_composition_overlay` adds a
visual above them (the phone shell). With a null reference sibling,
[AddVisual](https://learn.microsoft.com/en-us/windows/win32/api/dcomp/nf-dcomp-idcompositionvisual-addvisual)
takes FALSE to put that overlay above both the backdrop and child visuals. A target placed below child windows
composed nothing in Juicer's composition-only shell window, though the same
setup works in a minimal window.

Composition surfaces have no frame-latency object. `readyEvent` emulates it:
after each present a clock thread waits for the next DWM frame (`DwmFlush`)
and signals the surface, so continuous rendering stays paced to the display.
A geometry frame takes its permit at once: an update the compositor has not
shown yet is replaced atomically by the next commit.

For a blocked JUI frame, `FrameWait.cpp` registers a one-shot
thread-pool wait. Its callback posts to the owner with the outcome. The owner
adopts the consumed grant before rendering. Destruction drains the wait
before closing the event. The host supplies physical dimensions and
handles device loss and buffer lifetime.

`Resources.cpp` updates default buffers and sampled textures in command
order. `Pipeline.cpp` creates D3D11 state from caller-supplied DXBC. `Render.cpp`
preserves submission order, avoids redundant binds within a pass and unbinds
resources after it. `Completion.cpp` provides reusable event queries with
nonblocking polling. DXGI present normally submits its commands. A separately
submitted batch can call the explicit flush operation.

Renderable images use one texture with RTV and SRV views. `Render.cpp` shares
window/offscreen drawing and supports clear/preserve content. `Interop.cpp` lends
those existing views without copies. External users must finish batches and
unbind context state before JGE draws. Formats are checked for sample/blend/target
support before allocation. No implicit cross-device synchronization is provided.
