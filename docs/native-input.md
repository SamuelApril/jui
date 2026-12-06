# JUI Windows input

JUI supplies a native Win32 message decoder through `<jui.h>`. Keyboard
events carry the virtual key, scan code, extended flag and repeat count.
Committed UTF-8 text arrives separately, after Windows translates keys,
dead keys and input method output. An HWND owner initializes one
`JuiWin32Input`, feeds owner-thread messages to `jui_win32_input_message`,
and calls its existing window procedure for unhandled messages. Event data
lives through the synchronous sink. Keep the dispatcher and HWND alive for
that call. [Win32 character messages](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-char).

Pointer events carry physical client coordinates, buttons, fractional wheel
detents and capture loss. Modern Windows pointer messages include device
identity, pointer ID, contact state and pressure where available. JUI forms
leave touch and pen mouse promotion to Windows. The host owns focus, capture
and hit testing, then routes the decoded events to the focused, captured or
hit-tested control. Avalonia also locates routing and capture at the input
layer, with preview and bubble stages in its control tree. JUI forms use their
existing control dispatch. [Win32 pointer down](https://learn.microsoft.com/en-us/windows/win32/inputmsg/wm-pointerdown) ·
[Avalonia input events](https://docs.avaloniaui.net/docs/events/input-events).

An input port can use `jui_input_cursor` to assign a standard Windows cursor.
The cursor can update during pointer capture. The image viewer uses this for
pan feedback without changing its native capture and release flow.

The terminal input port opts into `JUI_PORT_SYSTEM_TEXT` for translated
Alt text. Windows still handles the window menu and system shortcuts.
The terminal handles VT keys on the physical event and consumes their
duplicate translated control characters.

Forms use `JUI_INPUT_SYSTEM_IME`. Windows draws preedit and candidates while
JUI receives commits as UTF-8. A native host can opt into
`JUI_INPUT_INLINE_IME` to receive preedit, its byte caret and active target
range. The host supplies the candidate window a client-pixel caret rectangle
with `jui_win32_input_caret`. Composition ends on cancel, commit without
further preedit, or focus loss. GPUI's focused text client illustrates the next
integration boundary for surroundings, replacement ranges and geometry.
[Win32 composition](https://learn.microsoft.com/en-us/windows/win32/intl/ime-composition-string-values) ·
[GPUI text client](https://github.com/zed-industries/zed/blob/main/crates/gpui/src/platform.rs).

The Unicode clipboard uses counted spans with a caller byte limit and LF
on read. Copy publishes movable `CF_UNICODETEXT` storage with CRLF. The
read callback runs after closing the clipboard. Forms can request just the
first line. This service also handles source and Pencil clipboard commands
and terminal copy, paste and link copy. Cuts edit only after clipboard
publication succeeds. Terminal paste uses the engine's existing 1 MiB UTF-8
limit and drops an oversized clipboard transfer as a unit. [Win32 clipboard formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats).

The file clipboard exchanges CF_HDROP and Preferred DropEffect with Explorer.
Its bounded codec is shared with drag and drop. Paths are UTF-8 with forward
slashes. Exact duplicates are removed while preserving Shell order.
The reader supplies the clipboard sequence with the paths. A cut-paste completion can consume
successful paths only if that sequence still matches under the clipboard lock.
[Shell clipboard formats](https://learn.microsoft.com/en-us/windows/win32/shell/clipboard) ·
[Clipboard sequence numbers](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getclipboardsequencenumber).

## Windows drag and drop

Use `jui_win32_drop_target` or `jui::DropTarget` to bind an existing HWND
on its owner thread. The callback receives enter, over, leave and drop
events. Client positions are available in physical pixels and 96-DPI
logical units. Return one offered action. Copy any needed data before the
callback returns. A hidden window clears the active hover. Window destruction
revokes the registration. Destroy the target handle before its callback state.

`jui::drag` starts a synchronous left-button drag loop. Defer the call until
the initiating input callback returns because navigation and target callbacks
may run before the loop exits. The source can offer `CF_HDROP`, `CF_UNICODETEXT`
and registered byte formats. The reader converts text and paths to UTF-8 and
loads formats on demand. A transfer is capped at 1,024 paths and 8 MiB of
serialized payload. A typed local value is available only from the active
same-thread source. Return `JUI_DRAG_MOVE | JUI_DRAG_TARGET_MOVES` for a file
operation the target owns so the source leaves the originals to the target.

[OLE targets](https://learn.microsoft.com/en-us/windows/win32/api/oleidl/nn-oleidl-idroptarget) ·
[OLE source loop](https://learn.microsoft.com/en-us/windows/win32/api/ole2/nf-ole2-dodragdrop) ·
[Shell transfer effects](https://learn.microsoft.com/en-us/windows/win32/shell/datascenarios).

## Text movement and selection

Logical arrows and deletion in JUI fields, source and Pencil use the shared
grapheme lookup. Adjacent ASCII uses neighboring bytes with explicit CRLF
handling. Unicode uses Windows ICU through a lazily resolved system DLL and
one iterator per calling thread. Windows 10 releases preceding 1903 use
`icuuc.dll`. ICU returns UTF-8 byte indices and releases its borrowed text
before the call returns. The host falls back to scalar boundaries if ICU
fails. The editor borrows a contiguous row and copies a fragmented row when
its Unicode context is needed. [Windows ICU](https://learn.microsoft.com/en-us/windows/win32/intl/international-components-for-unicode--icu-) ·
[ICU boundary analysis](https://unicode-org.github.io/icu/userguide/boundaryanalysis/).

`jui_text_trim` returns the retained byte length and start offset in a
borrowed UTF-8 span. It uses the Unicode White_Space property and the same
Windows ICU loader. Pencil uses it to recover line-context anchors without
allocating a separate Unicode buffer.
[ICU character properties](https://unicode-org.github.io/icu-docs/apidoc/released/icu4c/uchar_8h.html).

Key, focus and pointer decoding use caller state and stack events. Short IME
strings fit stack buffers and large platform payloads are bounded. Editor
IME replacement and caret queries use the existing source tree's UTF-16
coordinates. Ordinary character notifications decode the final UTF-8 scalar
without constructing a separate string or code-point array.

## Desktop input boundaries

Native input ports deliver pointer, keyboard, focus, IME and capture events to the owning view. Workspace source and terminal panes apply their own commands through their respective native adapters.

## Native worker and file notifications

Create a message-only queue with `jui_win32_dispatch_create`. A worker can
post an owned task payload through `jui_dispatch_post`. JUI runs that task
on the queue's thread. Close on that thread, then release the caller's
reference. Worker references keep the closed handle valid while their jobs end.

`jui_directory_watch` registers a directory with the queue. A change callback
borrows relative UTF-8 paths for the duration of the call. An overflow asks
the client to inspect its tracked files again. JUI's Windows backend handles
directory notification and cancellation. The editor uses the callback to
decide which documents to check on its worker. [Windows directory notification API](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-readdirectorychangesw).

## Scrubby labels (`jui_scrub`)

`jui_scrub(change, state)` after a `jui_text` makes that label adjust a value
the way Photoshop and Figma labels do. Dragging it left or right reports one
whole step per 2 DIPs (Shift ×10, Alt tenths): `JUI_SCRUB_BEGIN`, then
`JUI_SCRUB_MOVE` with the steps since the press, then `JUI_SCRUB_END`, or
`JUI_SCRUB_CANCEL` on Escape or lost capture. A wheel detent over the label
reports `JUI_SCRUB_STEP` (±1, scaled by the same modifiers). The cursor shows
horizontal resize over the label. The callback, state and the label's
`jui_tag` are copied at the press, so the app may refresh during a drag.
Implemented in `platform/windows/controls/ScrubInput.cpp`; Visual Code's Text
section uses it for Size, Leading, Tracking, Word spacing and Indent.
