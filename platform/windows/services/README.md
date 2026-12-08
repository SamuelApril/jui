# Windows services

`ProcessLaunch` starts a child with an explicit standard-handle list and
assigns it to a kill-on-close job at creation. `Process` waits on overlapped
pipes and the process handle so output can progress alongside stdin writes.
Each asynchronous invocation posts one completion to the caller's JUI
dispatcher. Cancellation wakes the wait. The Terminal uses ConPTY for its
interactive sessions. [Win32 process creation](https://learn.microsoft.com/en-us/windows/win32/procthread/creating-processes).
`ProcessEnvironment` uses the same Win32 environment reader as process
launch. Native argument tails accommodate programs with their own parser,
including `cmd.exe`. The installer requests a per-process job memory bound
and the last bytes of each diagnostic stream.

`Dialogs.cpp` hosts system open, save and folder pickers with an owner HWND,
and `jui::chooseFile`, their C++ form returning a `/`-separated UTF-8 path.
It also opens UTF-8 paths and URLs through their Windows associations, using
the same owner and COM initialization as the pickers. [Windows shell associations](https://learn.microsoft.com/windows/win32/api/shellapi/nf-shellapi-shellexecutew)
`Font.cpp` resolves metrics through DirectWrite from a font file or installed
family. `FontCatalog.cpp` implements `jui::fonts::Catalog`. It scans installed
families and faces (weight, italic, style name, file) on a background lane.
It rescans when the DirectWrite collection's expiration event fires, so a
newly installed font appears without restarting. `GlyphCoverage.cpp` prepares hinted coverage from a positioned glyph
run for JUI’s control scene and painter.
`Raster.cpp` decodes WIC raster frames for caption artwork and caller-owned
thumbnails. It bounds the encoded bytes, source dimensions and destination.
[Windows Imaging Component codecs](https://learn.microsoft.com/en-us/windows/win32/wic/native-wic-codecs)
Each service runs when called. Callers use [`jui.h`](../../../include/jui.h).

Timer.cpp owns cancellable one-shots against same-thread HWNDs. An armed
timer retains one callback and its state. Cancel clears the callback, owner
destruction detaches it, and explicit destroy releases its small handle.

Dispatch.cpp supplies the message-only queue for native worker completions
and its C++ owner-thread helpers. Under sustained backlog, the dispatcher
uses its existing timer for a continuation after eight posted deliveries
when input or paint is waiting on the owner thread, allowing the normal Win32
pump to service them; with nothing waiting it keeps posting, so a backlog
never pays a timer interval without a reason. Ready handle waits
are delivered in readiness order and at most four consecutive waits precede
a queued ordinary task when both kinds are pending. A continuation is still
scheduled before client code to support nested message loops; callbacks are
not preempted. If both wake mechanisms fail, delivery retains the existing
synchronous fallback. WorkQueue.cpp owns the lazy Windows worker
lane, bounded admission, pending job priority, dropping unstarted jobs and
optional Windows background mode for low-priority lanes. TimerObject.cpp
provides the C++ `jui::Timer` (one-shot or repeating, over `jui_win32_after`)
and owner-scoped `jui::Deferred` calls.

`PathText.cpp` cleans, joins, relates and splits UTF-8 paths with Windows
root and case rules, matches wildcard names, converts file: URLs, tests
containment and builds `\\?\` system paths. `FileAccess.cpp` reads file
status, canonical paths and whole files; creates, removes, renames and copies
without replacing an existing destination; owns `jui::filesystem::File`
handles and temporary folders; and formats Windows error text. `Text.cpp`
holds the UTF-8 text operations (`jui::text`) and single environment-variable
reads.

`WindowsPaths.cpp` resolves known user folders through the Windows Shell
and finds executable files using the process environment. Relative names
are looked up in PATH order, with executable suffixes checked per entry.

DirectoryWatch.cpp implements the file-watching API declared in jui.h. Its
Windows backend uses overlapped directory notifications and a thread-pool
wait. It coalesces names and delivers them through the supplied dispatcher.
Callers choose the paths they care about and how to handle overflow.
[Windows directory notifications](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-readdirectorychangesw).

`DirectoryListing.cpp` enumerates logical drives and immediate children with
Windows wide paths. It counts entries while retaining only the requested page
and sorts the retained rows, with directories first. An optional lookup can
select the page with a particular child. [Windows directory enumeration](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstfileexw).

`AtomicFile.cpp` streams data to an exclusively allocated sibling file. Commit
flushes the data and publishes by replacing the destination or moving into a
free name. Scope exit cleans up an unpublished sibling. Settings uses the
same writer. [Windows file replacement](https://learn.microsoft.com/en-us/windows/win32/fileio/moving-and-replacing-files).

Settings.cpp implements `JuiSettings`, the typed key/value store declared in
jui.h: flags, 64-bit numbers, UTF-8 text and bytes in one binary file per
store. Values live in memory under a mutex. A change submits one thread-pool
work item that snapshots the newest values and replaces the file through
`AtomicFile`. Closing waits for the work item and flushes. Applications
choose the file path and key names.
Background and explicit flushes take the same writer lock before snapshotting.
This keeps an older snapshot from replacing a newer one and bounds each store
to one in-flight disk snapshot. Setting an in-memory value uses only the values
lock. [Windows thread-pool submission](https://learn.microsoft.com/windows/win32/api/threadpoolapiset/nf-threadpoolapiset-submitthreadpoolwork).

`DragDrop.cpp` binds native HWNDs to OLE on their owner thread and runs the
Windows drag source loop. `DragData.cpp` packages file paths, Unicode text
and registered formats and lazily reads data from the active transfer. The
public API supports typed same-thread data and Shell move acknowledgement.
Clipboard transfers reuse the same bounded CF_HDROP codec and registered
Preferred DropEffect format.
[JUI drag and drop](../../../docs/native-input.md#windows-drag-and-drop).

Svg.cpp implements `jui_svg_rasterize`: Direct2D draws an
`ID2D1SvgDocument` into a WIC bitmap render target on the calling thread
(Windows 10 1703 or later) and the premultiplied BGRA pixels are copied out.
An optional tint recolors every pixel and keeps its coverage, for monochrome
icons. Factories live for one call; a per-thread cache crashed at exit after
the host had uninitialized COM.
Direct2D ignores `<style>` sheets, which design tools such as Illustrator
use for `fill: none` and strokes. `SvgStyle.cpp` applies such a sheet's
`.class`, `type`, `type.class` and `*` rules as attributes before parsing,
with CSS specificity and order. Markup without a sheet is not copied.
A root with a fixed size (`width="24" height="24"`) is made to fill the
requested bitmap (a viewBox is synthesized when missing), so icons scale
instead of being clipped to their top-left corner.

`ImageDecode.cpp` implements `jui::decodeImage` for full-size viewers: the
first frame through any installed WIC codec with EXIF orientation, or an
`.svg` file (4 MiB, style sheet applied) drawn by Direct2D on a WARP device
at its intrinsic size. Pixels fit 4 Mi pixels and 8192 per edge, decoding
stays on the calling thread and a cancellation flag is checked between steps.

`Time.cpp` converts UTC milliseconds and Windows calendar fields and formats
short local dates and times. `Library.cpp` loads a DLL by UTF-8 path and
looks up exported symbols. `FileLock.cpp` uses a Win32 byte-range lock to
coordinate writers. `FileAccess.cpp` reads a filename extension's MIME
type from the Windows registry. `Text.cpp` checks ASCII identifiers.
[Windows file locks](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-lockfileex)

Dispatch delivers one-shot thread-pool waits through the owner thread. Each wait supplies its own completion node. System media queries read Windows input capabilities and accessibility preferences.
