# Current JUI syntax

This reference covers windows, controls, and the original layout calls.
Use the [syntax guide](syntax.md) for `jui_container` and JSS layout in new
screens.

The calculator uses ordinary C with one include, `<jui.h>`. This complete
example opens a resizable window with a heading, a line of text, and one button.

```c
#include <jui.h>

static int saved;

static void save(void)
{
    saved = 1;
}

static void screen(void)
{
    jui_window_size(320, 170);
    jui_title("My settings");
    jui_text(saved ? "Saved" : "Ready");
    jui_button("Save", save);
    jui_background("#245a4a");
    jui_text_color("#fff");
}

int main(void)
{
    return jui_run("Settings", screen);
}
```

`jui_run("Settings", screen)` opens the window, puts “Settings” in the
Windows title bar and calls `screen` to read the contents. JUI stacks the
contents from top to bottom. The second argument to `jui_button` is the
function JUI calls when you click the button or activate it with the
keyboard. After `save()` returns, JUI reads `screen` again and the text
changes to “Saved”. Keep state changes in click handlers or application
code. JUI may read a screen many times.

## Window and controls

When hosting content in a borrowed HWND, use
`jui_win32_fill_background(hwnd, hdc, rgba)` with the device context from
`WM_ERASEBKGND` to fill the client before its first frame. The call respects
the DC clip and restores its brush color. Return a handled result when the
fill succeeds. [Windows background erase message](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-erasebkgnd).

| Call | What it does |
| --- | --- |
| `jui_window_size(320, 170)` | Sets the opening client size in logical pixels. Omit it and JUI fits the window to its contents. Resizing afterward is up to the user. |
| `jui_title("My settings")` | Draws a large heading inside the window. The name passed to `jui_run` goes in the title bar. |
| `jui_text("Ready")` | Shows an ordinary line of text. |
| `jui_code(line)` | Shows one line of read-only monospace text, such as a source excerpt. It does not wrap; the parent clips a long line. |
| `jui_icon(svg, bytes, flags)` | Draws one-color SVG markup (up to `JUI_LIST_ICON_MAX_BYTES`) on the preceding button before its label, in the label's color. `JUI_ICON_ONLY` draws a square icon button; the label stays its accessible name, so add `jui_tooltip`. |
| `jui_tooltip("Full path")` | Describes the preceding item in a native hover tooltip and as its MSAA description. Changing only the tooltip does not relayout or repaint. Pass `NULL` or `""` for none. |
| `jui_value("42")` | Shows a read-only display panel with larger, right-aligned text, as in the calculator. It fills the available width by default. |
| `jui_button("Save", save)` | Shows a button. Mouse release on the pressed button or keyboard activation calls `save()`. Pass `NULL` for a disabled button. |
| `jui_checkbox("Show line numbers", &line_numbers)` | Shows a checkbox and updates your `bool` when activated. |
| `jui_input("Search", query, sizeof(query))` | Edits a single-line UTF-8 buffer with up to 64 KiB of text. The buffer capacity includes the terminator. |
| `jui_text_area("Sources", text, sizeof(text))` | Edits a multi-line UTF-8 buffer (up to 64 KiB) whose lines end with `\n`. Enter inserts a line break, Up/Down move between lines, Home/End stay on the line (Ctrl for the whole text), paste keeps line breaks, and the caret or wheel scrolls it. It opens about five lines tall, shares the input's caret, selection, IME, clipboard and editable-text accessibility role, and is styled by the `text_area` element selector. |
| `jui_on_submit(search)` | Runs the preceding field's action when Enter is pressed outside IME composition. The callback can read its buffer through `jui_state()`. |
| `jui_width(160)` | Sets the preferred width of the preceding item in logical pixels. The container can shrink it when space is limited. |

At 100% display scaling, one logical pixel is one physical pixel. Win32
supplies the scale when the window is drawn at a higher DPI.

```c
static bool line_numbers = true;

/* Inside your screen function */
jui_checkbox("Show line numbers", &line_numbers);
jui_on_change(update_editor);
```

Owned messages, confirmations, choices and one-line questions use
`jui::Prompt`. `jui::Prompt::run(owner, options)` is modal and returns the
result, or `std::nullopt` when the user cancels; `jui::Prompt::open` is the
asynchronous form that finishes through a callback on a dispatch queue. The
builders `jui::PromptOptions::notice(title, message)`,
`confirm(title, message, accept, destructive)`,
`choose(title, label, choices, accept, selected)` and
`ask(title, label, initial, accept)` fill the common forms; the result's
`choice` or `text` carries the answer. `jui::chooseFile(owner, mode, title,
initial, filters)` opens the system open, save or folder chooser and returns
the UTF-8 path with `/` separators, or `std::nullopt` on cancel. The owner
is a native window on the calling thread.

```cpp
if (jui::Prompt::run(owner, jui::PromptOptions::confirm("Remove", "Remove the folder?", "Remove", true)))
    remove();
if (const auto folder = jui::chooseFile(owner, JUI_FILE_FOLDER, "Open project"))
    open(*folder);
```

`jui_on_change` is optional. It calls your function after updating the bound
value. The variable must stay alive while its control is displayed. C and
C++ use the same calls. A text field works the same way with a writable
buffer. In C++ the value can be a class member, as it is in
the [standalone Preferences example](<../examples/preferences/main.cpp>).

A modeless window can receive `JUI_WINDOW_RESIZED` via
`jui_win32_window_events` after nonempty client layout and DPI changes.
Read its client extent and DPI with `jui_win32_client_extent`. Post a
command to redeclare content after crossing a layout breakpoint.
Use `jui_win32_focus_id` after a refresh to focus an interactive control
declared with `jui_id`.

## Redirected processes

`jui::ProcessOptions` takes an absolute executable path, arguments, an
optional cwd, environment overrides and binary stdin. Arguments follow the
Windows CRT quoting rules. Environment overrides preserve unspecified inherited
variables. A value of `std::nullopt` removes the corresponding variable.

`jui::Process::run` blocks for worker-thread and console callers. Use
`jui::Process::start(options, dispatch, completion)` from a UI thread. Keep the
returned handle alive to receive completion. `cancel()` requests cancellation,
and destroying the handle cancels silently. The result includes separately
bounded stdout and stderr. The runner can stop the child at the stdout limit
or keep draining while returning a truncated prefix. Enable `observe_error`
when a caller needs stderr during execution. The runner closes stdin at EOF
and closes the job on exit to release descendants.

`ProcessEnvironment::current()` snapshots inherited variables. Its `value()`
lookup is case-insensitive and the returned view borrows the snapshot.
Use `native_arguments` for a program with its own parser, such as Windows
`cmd.exe`. Choose either ordinary arguments or a native argument tail.
`process_memory_limit` optionally caps private commit per process in the job.
`capture_tail` retains the last bytes when a diagnostic exceeds its limit.
`waitForExit` waits for cleanup without dispatching UI callbacks, for example
when an owner must release a tool archive during shutdown.

## Containers

The function you pass to a container lists its children. They stay inside
that container until the function returns. Containers can nest.

| Call | What it does |
| --- | --- |
| `jui_section("Keypad", keypad)` | Draws the heading “Keypad” followed by the items declared in `keypad`, stacked vertically. Use an empty title for a group without a heading. |
| `jui_row(toolbar)` | Places the items declared in `toolbar` side by side. It keeps them on one row and shrinks their widths if needed. |
| `jui_column(fields)` | Stacks the items declared in `fields` vertically. |
| `jui_scroll(options)` | Places the items declared in `options` in a vertical viewport. Wheel, scrollbar and keyboard focus can bring items into view. |
| `jui_fill()` | Gives the preceding item its share of available space in its row or column. |
| `jui_align_right()` | Places the contents of the preceding row against its right edge. |
| `jui_grid(4, keys)` | Creates four equal-width columns. Items fill the row in order and continue on the next row when space runs out. |
| `jui_span(2)` | Gives the preceding item two adjacent grid columns. The item starts on the next row if there are too few cells left. This applies to items declared directly inside a grid. |
| `jui_gap(6)` | Sets the space between children inside the preceding row, grid or section. The default gap is 8 logical pixels. |

To add a keypad to the example, define `keys` and `keypad` before
`screen()`, then call `jui_section("Keypad", keypad)` from that screen.
Each example key uses the existing `save` function.

```c
static void keys(void)
{
    jui_button("7", save);
    jui_button("8", save);
    jui_button("9", save);
    jui_button("÷", save);

    jui_button("0", save);
    jui_span(2);
    jui_button(".", save);
    jui_button("=", save);
}

static void keypad(void)
{
    jui_grid(4, keys);
    jui_gap(6);
}
```

```text
Keypad
[ 7 ][ 8 ][ 9 ][ ÷ ]
[     0   ][ . ][ = ]
```

`jui_span(2)` runs inside `keys` so it applies to the `0` button.
`jui_gap(6)` runs after `jui_grid` returns so it applies to the grid.
[Calculator source](<../examples/calculator/Calculator.c>).

### Weighted splits

Use `jui_split_container(classes, row, items, count, gap)` and `jui_end()`
for a row or column whose regions share the available space by weight.
Declare a child for each `JuiSplitItem` and a `jui_split_divider(label)`
between each pair. Nested split containers can use their own arrays. Keep
the array alive for the current declaration. The framework writes offsets
and extents in DIPs and updates the preferred weights when an adjacent
divider moves. Escape restores the original weights for the drag.
`jui_on_change` reports a pointer commit or keyboard resize.

### Dividers and child-window slots

`jui_divider(label, &divider, reset)` puts a resizable bar between two
siblings of a row (vertical bar) or column (horizontal bar). It owns the
main-axis size of one neighbor: the item before it, or the item after it
with `JUI_DIVIDER_AFTER`. The size lives in the app's `float` that
`JuiDivider::extent` points to. Layout reads it every time, clamps it to
`minimum`/`maximum` and to the space the other siblings leave after
`reserve`, without rewriting the stored value, so the preference survives a
small window. Dragging or the arrow keys (Ctrl for 1 DIP steps, Home/End for
the limits) write the value and lay out the existing tree again. The screen
function is not called during a drag. Escape restores the value at the
press. `jui_on_change` runs when a drag ends and after each key resize, which
is where an app saves the value. `JUI_DIVIDER_COLLAPSIBLE` lets the
neighbor close: a stored 0 lays out as 0 despite `minimum`, and a drag below
`minimum` snaps to it within half of it and to 0 past that, so a pane that
cannot draw narrower never shows as an empty strip. A double click, Enter or Space runs
`reset`. The divider is a tab stop with the MSAA grip role and its label as
name. Style it with the `divider` selector: `width` is its thickness (6 by
default) and `background` with `:hover`/`:pressed`/`:focus` replaces the
built-in hairline.

`jui_slot(child, place)` reserves an area for a native child window. After
every layout JUI shows `child` (a direct child HWND of the view, same
thread) at the slot's clipped rectangle and hides it when the slot is no
longer declared or its area is empty. A `place` callback instead receives
the physical client rectangle and a visibility flag, with the slot's
`jui_tag`, for a window the app positions itself. Only changed rectangles
are delivered, plus every slot again when the view itself is shown after being hidden. Give the slot `jui_fill`, `jui_width` or a divider.
`jui_slot_extent(extent, minimum, reserve)` sizes a slot along its parent
row or column without adding a divider. The extent also contributes to the
screen's preferred size. Use it when another control owns resizing, or when
a region needs a fixed extent. Use `jui_container_extent` after `jui_end`
to size a container that groups several controls or slots. The `slot` JSS selector
styles the area behind the child.

```c
static float explorerWidth = 240;
static HWND editorWindow; /* created as a child of the view's HWND */

static void workspace(void)
{
    jui_row(regions);
    jui_fill();
}

static void regions(void)
{
    jui_column(explorer);
    const JuiDivider split = {sizeof(split), JUI_ABI_VERSION, &explorerWidth, 152, 380, 180, 0};
    jui_divider("Resize Explorer", &split, resetExplorer);
    jui_on_change(saveLayout);
    jui_slot(editorWindow, NULL);
    jui_fill();
}
```

`jui_win32_lower(window)` puts a mounted view behind its sibling windows
without moving, sizing or activating it, for a host whose other child
windows must stay on top. For overlapping child windows a host positions
itself (cards over a canvas), `jui_win32_move_page(parent, child, x, y,
width, height)` places a direct child at a signed physical position that may
extend past the parent's edges, and `jui_win32_raise_page(parent, child)`
stacks it above its siblings without activating it.

Use `jui_win32_place_view` to place and show a mounted child in a physical
rectangle or hide it while retaining its last position. A retained window can
route boundary Tab through `jui_win32_traversal`. The native focus helpers
return the focused HWND and check whether it belongs to a host.

Modeless windows can update their UTF-8 titles and use
`jui_win32_window_placement` and `jui_win32_restore_placement` to store and
restore normal outer bounds and maximized state.

Tests: `checkDividerSlots` in `tests/FormWindows.cpp` (drag, maximum, keys,
Escape, reset, child placement, callback hide).

## Colors

Put `jui_background("#245a4a")` below a button, value display or group to set
its fill. Put `jui_text_color("#fff")` below a label, title, button or value
display to set its letters. On a section, `jui_text_color` sets the heading
only. A background on ordinary text fills its own box. A background on a
row, grid or section draws behind its contents. Children keep their own
colors. These settings apply to the preceding item in the current
function and can be used together.

For shared defaults across a window, define a C palette and call
`jui_theme(&colors)` in `screen`. Here is a C99 initializer.

```c
static const JuiTheme colors = {
    .window_background = "#111827",
    .button_background = "#29465b",
    .value_background = "#182435",
    .text_color = "#eef4ff"
};
```

Omitted fields use JUI's defaults. Set one item with `jui_background` or
`jui_text_color` to override its theme. Colors accept the familiar CSS
forms `#fff`, `#fff8`, `#ffffff` and `#ffffff80`. When the color includes
alpha, it is the last digit or pair of digits. The window background is
opaque. JUI reports an invalid view for invalid color strings.
[CSS hex color notation](https://www.w3.org/TR/css-color-4/#hex-notation).

## Styling with JSS

Keep structure in C/C++ and every visual decision in a `.jss` sheet. Name items
with `jui_class("card")` or `jui_id("save")` after them, then style them with
CSS-familiar properties:

```css
:root { --edge: #ffffff2e; }
.stage { layout: stack; align-items: center; background: linear-gradient(135deg, #3a1c71, #0f6e8c); }
.card  { radius: 22dp; padding: 18dp 20dp; border: 1dp var(--edge);
         shadow: 0 12dp 32dp #0000007a; backdrop: glass(26dp); background: #ffffff14; }
.badge { radius: 9dp; padding: 2dp 8dp; font-size: 12dp; font-weight: semibold; }
```

Load a sheet with `jui_stylesheet(path)` (watched, live reload) or publish a
parsed one with `jui_win32_set_stylesheet`. Its `:root` palette roles
(`--window`, `--text`, `--accent` and others) theme JUI's own controls, so
`jui_theme` is only for programs without a sheet. Explicit calls such as
`jui_background` still win over the sheet. Code that paints its own pixels
reads the same sheet's tokens after `jui_theme_set(sheet)`:
`static const jui::drawing::Theme paper{"viewer-paper"};`.
Add `transition: 160ms ease-out;` to animate state changes, and
`window { backdrop: mica; }` with a translucent `--window` for the Windows 11
material behind the whole window.
See the [JSS contract](stylesheets.md) for every property and its limits.

## API and learning resources

Use `<jui.h>` as the single include in C and C++ application files and link
`JUI::NativeUI`. This header declares JGE, the painter and native hosting
adapters. The screen syntax above remains
the application interface; native ownership descriptors are for integration code
such as the [desktop shell bridge](desktop-shell.md).

- [Public header](<../include/jui.h>) documents each function where you call it.
- [Build a C application](<../README.md>) shows the build and install commands.
- [JSS reload](stylesheets.md) covers future C/C++ source mapping and editing; [JSS](stylesheets.md) implements live stylesheet data separately.

## Choices and control state

`jui_input_secret` uses the same UTF-8 editing callbacks as `jui_input`.
It paints a mask for each Unicode scalar. Accessibility exposes the
protected state and denies value reads. Copy and cut leave the caller's text
and clipboard alone. The caller owns and clears the buffer. [Windows edit control accessibility](https://learn.microsoft.com/windows/win32/winauto/edit-control)

Use `jui_choice("Template", labels, count, &selected)` for a bounded native
dropdown and `jui_on_change` for its callback. `selected` may be
`JUI_NO_SELECTION` when the current value matches no option. The control then
shows its label as a placeholder, and either arrow key starts at the first
option. Any other out-of-range index invalidates the view. `jui_enabled(false)` disables the
preceding control without replacing its bound data. `jui_tag(value)` makes that
value available as `jui_event_tag()` inside the callback. [Keyboard, lifetime
and folder-picker contracts](native-forms.md).

## Large lists

`jui_tree(label, &model, &selected, &scroll)` declares a virtual outline.
The model borrows visible rows in depth-first order and supplies a visible
parent index, depth, and branch, expanded and disabled flags. The app rebuilds
the visible order on expansion and increments the model revision. JUI reads
the viewport and rows requested by accessibility. It uses the same budgets
as `jui_list` and one Tab stop. Right opens a collapsed branch or selects its
first child. Left collapses an expanded branch or selects its parent. Enter
activates a leaf or toggles disclosure. Style the outline with the `tree`
element selector and the existing JSS classes.

Use `jui_list("Rows", &model, &selected, &scroll)` for a fixed-height virtual list.
`JuiListModel` supplies the row count, revision, owner-thread read/action callbacks
and optional horizontal extent. Each read borrows one UTF-8 label; only visible
rows are rendered. The caller owns the model state and selection/scroll storage.
Use `JUI_NO_SELECTION` for no selection and increment the model revision when
rows change. Optional row flags expose checkable, checked and disabled states.
Set `JuiListRow::icon` and `icon_bytes` to borrow SVG markup within
`JUI_LIST_ICON_MAX_BYTES`. JUI draws it before the label and caches its
coverage mask at the rendered size. A nonzero `icon_rgba` sets the tint.
Zero uses the SVG's average painted color, suited to single-color icons.
Decorative icons leave the accessible row name unchanged.
[Limits, keyboard actions, accessibility and native modality](juicer/ignore-review.md).

### Menu lists

Set `JUI_LIST_MENU` in `JuiListModel::flags` to present a list as a menu or
dropdown: the highlighted row follows the pointer and is an inset rounded
pill, checked rows (`JUI_ROW_CHECKED`) show a check mark and checkable rows
keep a check column, the list draws no field box or focus ring, and 4 DIPs
of space sit above the first and below the last row. `JuiListRow::detail`
adds right-aligned muted text such as a shortcut; `JUI_ROW_DIVIDER` draws a
separator above a row. `jui::CommandMenu` (items take `shortcut` and
`separator`) and `jui_choice` popups use it. Popups have Windows 11 small
rounded corners, a theme-colored border and the system drop shadow.

## Tabs

Declare `jui_tabs("Views", items, count, &selected, &options)` or use the
`jui::tabs` facade. Each `JuiTabItem` has a UTF-8 label and flags for disabled
or closable tabs. The declaration copies the labels and retains the selected
index binding. Use `JUI_NO_SELECTION` for an unset selection and
`jui_on_change` to handle a new selection. A close callback receives an index
and the caller publishes the resulting tab list. The strip stores up to 256
items within the existing view label budget.

Left and Right wrap across enabled tabs. Home and End choose the first or
last enabled tab. Delete requests closing the active closable tab. When
`JUI_TABS_OVERFLOW` is enabled and tabs do not fit, the menu keeps every
enabled tab reachable. Open it with F4, Alt+Down, or its button. MSAA exposes
the tab list, tabs, active selection, close buttons and overflow action.
Use the `tabs` JSS selector. Mount and show the selected page separately using
JUI page placement when the strip controls a stack.

The framework draws the strip as one control and retains geometry only for
its tab records. Keyboard behavior follows the automatic-selection tab
pattern. The tab strip owns selection and the host places the page.
[W3C tab keyboard pattern](https://www.w3.org/WAI/ARIA/apg/patterns/tabs/).

## Command menus

Use `jui_split_button(label, primary, menu_name, menu)` to offer a default
action and an adjacent menu trigger. Supply the menu's accessible name and
open the command menu from the secondary callback. Passing a null callback
disables its corresponding part.

Use `jui::CommandMenu` from `<jui.h>` when an owned popup needs command
callbacks, disabled rows, or submenus. Supply item labels and actions, the
anchor window, and a dispatcher that queues work on its UI thread. Keep the
returned handle alive while the popup is displayed. JUI uses its virtual list,
exposes rows through MSAA, and reuses the popup window for submenus. Right
opens a submenu, Left returns to the parent, and Escape dismisses the popup.
The selected action runs through the dispatcher after dismissal.
Automation clients and tests can read the current level with `count()` and
`item(row)` and activate a row with `choose(row)`, exactly as a click would.

`open` accepts the anchor's client coordinates in DIPs. `openAtScreen` accepts
physical screen coordinates from a native input path. JUI positions the popup
within the monitor work area and uses the active application theme.
[Win32 shortcut-menu ownership and placement](https://learn.microsoft.com/en-us/windows/win32/menurc/using-menus).

## Tables

Declare `jui_table("Results", &model, &selected, &scroll)` for fixed-height
rows with column headers. `JuiTableModel` supplies column descriptors,
a model revision, a cell reader and optional row and sort actions. Headers
are copied. Keep state, selection, scroll offsets and resizable width bindings
alive while the table is displayed. Increment the revision when cell values
change. Use `JUI_NO_SELECTION` for an unset selection, sort column or stretch
column.

JUI reads visible cells on demand and keeps one retained control node. Cell
readers return counted UTF-8 of up to 4,095 bytes. Use up to 64 columns and
logical widths of 24 to 8,192, with a total base width of up to 65,536. The
shared list and table budget is 16,777,216 virtual accessibility items per
view, including table headers, rows and cells. A model may publish zero rows.

A click selects a row. Double-click, Enter or Space activates it. Arrow keys,
Page Up, Page Down, Home and End move the selection. Enable horizontal
scrolling with a live offset and use Shift-wheel or the scrollbar. Clicking
a header requests sorting from the model. A divider between two resizable
columns changes their bound widths together. Use the `table` JSS element to
style the control. Windows exposes table, header, row and cell roles through
MSAA, including offscreen items on request.

The control follows the owner-data pattern used by Windows report lists and
GTK column views. Both retrieve visible data from an application-owned model.
GTK also separates header sort requests from application sorting.
[Windows virtual list views](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-controls-overview) ·
[GTK column views](https://docs.gtk.org/gtk4/class.ColumnView.html).

## Expandable rows in a C++ canvas

Use `jui::drawing::Tree` from `<jui.h>` for fixed-height expandable rows in a
custom canvas. Supply the projected row count to `tree.layout(bounds, count)`
and a `TreeModel` to `tree.draw(paint, model, hover, caret, drop, focused)`.
The model reads a row's borrowed label, level, expansion and selection state.
Handle the navigation intent from `tree.key(key, caret)` in the caller's
model and pass pointer input to `tree.scroll(event, at)`. Use `tree.hit(at)`
for row selection, `tree.reveal(row)` to bring the caret into view and
`tree.invalidate()` after replacing rows. Branch storage and loading belong
to the caller. This helper draws through the canvas painter. JSS styles the
scoped form containers and controls documented above.

## Settings and binary records

`jui_settings_open(path, &store)` opens a typed preference store backed by
one binary file; C++ uses `jui::Settings`. Keys are UTF-8 paths such as
`"layout/width"`. Read with `flag`, `number`, `text`, `bytes` or `list` and a
fallback; write with `setFlag`, `setNumber`, `setText`, `setBytes` or
`setList`; `remove` and `removeGroup` delete. Writes update memory at once
and reach disk on a background thread, coalesced and atomically replaced.
`flush()` writes synchronously and closing the store flushes. Calls are
thread-safe. Limits: 512-byte keys, 1 MiB values, 16 MiB files.

`jui::RecordWriter` and `jui::RecordReader` encode an application's own
state as little-endian records with a four-byte tag and version. Fields may
include fixed-width integers, binary64 doubles, flags and counted text. Readers
check every length against the input and a caller limit and latch failure,
so a corrupt file decodes to nothing rather than to partial data.

## Worker queues and dispatch

`jui::WorkQueue` runs one job at a time on a lazy Windows thread-pool lane.
Its capacity includes the running job. `submit` returns false if the queue
cannot accept the job. A preferred job can pass ordinary pending jobs.
The owner controls submission and can wait for jobs to finish before
destroying their shared state. Those jobs must be able to finish while the
owner waits. `clear` drops jobs that have yet to start; a running job
finishes. `outstanding` reports running plus queued jobs for diagnostics.
A lane constructed with `jui::WorkPriority::background` runs each job in
Windows background mode, which lowers its CPU, disk and memory priority
([thread background mode](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setthreadpriority)).
History and the undo archive use it.

Each lane is a private one-thread pool, so a former multi-thread
Use one worker lane per independent kind of work (for example
project commands and project discovery) rather than one shared lane. A
rejected `submit` must undo the caller's busy state and either report it or
leave the request for the next retry.

`jui::Timer` is the owner-thread timer. It wraps `jui_win32_after` on the
thread's shared dispatch window, so a caller needs no window of its own and
holds no OS timer while stopped. It is one-shot unless `setRepeating(true)`;
a repeating timer rearms before its callback runs, so the callback may stop
it or destroy its owner. `start(ms)` replaces a pending deadline. Windows
raises intervals below 10 ms to 10 ms
([SetTimer](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-settimer)).

`jui::Deferred` binds posted work to the lifetime of its owner. Its `post`
queues a task through `jui::post` and drops it if the Deferred, normally a
member of the object the task captures, is destroyed first. `sender()`
returns a copyable `Deferred::Sender` for worker jobs: capture it when the
job is submitted on the owner thread, and `post` the result from the worker.
The sender retries a full dispatch queue for up to two seconds while its
owner lives, so an owner waiting for its worker cannot deadlock.

Keep one surface's deferred actions and worker replies on its owner queue so publication order is preserved.

`jui::ElapsedTimer` is a monotonic stopwatch (`start`, `restart`,
`elapsed`, `nsecsElapsed`, `hasExpired`). `jui::ScopedValue` assigns a
value for one scope and restores it on exit, including by exception.
`jui::VersionNumber` parses dotted numeric versions, reports where parsing
stopped, orders them (a longer version follows its prefix; `normalized()`
drops trailing zeros) and tests segment prefixes with `startsWith`.

Use jui::text::joined to join a string vector while retaining empty fields.
Use jui::text::fromWide for UTF-16 text and jui::text::fromLocalBytes for
Windows code-page bytes. Both preserve path separators in environment data.
Use jui::filesystem::applicationDirectory to locate tools shipped beside the
running application.

`jui::Signal<Args...>` publishes typed notifications. `connect` returns a
`jui::Connection` that disconnects on destruction. `notify` visits a snapshot
of the connections, which allows a slot to disconnect during a notification.

```cpp
jui::Connection changed_ = HistoryCore::service()->changed.connect([this] { reload(); });
```

`jui::zlibCompress` and `jui::zlibDecompress` handle RFC 1950 streams.
The decoder checks format, checksums and the caller's output limit.
`jui::packBlock` and `jui::unpackBlock` add a 4-byte big-endian length
for record formats that store compressed blocks.

`jui::systemMessage` formats a Windows error code as UTF-8.
`jui::text` supplies UTF-8 comparison, case folding, splitting, trimming
and clipping helpers. `localInteger` and `dataSize` format display values.
`environmentVariable` reads a single setting and `ProcessEnvironment`
provides the environment block for child processes.

`jui::base64Encode` and `jui::base64Decode` implement RFC 4648 base64 for
formats that embed bytes as text, such as PowerShell `-EncodedCommand` and
older stored state. Decoding skips bytes outside the alphabet and stops at `=`.

`jui::uiDispatch` returns a shared message queue for the current UI thread.
Use `jui::post` for a deferred callback. A worker can use `jui::deliver` with
a cancellation flag to retry when the message queue is full. Keep a dispatch
reference until the worker finishes delivery.
[Windows worker callbacks](https://learn.microsoft.com/en-us/windows/win32/api/threadpoolapiset/nf-threadpoolapiset-submitthreadpoolwork).

### Native waits and system media

Create a one-shot `JuiHandleWait` using `jui_win32_wait_create` with a
dispatcher from the current thread. Arm it with `jui_win32_wait_arm` and a
borrowed Windows waitable handle. The Windows thread pool observes readiness
and JUI delivers the callback on the dispatcher's thread. Arm again for the
next notification. Cancel or destroy the wait on the dispatcher thread before
closing the handle, releasing the callback context or changing targets.
Cancellation also removes a callback that has been queued for delivery.
[Windows thread-pool waits](https://learn.microsoft.com/en-us/windows/win32/api/threadpoolapiset/nf-threadpoolapiset-setthreadpoolwait).

`jui_system_media()` reads the Windows app color preference, high contrast,
reduced motion, fine pointer availability and maximum simultaneous touch
contacts. `jui_system_reduced_motion()` reads just the animation setting.
Read again after a relevant system settings change. A device emulation view
can apply its own pointer and touch characteristics after reading the host
preferences.
[Windows accessibility parameters](https://learn.microsoft.com/en-us/windows/win32/winauto/accessibility-parameters).

### Canvas presenters and logical keys

A managed `JuiCanvasViewDesc` can supply `external_frame` instead of
`draw` when its renderer targets the canvas HWND directly. JUI coalesces
frame requests, sizes the native child and releases presentation resources
on hide or detach through the descriptor's release callback.
`system_changed` reports environment changes received by the view.

Bind a `JuiInputPort` with `JUI_PORT_LOGICAL_KEYS` to receive the printable
key from the current keyboard layout as a borrowed UTF-8 span.
The keyboard's normal text and IME events remain available, including
composition updates when Windows owns the preedit UI.
Additional cursor roles cover wait, progress, help, hidden, resizing and
dragging states. Use `JuiScrollBar` to share drag, paging and thumb geometry
between input and drawing.
[Windows keyboard translation](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-tounicodeex).

## Paths and file access

`jui::filesystem` works on UTF-8 paths and returns `/` separators. Path
text (`cleanPath`, `joinPath`, `absolutePath`, `relativePath`,
`isAbsolutePath`, `samePath`, `fileName`, `suffix`, `completeSuffix`,
`baseName`, `completeBaseName`, `nativePath`) follows Windows roots and
case-insensitive comparison. `widePath` and `utf8Path` convert at Win32
calls. File access covers `status` (exists, file, directory, link, bytes,
modified and created times in UTC milliseconds), `canonicalPath`,
`createDirectory`, `createDirectories`,
`removeFile`, `removeTree` (links inside are removed, never followed),
`renamePath` and `copyFile` (neither replaces an existing destination) and
`readFile` with a byte limit. Status and canonical paths accept long Windows
paths. These replace `QDir`, `QFileInfo` and `QFile`. `availableSpace(path)`
returns the bytes this user may still write on the volume holding an existing
path (quota-aware), replacing `QStorageInfo::bytesAvailable`.
`matchName(pattern, name)` replaces `QDir::match`: `*` and `?` stay within one
path part, `[...]` sets and ranges are supported and ASCII letters compare
without case. `jui::filesystem::TemporaryDirectory` creates a temporary folder:
a new folder under the user's temp directory, removed with its contents when
the object is destroyed. `jui::filesystem::File` replaces `QFile` for
streamed access: read (shared) or create-new, `read`, `readExact`, `readAll`
with a limit, `write`, `rewind`, `flush` to the device and `size`.
`isWithin(base, path)` tests containment and `systemPath(path)` returns the
`\\?\` wide path that Win32 file calls take. `fileUrl(path)` and `localFile(url)` replace
`QUrl::fromLocalFile(path).toString()` and `QUrl::toLocalFile`; they produce
and accept the same `file:///C:/...` and `file://host/share` forms, escaping
only `%`, `#` and `?`.

## Text, dates, URLs and system services

- Use `jui::text::isIdentifier` to require an ASCII letter or underscore at
  the start and only ASCII letters, digits or underscores afterward.
  Use `jui::text::isUtf8` to check the encoding of UTF-8 bytes before
  accepting external text.
- Use `jui::Time::now()` for a UTC instant in milliseconds since 1970.
  `calendar` and `fromCalendar` convert between instants and UTC or local
  calendar fields. `parseIso8601` accepts a timestamp with seconds and a UTC
  marker or numeric offset. `iso8601` can include milliseconds.
  `localText()` uses the Windows short date and time formats. `localDate`
  and `localClock` also accept custom Windows format strings.
  [Windows date formatting](https://learn.microsoft.com/en-us/windows/win32/api/datetimeapi/nf-datetimeapi-getdateformatex)
- Use `jui::Url::parse` for a URL or relative reference and `build` for a
  scheme, host, optional port and decoded path. The getters expose the
  components and `encoded()` returns a serialized URL. `resolved` combines
  a base URL and relative reference. `percentEncode` escapes one component
  and `percentDecode` decodes well-formed escapes.
  [URI syntax and resolution](https://datatracker.ietf.org/doc/html/rfc3986)
- Use `jui::Library::open` with a UTF-8 DLL path. `symbol` returns an
  address that stays valid while the library is open. Pass `error()` to
  `jui::systemMessage` for Windows error text.
- Use `jui::filesystem::FileLock` with a path shared by cooperating writers.
  `tryLock()` attempts the lock immediately and accepts an optional wait
  in milliseconds. Destruction or `unlock()` releases it. The lock file
  can stay on disk.
- `jui::filesystem::mimeType` uses the extension's registered Windows
  content type. Unregistered extensions return `application/octet-stream`.

## Directory pages and atomic files

`jui::filesystem::userFolder` returns the Windows Documents or Local AppData
path as wide text. Callers choose application subfolders and create directories
when needed. `findExecutable` checks an absolute file directly or walks
`PATH` in order, using `PATHEXT` for bare names. Empty path entries are
skipped. The result preserves the invocation path when the file is a link.
[Windows known folders](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetknownfolderpath).

Use `jui::filesystem::listDirectory` on a worker. Paths and lookup names are
UTF-8. An empty root lists drives. The caller supplies the page offset and
limit. A zero limit counts entries without retaining rows. A lookup name
selects the page with the requested child and reports it through `found`.
The returned items belong to the page. Sorting applies within each page,
with directories first. Enumeration can observe live filesystem changes.
[Windows directory enumeration](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstfileexw).

`jui::filesystem::writeFileAtomic` writes counted bytes to a wide Windows
path. Use `AtomicFile::open` and `append` to stream a large file. A caller
can flush, rewind and read the stage before committing. Commit can replace
or create the destination, require an existing file, or publish only to
an unused name. Open can create missing parent directories on request.
Destruction discards an unpublished stage.
[Windows file replacement](https://learn.microsoft.com/en-us/windows/win32/fileio/moving-and-replacing-files).

## JSON for file formats and protocols

Use the JSON reader and writer in `<jui.h>` to exchange UTF-8 data with file
formats and protocols. The reader validates the entire input and exposes
borrowed spans without a document tree. It defaults to 8 MiB and 64 levels
of nesting. Supply tighter byte and depth limits where the format defines
them. Keep the source buffer unchanged while using a value or iterator.

In C, call `jui_json_read` with the input and a `JuiJsonLimits` value. Use
`jui_json_iterate` and `jui_json_next` for arrays or objects, and
`jui_json_find` for named members. C strings are counted UTF-8. Call
`jui_json_string` with a null destination to get the decoded size, then
provide a buffer of that size. Numbers have checked signed, unsigned and
floating-point accessors. Failed conversions leave their destination intact.

```cpp
struct Release {
    std::string name;
    int64_t id = 0;
};

bool readRelease(std::string_view input, Release &output) {
    const jui::JsonReader document(input, {64 * 1024, 12, 0});
    if (!document || document.root().kind() != JUI_JSON_OBJECT) return false;

    Release release;
    if (!document.root().get("name").readString(release.name, 256) ||
        !document.root().get("id").readInteger(release.id)) return false;
    output = std::move(release);
    return true;
}

bool writeRelease(const Release &release, std::string &output) {
    jui::JsonWriter json(64 * 1024, 12);
    json.beginObject();
    json.key("name");
    json.string(release.name);
    json.key("id");
    json.integer(release.id);
    json.end();
    return json.finish(output);
}
```

The strict reader follows RFC 8259 and accepts a leading UTF-8 BOM. Invalid
UTF-8 and unpaired surrogate escapes fail. Case-sensitive lookup compares
decoded keys and takes the last occurrence of a duplicate. Iteration gives
all members in input order. A caller for a commented JSON format can opt
into comments or trailing commas through the reader's flags. Use a single
iteration for large objects whose fields you all need.

The C writer sends counted chunks to a synchronous sink. The C++ writer owns
the output until `finish` succeeds. Both enforce the configured byte and
depth limits, escape control characters, and reject nonfinite numbers. A C
sink can see partial bytes after an error. Buffer chunks until successful
finish before publishing output. Application settings use binary records.

The implementation was reviewed against the
[JSON standard](https://www.rfc-editor.org/rfc/rfc8259.html),
[simdjson's borrowed value lifetime](https://simdjson.github.io/simdjson/md_doc_2ondemand__design.html)
and [RapidJSON's writer contract](https://rapidjson.org/md_doc_sax.html).

## Curves, polylines and triangles

`jui::drawing::Curve` is a chain of cubic Bezier segments (`moveTo`,
`cubicTo`, `lineTo`) in the caller's units. It flattens once into a cached
polyline that `length()`, `pointAtLength`, `pointAt(fraction of length)`,
`distance(point)` (for stroke hit tests), `bounds()` and drawing share; it
supplies path geometry for connectors and ropes.
`Paint::stroke(curve, color, width, dash)` and
`Paint::polyline(points, count, color, width, dash)` draw it: segments meet
without overlapping so translucent strokes keep an even tone, and a positive
`dash` draws marks and gaps of that length along the whole path.
`Paint::triangle(a, b, c, color)` fills an antialiased triangle (painter kind
`JUI_PAINT_TRIANGLE`: the unit triangle mapped by the quad's transform), for
arrowheads and markers. `FloatPoint` scales, divides and negates;
`FloatBox` has `intersects`, `united`, `normalized`, `moved`,
`translated(point)` and `FloatBox::spanning(a, b)`.

`Paint::zoom(origin, factor)` maps the calls after it from coordinates `u`
to the current logical ones as `(u - origin) * factor`, as a camera does:
positions, widths, radii, dashes and text glyphs all scale. `save()` keeps
and `restore()` returns the clip and this mapping, so a world pass is
`paint.save(); paint.zoom(camera.screenToWorld({0, 0}, viewport),
camera.scale()); ...; paint.restore();`. Zooms compose; a view that wants
text at a different scale from its geometry zooms again around the text.
Visual Code's renderer records its whole graph this way.

## Vector icons

`jui::drawing::Icon icon(svgMarkup)` draws an SVG in a custom canvas with
`icon.draw(paint, box, tint)`. It rasterizes once per physical size and tint
and reuses the uploaded bitmap; call `icon.release()` from the view's
`releaseDrawingResources()`. A tint with nonzero alpha recolors a monochrome
icon; a transparent tint keeps the SVG's colors. C callers use
`jui_svg_rasterize(svg, bytes, width, height, tint_rgba, bgra, capacity)` and
upload the pixels with `jui_painter_upload_bitmap`. Markup is limited to
1 MiB and output to 1024 x 1024 pixels. A `<style>` sheet's class and type
rules are applied (Direct2D alone ignores them).

## Shader regions

A view that needs its own GPU shading (color fields, canvas effects,
previews) draws a shader region instead of building a separate GPU path:

```cpp
#include "MyField_ps.h"   // jge_dxbc_header(target MyField.hlsl MyField_ps my_field_ps ps_4_0 fragmentMain)
jui::drawing::Shader field_{{my_field_ps, sizeof my_field_ps, JGE_SHADER_DXBC}};
struct alignas(16) FieldData { float color[4]; float hue[4]; } data{...};
field_.draw(paint, box, &data, sizeof data);   // in draw(); field_.release() in releaseDrawingResources()
```

The pixel shader includes `jui.h` (compiled with `JUI_SHADER` defined, as
`jge_dxbc_header` does) and takes its `JuiRegionFragment`
(`uv`/`local` 0..1 over the region, `juiRegionSize(f)` in physical pixels)
and reads its data at `register(b1)`. The region is recorded in order with
every other `Paint` call, clipped like them, and never merged, so each
region keeps its own data (up to 4096 bytes, a multiple of 16). A region
without parameters has no buffer bound at `b1`. C callers
use `jui_shader_create` and `jui_painter_region`. JGE draws carry the
per-draw data as `JgeDraw::parameters`.

## Images for viewers

`jui::decodeImage(utf8Path, &cancelled)` returns a `jui::DecodedImage`
(`width`, `height`, `pixelWidth`, `pixelHeight`, `format`, `error`,
premultiplied `bgra`). It decodes rasters through any Windows codec with
EXIF orientation and `.svg` files at their intrinsic size, fitted into
4 Mi pixels and 8192 per edge. Call it on a worker and upload the pixels on
the view thread with `paint.uploadBitmap`. Use `jui_raster_thumbnail` for
small bounded thumbnails.

## Embedded files

`include(EmbedFiles.cmake)` and call
`jui_embed_files(target symbol file...)` to compile small text assets, such
as SVG icons, into a target. The generated `<symbol>.h` declares a
name-sorted `JuiEmbeddedFile` table and `<symbol>_count`;
`jui_embedded_find(table, count, "name.svg")` returns the entry or NULL.
Pass `BASE <directory>` to key entries by their path relative to that
directory (`landing/index.html`) instead of the bare file name, so a folder
tree with repeated file names fits in one table.

## Presenter frames, reparenting and window icons

`jui_win32_frame_create` opens a hidden borderless top-level window that JUI
does not draw into, for an external presenter that subclasses it (the JME
device stage). The host gets close requests and context-menu positions
through the descriptor's callbacks and shows, titles, moves or destroys it
with `jui_win32_frame_show`, `_title`, `_position`, `_move` and `_destroy`.
`jui_win32_reparent(view, parent)` moves a mounted view, with everything it
contains, under another window on the same thread and fits it there; the
browser dock uses it to detach into a JUI window and back without
rebuilding the page. `jui_win32_window_icon(hwnd, bgra, width, height)` sets
a top-level window's caption and taskbar icon from premultiplied pixels.

`jui::Url` also reads address-bar text (`fromUserInput` adds `http://` to a
bare host), reads, adds and removes query items, replaces the path, query or
fragment, compares by encoded form and gives a decoded `display()` string.

## Application loop

A host with several JUI windows calls `jui_win32_application_init()` once
(per-monitor DPI awareness unless the process already chose one, and an OLE
apartment for drag and drop) and then `jui_win32_message_loop(filter, state)`.
The filter sees every `JuiWin32Message` before dispatch and returns true to
consume it, which is where application-wide shortcuts are decoded.
`jui_win32_quit(code)` ends the loop. `jui_win32_capture_bmp(hwnd, path)` saves
a window's composed client pixels for captures.
