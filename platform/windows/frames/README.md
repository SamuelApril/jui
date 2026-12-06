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

[Canvas and painter](../../../../../../docs/jui/painter-foundation.md)
