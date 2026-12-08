# Frame scheduling

`FrameSchedule` serves canvas HWNDs, native forms and the desktop caption.
Each drawing window keeps one pending wake. JGE waits on DXGI when a frame
permit is unavailable. A Windows thread-pool callback posts completion to
the owning HWND. Rendering, submission and presentation stay on that
window's thread.

Damage arriving during a wait updates the current view and shares the wake.
A successful Present with newer damage queues another frame immediately.
If a transient graphics call stays busy with the permit already held, the
shared scheduler uses a one-shot retry and reuses any prepared frame.
Cancellation drops stale wakes and preserves a consumed permit for a
retained swap chain.

Each canvas posts its own wake. A root-wide grouped wake (stabilization
patch 0015) was evaluated and removed on 2026-12-08: DXGI presents each swap
chain separately, so grouping saved only posted messages while adding a root
subclass, a registered message and reentrant SendMessage dispatch.

## Geometry frames (8 December 2026)

`GeometryFrame` turns one interactive layout step into one composed frame.
Every JUI form, managed canvas, raw canvas and shell caption is its own
flip-model swap chain, so moving an HWND used to show its previous buffer in
the new rectangle until a later scheduled paint: panels, scrollbars and text
shook while dividers or the window moved. Inside a frame, damage enlists the
window instead of scheduling it. When the outermost frame ends, each enlisted
window takes its DXGI frame permit (waiting at most 40 ms) and renders and
presents before the step returns, so placement and pixels reach the same
composition. Pointer-driven steps (divider drags, `SplitInput`, live window
sizing, Juicer's drawer grip) are aligned: the step first waits for the
compositor (`DwmFlush`), which also paces the drag to the display and lets
newer pointer moves coalesce in the message queue. The 16 ms divider and split
timers were removed. Every `WM_SIZE` of a form or canvas is an unaligned frame.
Applications open frames with `jui_win32_geometry_begin/end`. A permit that
does not arrive in time falls back to the scheduled paint and counts
`geometry_late`. The approach follows Flutter's Windows embedder, which blocks
`WM_SIZE` until a frame of the new size exists, and JUCE's vblank-paced resize
repaints.

Measured 8 December 2026 (isolated profile, AGENTS.md open, Explorer divider
and drawer grip dragged): 20 geometry frames, 72 synchronous presents, 0 late.
`canvas_busy` still counts ordinary DXGI pacing after a synchronous present.

[Canvas and painter](../../../docs/painter-foundation.md)

## Opt-in CPU timing diagnostics (Windows)

Set `JUI_PERF_TRACE=1` in the application's environment **before launching**
(the switch is read once per process/module). For example, from PowerShell:

```powershell
$env:JUI_PERF_TRACE = '1'
# Launch the application from this shell, with a debugger or DebugView attached.
```

Capture `JUI_PERF` messages from the Windows debug output. On active UI
threads, the instrumentation emits aggregate counts, total and maximum CPU
wall-clock milliseconds, and the count of calls exceeding a 60 Hz frame
budget, approximately once per second at the end of an outer measured scope.
No timer or final-flush callback is installed, so an idle thread or short
capture may not emit a final partial interval. Disable by removing the
variable before restarting the application.

The phases cover declarative layout/arrangement, slot placement, host resize,
paint, target resize, recording and Present; managed canvas geometry, ready,
client draw, submission and Present; and divider layout.
Scheduler counters distinguish requests, coalesced requests, direct wake
enqueues, delayed wakes, DXGI waits, timer retries, dispatched and
ignored tickets and successful presentations. Divider
move/changed counts include keyboard updates. Native placement counts are
planned placements (not successful Win32 calls). The ignored-dispatch count
can include unrelated timer messages. A resize error count includes transient
statuses such as NOT_READY. Canvas frame timing also includes external-frame
callbacks, but those callbacks' internal GPU operations are not instrumented.

These are per-thread aggregates across windows, not per-surface traces.
Timings are inclusive: do not add nested phase totals together. They measure
CPU elapsed time, not GPU execution, actual on-screen visibility or
input-to-photon latency. Debug output can perturb timings; use it to identify
candidate hotspots, then profile the uninstrumented build for final results.
The disabled path has no clock reads, allocations, or debug output after the
initial cached environment check. No public API or scheduler behavior changes.
