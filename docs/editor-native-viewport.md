# Native editor viewport

[Editor architecture](../../JuicerDesktop/docs/editor/architecture.md).

20 November 2026. The live source viewport now shapes and measures text through
JUI. A cached native layout supplies UTF-8 byte geometry for drawing, wrapping,
tab stops, hit testing, selection, decorations and the composition caret. JUI
opens the bundled JetBrains Mono files as a private DirectWrite font collection
and uses system fallback for other scripts. Syntax ranges retain their existing
foreground, weight, italic and underline settings. The viewport borrows a
contiguous document span and copies only a fragmented shaped prefix.
[DirectWrite custom font sets](https://learn.microsoft.com/en-us/windows/win32/directwrite/custom-font-sets-win10) ·
[DirectWrite text layout](https://learn.microsoft.com/en-us/windows/win32/api/dwrite/nn-dwrite-idwritetextlayout).

Source text, line numbers, whitespace, completion ghost text, IME preedit and
Pencil previews use JUI glyph positions. The shared JUI painter caches GPU glyph coverage. The native source view uses
LCD coverage on supported opaque surfaces and corrected grayscale otherwise. Cache
keys include the face, glyph, physical size and phase. Selection foreground
and projection masks share the hit-test regions, including wrapped and
bidirectional spans. DirectWrite COLR layers are implemented. Bitmap and
SVG-only fonts depend on available monochrome outlines. [DirectWrite color fonts](https://learn.microsoft.com/en-us/windows/win32/directwrite/color-fonts-preview).

JUI receives Win32 messages on one visible source viewport HWND. The viewport handles clicks, capture, wheel detents, context-menu
requests and hover using the native hit test. Physical key commands and
translated UTF-8 arrive separately. Completion, snippets, linked edits,
Pencil, symbol hover and Visual Code zoom consume the same editor commands
and pointer callbacks. Windows supplies dead-key and AltGr translation and
the candidate window. The view paints IMM preedit and positions the candidate
window using its native layout. The workspace message loop continues to call
Windows `TranslateMessage`. [Windows subclassing](https://learn.microsoft.com/en-us/windows/win32/api/commctrl/nf-commctrl-setwindowsubclass) ·
[Win32 translated text](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-translatemessage) ·
[GPUI Windows input](https://github.com/zed-industries/zed/blob/main/crates/gpui_windows/src/window.rs).

The editor core and JUI text/input have separate build targets. The desktop
mount translates Workspace placement, focus and external drag payloads.
Unhandled application shortcut keys continue to the Workspace. JUI exposes
baseline source accessibility through MSAA. Full text ranges and TSF remain open.

The 16,384-byte shaped prefix and 768 KiB per-view layout accounting remain
the source bounds. DirectWrite's internal layout/font allocations fall outside
that accounting. The native input path owns one small input binding while the view is visible. It uses synchronous callbacks and the existing frame wake.
The [Editor architecture](../../JuicerDesktop/docs/editor/architecture.md) records the active build
targets and remaining desktop dependencies.

## Source controls and Find and Replace

The source editor uses one viewport with two embedded `JuiScrollBar` states.
JUI computes thumb proportionality, track page steps, hover, capture and drag
with integer range values. Horizontal offsets use logical pixels and vertical
offsets use visual rows. The viewport draws both tracks using its existing
canvas and Nocturne palette. The content rectangle excludes the visible tracks
and drives the text layout, completion and diagnostic indicator placement.
Wheel handling uses the Windows page or line preference and accumulates partial
detents. Track paging advances once per click. Holding a track for repeated
paging and scrollbar accessibility are still open.
[Avalonia scrollbar behavior](https://docs.avaloniaui.net/controls/primitives/scrollbar) ·
[Windows capture notification](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-capturechanged).

The inline Find and Replace bar uses JUI fields, checkboxes and buttons. It
mounts on show and releases its native window and draw resources on hide.
Queries, replacement text and options are retained per pane and restore with
the existing session keys. The visible fields each accept up to 4095 UTF-8
bytes. Find uses Enter and F3, Previous uses Shift+F3, and Escape returns focus
to the source. Ctrl+F and Ctrl+H switch the mode while the bar has focus. JUI
exposes Enter submission and select-all for general fields through `jui.h`.

Juicer sends the selected UTF-8 range to JIE for literal, whole-word or regex
matching. The editor borrows a contiguous piece or assembles a fragmented
range. The resulting byte offsets drive selection and capture substitutions.
Juicer Editor Engine applies replacements and records undo. Workspace search
uses JIE's asynchronous job API. JUI links independently of both engines.
[JIE buffer matching](../../JuicerDesktop/docs/engines/intelligence/search.md) ·
 ·
[VS Code open-document matching](https://github.com/microsoft/vscode/blob/main/src/vs/editor/common/model/textModelSearch.ts).

Signature hints use a bounded JUI text layout in the editor canvas. The hint
follows its source position and fits above or below the line inside the viewport.
Closing it releases its text layout. It has the same text rasterization as the
source and requires no popup window or additional swapchain.

Accepting one completion chunk uses the same JUI grapheme boundaries as source
editing. It keeps emoji sequences and CRLF together when choosing the next chunk.

## Live editor internals

The source viewport draws directly through `jui_painter_text` and the shared
JUI painter. Fills, strokes, margin symbols, carets and diagnostic patterns go
through the same scene. Selections and Pencil masks retain their order and claim
disjoint scissors. JUI owns frame readiness, recording, backpressure and presentation for the source viewport. It reports the result at the host boundary. [Painting and resources](../../JuicerDesktop/docs/editor/rendering.md).

The completion list shapes visible rows, preserves candidate identity and
keeps the existing ghost-aware placement solver. Mouse navigation, keyboard
navigation, the scrollbar and the documentation pane use the source canvas.
The inspection badge and hover documentation also use the source canvas.
Hover text can be selected with source hit testing and copied through JUI.
Occurrence, delimiter and scope highlights consume source notifications and
a native JUI one-shot. Pointer exit retires hover marks immediately. JIE
queries run through the timer after input dispatch.
[Windows timer dispatch](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-timer).
Source context, Quick Fix and definition choices use the JUI popup host and
virtual list. An unavailable definition is reported in the source canvas.
Pencil and database submenus open as pages within that popup, with Back and
Left returning to the parent list. [Avalonia popups](https://docs.avaloniaui.net/controls/layout/containers/popup) ·
.

Open-file tab context commands share this popup with the terminal and session
rail. The callback resolves the tab's group and path at dispatch time. Pin,
close scopes, split and detach continue through the existing editor operations.
The compact Open files chooser uses a JUI form and popup. The sidebar owns
typed file records, visible row layouts and native JUI input.
[Shared command popup](../../JuicerDesktop/src/ui/shared/README.md).

The color swatch scan walks UTF-8 literal spans and uses the same CSS parser as
JIE and Color Studio. Named colors use the standard CSS sRGB lookup. JIE still
checks semantic context before admitting a source swatch. The first admitted
literal on a visible line supplies its color and source hit position. That
projection belongs to the view and is cleared when its text changes. The
editor's drop handler accepts UTF-8 text and a viewport point. The workspace adapter translates
its external drag payload and retains the existing cross-pane Pencil identity.
[CSS named colors](https://www.w3.org/TR/css-color-4/#named-colors).

Placement, focus handoff, application shortcuts and cross-pane OLE transport
belong to the Workspace mount. Completion rows, inspection status and hover
selection drawn inside the source canvas still require native accessibility
providers. The source uses bounded DirectWrite layout, atlas and geometry
storage. Runtime fidelity, memory and typing measurements remain deferred.

## Binary viewport

The hex viewer uses the shared JUI painter and input host. The byte grid keeps
visible row layouts and a viewport-sized byte window, with a JUI scrollbar
and copy popup. The native preview owns the search form and focus traversal.
DocumentIO retains the cancellable file search.
[Binary views](../../JuicerDesktop/docs/editor/hex-editor.md).

## Image previews and save recovery

Image zoom, pan, metadata, keyboard navigation and scrollbars use JUI. The
document worker decodes raster formats with WIC and rasterizes SVG through
the Windows Direct2D subset. The viewer uploads a single bounded texture and
reuses it for subsequent frames. [Image preview](../../JuicerDesktop/docs/editor/image-preview.md).

The autosave recovery prompt is a JUI modal that uses the shared form
stylesheet. Keep editing has initial focus and is also the result of closing
the prompt. Retry and Discard keep the existing save transaction and close
semantics. The workspace still decides when to run that transaction.
[Saving and recovery](../../JuicerDesktop/docs/editor/guide/saving-and-recovery.md).
