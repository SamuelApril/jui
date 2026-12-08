# Application API

`jui.h` is JUI's only public header. With `jui.lib` and `docs/sdk.md` it is
the whole SDK; the former extra headers (command palette, form extras, hover
help, table labels, tree edit, region shader contract) now live inside it.
Defining `JUI_SHADER` selects the HLSL region contract for shaders.

`jui.h` declares the C ABI for
windows, controls, styles, text, the painter and JGE graphics.
C and C++ applications use the same header. View declarations copy their
UTF-8 labels. JUI reads color strings during the call. Application state is
borrowed on the window thread.
`JUI_TREE_EDITABLE`/`JUI_TREE_EDIT` supply the optional row flag and edit action for trees
that use F2 or a label double-click to open an editor.
`jui_parse_color` uses the same CSS hexadecimal rules as JSS and writes a
packed RRGGBBAA value.

[Window and control reference](../docs/current-syntax.md) ·
[Container syntax](../docs/syntax.md).

The synchronous painter has fixed capacities, physical-pixel affine
geometry, rectangular clipping, premultiplied
color/images and R8 masks. Its stats distinguish logical storage and uploads.

Native embedding and shell descriptors also live in `<jui.h>`. Ordinary
application views use screen callbacks and `jui_*` item/property calls.
The static framework target is `JUI::NativeUI`. This header needs only
C standard headers. Including it performs no runtime initialization.

`jui_win32_open_external` passes a native file path or URL in UTF-8 to
Windows on the UI thread. The caller supplies an optional owner HWND and
handles failure.

The same header declares JSS class/ID/file bindings, an immutable parsed-sheet
handle, explicit release, owner-thread publication and diagnostics/stats. Parsing
may run on a worker; publishing may not. See [JSS](../docs/stylesheets.md).

The managed canvas API borrows the draw context during each scene. Its
device, surface and painter are acquired on demand. C++ callers may use
jui::drawing value types and label ownership helpers from this same header.

The native dispatch and directory-watch APIs are optional services in jui.h.
JUI opens their OS handles on request. Directory notices provide relative
UTF-8 paths and an overflow flag on the owner thread.

The JSON reader borrows input and exposes validated UTF-8 spans through the
C API and C++ facade. The writer sends bounded UTF-8 chunks to a caller sink.

Binary records can read and write fixed-width floating-point fields.
`JuiTreeModel` describes a window's virtual outline. Rows borrow UTF-8 text
and supply their depth, parent and disclosure state.

The C++ interfaces also expose `jui::text::isIdentifier`, `jui::Time`,
`jui::Url`, `jui::Library`, `jui::filesystem::FileLock` and
`jui::filesystem::mimeType`.
[Data and system services](../docs/current-syntax.md#text-dates-urls-and-system-services)

The Win32 page API exposes jui_win32_lower for placing a mounted child behind its native siblings, and jui_win32_move_page / jui_win32_raise_page for host-positioned overlapping children such as cards on a canvas.
`jui::drawing::Paint::zoom` composes a camera mapping onto a painter; save/restore keep it with the clip.

The Win32 API can place or hide a mounted view, resolve its focus ownership, and get or restore top-level window placement.

The native window API reports whether an owned popup has focus on the thread.

Use `JuiHandleWait` for one-shot Windows handle readiness on the UI dispatcher. `jui_system_media()` supplies system input and display preferences.

`JuiListRow` accepts a bounded SVG icon and an optional tint.

`JUI_WINDOW_RESIZED` reports client geometry changes. `jui_win32_focus_id` focuses the interactive item declared with `jui_id`.

Managed external canvas callbacks own renderer presentation. Input ports can include logical key text and extended cursor roles.
Buttons take SVG icons with `jui_icon`; `jui::Url` covers query items, display text and address-bar input.

The list model's menu flag places focus on an inset menu row. It leaves
list navigation and callbacks unchanged. CommandMenu can anchor to a
named view control above or below its right edge.
Virtual tree models can opt into layer-style reordering through their trailing
callback. The host supplies before, inside, and after slots and draws an
insertion indicator for destinations the callback accepts.

`JUI_TABLE_ELLIPSIS` lets table models opt overflowing cells into native
ellipsis and an unabridged hover tooltip.
