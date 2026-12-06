# Direct3D 11 backend

`Device.cpp` creates a BGRA-capable device and its immediate context, then
queries DXGI for adapter information and the associated factory. `Surface.cpp`
owns a two-buffer BGRA8 DXGI flip chain. Clearing requires a frame-latency
permit. The permit stays with a prepared frame if presentation is busy.

Zero-size suspension releases the chain, view and event. A resize releases the
old view before asking DXGI for new buffers. The immediate capacity check has
a zero timeout. Backdrop surfaces bind their DirectComposition visual
behind native child windows so a window's material stays out of its child
slots. [DirectComposition window layers](https://learn.microsoft.com/en-us/windows/win32/api/dcomp/nf-dcomp-idcompositiondesktopdevice-createtargetforhwnd).

For a blocked JUI frame, `FrameWait.cpp` registers a one-shot
thread-pool wait. Its callback posts to the owner with the outcome. The owner
adopts the consumed grant before rendering. Destruction drains the wait
before closing the DXGI handle. The host supplies physical dimensions and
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
