# Window host

`Window` owns root and embedded HWNDs, the message procedure, DPI and resize.
Forms use the [shared frame scheduler](../frames/README.md) for JGE readiness.
The host keeps a single thread-owned graphics service alive
while any participating window is open. `Input.cpp` routes the
[shared native input events](../input/README.md) through the laid-out view.
`Modal.cpp` balances enable/disable counts
along same-thread owner chains. `Accessibility.cpp` answers MSAA requests for the
retained control tree. Virtual tables provide header, row and cell IDs
through the window's existing MSAA provider.

`CanvasAccessibility.cpp` exposes custom-rendered controls from a borrowed
item model. It attaches to a client HWND through `jui_win32_accessibility_bind`,
answers MSAA queries, and posts requested notifications. The custom view
provides names, geometry, state, values, and actions on the window thread.
Tree rows can report the outline item role and expanded or collapsed state.

`Backdrop.cpp` applies a stylesheet's `window { backdrop: ... }` material
(Mica, Acrylic, tabbed) through DWM and reads the system animation setting
that JSS transitions honor. A window that opens with a material uses a
transparent JGE surface and no redirection bitmap.
The same host module fills a borrowed HWND's client area on request using
`jui_win32_fill_background`. The borrowed DC keeps its previous brush color.

`Pages.cpp` switches and sizes same-thread direct child HWNDs under a shared
region. It uses one position batch to hide the previous page and show the
incoming one. The caller owns the windows, active page state and focus policy.
The placement helpers skip unchanged rectangles and allocate no scene or
surface. Retained native siblings round shared edges identically at fractional
DPI and move together in one batch before callback slots place nested regions.
Forms and custom shells share the physical window placement record.
The form host retains two slot buffers so stable placement sets reuse storage
and failed candidate construction leaves the previous placement record intact.

Mount, open, focus, refresh, modality and close declarations are in
[`jui.h`](../../../include/jui.h). The owner thread controls handle lifetime.

An embedded form can mount directly into a caller-supplied physical region.
Preview toolbars use this to allocate a short surface from their first
frame. Tagged form commands run after input dispatch, and a modal owner can
wait for a JUI prompt through the native message loop. Placement helpers
also convert between logical client points and physical screen pixels.
The native modal wait returns cancellation when it encounters and reposts
the thread's shutdown message.

`jui_win32_open_dialog` opens a dialog inside its owner: a captionless,
rounded WS_POPUP card centered over the owner's client area, sized from
`jui_window_size` (else the measured content) and clamped to the owner with a
16 dp margin. The owner subclass re-centers it on moves, resizes and DPI
changes, and Escape closes it. Juicer opens every modal or dialog-like form
this way instead of a separate captioned window.

Before an active owned window (a dialog, overlay or choice list) is closed or
destroyed, `yieldActivation` activates its nearest visible, enabled owner.
Leaving that choice to Windows could hand the foreground to another
application once a choice list had been active, sending Juicer behind it.

Tabbed controls expose MSAA tab list, page tab and action roles. Page placement remains a separate HWND operation.
The host exposes JUI trees as outlines with virtual MSAA rows. The same
pointer and focus dispatch serves lists, tables and outlines.
MSAA reads and replaces extended UTF-8 input values. The setter verifies
the converted byte length before writing to the caller's buffer.

Page placement includes jui_win32_lower, which moves a child behind its siblings without activating it, jui_win32_move_page for signed positions past the parent's edges, and jui_win32_raise_page, which stacks a child above its siblings.

Retained windows offer a typed traversal callback at the focus boundary. Native window placement keeps restored outer bounds in screen coordinates.

The owner-chain focus query lets a calling editor distinguish a temporary popup from leaving the editor window.

The host uses the shared JUI reduced-motion query to apply Windows animation preferences to JSS transitions.

The resize notification follows client layout. Screens can post a command to redeclare content when a layout breakpoint changes.
Live nonzero client resizes update layout and child placement immediately
inside a [geometry frame](../frames/README.md#geometry-frames-8-december-2026):
the form and every child that changed present before `WM_SIZE` returns.
Scheduled paint reconciles the GPU target to the latest dimensions otherwise. Initial allocation, empty-target suspension and restoration
remain synchronous.
A device-loss result retires the affected host's renderer on the next
eligible paint. Hosts acquire a healthy shared graphics generation without
mutating a device still borrowed by siblings. The retained tree, focus and
native child placement survive; the scene's animation and glyph caches
are rebuilt. One automatic recovery is allowed before another successful
presentation. Terminal failures remain visible through the host status.
A combined native show/resize arranges current geometry before re-delivering
slots. A resize re-entering its own host during slot placement or resize
notification is reconciled after that pass. The host allows one synchronous
replay, then posts a continuation for further changes. Resize notifications
are delivered after the current geometry settles. Ordinary child placement
and resize stay synchronous; this is not a root-wide deferred layout pass.

`Frame.cpp` holds presenter frames (`jui_win32_frame_*`), `jui_win32_reparent` and `jui_win32_window_icon`.

Owned popups fit their borderless client bounds to the monitor work area.
The popup screen draws its own panel border.

The form host tracks keyboard and pointer focus for the focus indicator and JSS.

The form host can report the focused text input client rectangle without changing focus or capture.

Overflowing table cell tooltips are anchored to the visible cell and
dismissed when scrolling or rebuilding the model.

## Liquid-glass dialogs

`OwnerCapture` keeps a live Windows Graphics Capture of an in-window dialog's
owner (raw WinRT ABI through WRL; agile frame-arrived delegate that only posts
`captureWake`). `JuiWindow::updateBehind` copies the owner pixels under the
dialog's client area into a client-sized texture before each render, and the
scene's liquid slab refracts it. Requested by `window { backdrop: liquid; }`.

Dragging empty glass (no control under the pointer) moves a liquid dialog:
the window follows the captured pointer and keeps its offset from the
centered position, clamped inside the owner, when the owner moves or resizes.
`jui_glass_tuning` scales the slab's tint, frost radius, refraction and rim
light for the whole process; liquid windows use it from their next arrangement.
