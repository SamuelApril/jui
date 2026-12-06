# Win32 verification

The Windows forms fixture checks short and long CSS hex colors, alpha
ordering, and that invalid input preserves the caller's value.

`jui_win32_process` runs the fixture executable as a child to check Windows
argument quoting, environment overrides, concurrent binary input and output,
stdout and stderr limits, timeout, and asynchronous cancellation on the
dispatch owner thread. The fixture also checks a native `cmd.exe` argument
tail, case-insensitive environment lookup, tail capture and cleanup before
UI delivery. It needs no graphics surface.
The same fixture checks the Local AppData known folder, quoted PATH entries,
case-insensitive suffix matching and absolute executable paths.

The test opens a child HWND through the public embedding entry point on an
interactive desktop. It checks the hardware device, composed pixels, mouse
capture, keyboard activation, calculator arithmetic, resize and a synthetic
150% DPI transition. It reports process memory and synchronous event
dispatch for 200 calculator actions. Pass a BMP
output path to the executable to record the composed calculator.
The fixture also checks layout scopes, hex parsing, and the presented
window, value, button and text colors from a second view.

`PainterScene.c` records through the public C API. `Painter.cpp` verifies stored
pixels and resource contracts on hardware and WARP. These cover programmed shapes,
composition and upload reuse; they do not claim typography or latency acceptance.

`Shell.cpp` tests the native outer-window API, hardware presentation,
thread ownership, accessible caption actions, modal blocking and close vetoes.
Run `jui_win32_shell` on the signed-in interactive desktop. The application-level
bridge is covered by `JuicerStartupTests --window-shell` in `tests/desktop`.
The shell fixture also covers pinned and hidden panes, divider capture at
125% scale, cancel, release, double-click and direct resize. It checks the shell
client width and native edge hit test against the shared resize frame size.

`Styles.cpp`/`StylesView.c` test the JSS parser/cascade, public C linkage, token
cycles, budgets, malformed input, precedence and 3-of-500 selective restyles.
`StyleWindows.cpp` extends the hardware fixture with actual file changes,
rename/delete/recovery, presented state colors, layout, manual publication and
typing/focus/caret preservation. `Capture.h` shares the composed-pixel helper.
Measurements and exclusions live in `docs/jui/stylesheets-validation.md`.

`FormWindows.cpp` extends the hardware fixture with choice commit/cancel/tab
and prefix selection, disabled inputs/actions, event tags, JSS choice states,
MSAA, actual Windows folder acceptance/cancellation and lifecycle close veto.
The compact tab fixture checks glyph descriptions in MSAA, middle-click
close and drag reorder through Windows pointer messages. The tree fixture
checks type-ahead, accessible row state and an inside-only drop.
Run `jui_win32_forms` to exercise those contracts, including protected input,
independently of the calculator's screen-pixel and timing checks.
It also tests the standalone command menu's MSAA state, keyboard submenus,
Escape dismissal and exactly-once deferred completion.
The split-button check verifies adjacent bounds, the menu part's accessible
name, independent activation and disabled parts.
Checked and unchecked menu rows expose their state, and activating a checked
row delivers its action after the menu closes.
The shared prompt checks cover typed text entry, native owner modality and
focus restoration, queued completion and synchronous cancellation.
The forms fixture also reopens the settings file after background writes and
overlapping flushes to check that the newest revision reached disk.
It checks worker admission, pending-job priority, idle wait and callback
delivery on the thread that owns the JUI dispatcher.

The calculator and stylesheet hover pixel checks send a normalized pointer
event so they can run with the physical cursor outside. The click and keyboard
checks still exercise the window messages. Windows can immediately post leave
for synthetic mouse moves when the physical pointer is outside.
[Windows mouse tracking](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-trackmouseevent)

`ListWindows.cpp` adds 100,000 generated virtual rows with three retained nodes,
bounded viewport reads across 220 scroll jumps, offscreen MSAA selection/actions,
keyboard toggle/copy, horizontal wheel movement, selection pixels, provider
detachment and nested modal-owner restoration to that hardware fixture.

`jui_win32_forms` starts with the standalone data service checks in
`FormWindows.cpp`. They exercise identifier rules, ISO timestamp parsing
and formatting, URL assembly and resolution, DLL symbols, lock contention
and extension-based content types before the window tests run.

The stylesheet suite covers focus-visible separately from pointer focus.

Painter tests sample the shadow beyond the caster and check its transparent centre. The Win32 form fixture clips the native window to its active field and confirms that focus and text input survive.
