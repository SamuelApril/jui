# Win32 control interaction

`TextInput.cpp` edits UTF-8 fields, moves and deletes by grapheme, handles
selection and clipboard shortcuts, and accepts Windows IMM commits. A
focused field can select all through the host API and invoke its optional
submission callback on Enter.
`Choice` owns the dropdown and its UTF-8 prefix
search. `ListInput.cpp` handles virtual-row navigation, selection and activation.
Editable tree rows dispatch their edit action on F2 or label double-click.
Click the disclosure gutter to expand or collapse a branch.
`ListHorizontal.cpp` handles horizontal scrolling. `ListAccessibility` exposes
rows on demand without allocating a provider for each row. Tables reuse
those paths and add header sorting, paired column resizing, and on-demand
header and cell roles.

Dropdowns and command popups share the JUI window host, which dismisses on
deactivation or Escape. `CommandMenu.cpp` owns submenu state, disabled rows,
checked and unchecked actions, keyboard navigation and deferred completion
through the shared virtual list. Consumers supply menu state and commands.
The popup exposes checkable rows through its existing accessibility provider.
[Windows menu controls](https://learn.microsoft.com/windows/apps/develop/ui/controls/menus).

`Prompt.cpp` composes messages, confirmations, text fields and single-choice
prompts from standard JUI controls. It owns modal focus and defers async
completion through the caller's retained owner dispatch queue.
`SplitInput.cpp` layers capture, cursor, tooltip, drag coalescing and final
release over the core splitter functions. Embedders supply live pane sizes
and apply changes through a callback.

Core declarations and model validation live in [layout](../../../src/layout/README.md).
The control scene owns drawing. These files consume the
[shared native input events](../input/README.md).

Tooltip.cpp owns the optional Windows tooltip window for a borrowed native
anchor. It shows help for a client-pixel region using the system hover delay.
Resources are allocated on the first request and detached when the owner
window closes. [Windows tooltip controls](https://learn.microsoft.com/en-us/windows/win32/controls/tooltip-controls).

TabsInput handles keyboard navigation, selection, drag ordering and close
requests. Middle-click uses the tab's close callback. Tab overflow uses the
same owned popup as choices. List rows can expose hover help and separators.
The virtual tree shares list scrolling and focus. The model handles branch
expansion and collapse, and MSAA exposes outline items, disclosure state
and optional row descriptions. An opt-in type-ahead callback receives
text input. Rows can offer a trailing command and F2/Delete actions.
TextInput edits the bound UTF-8 buffer in one operation for repeat events. A `jui_text_area` is the same input with line breaks: Enter inserts one, Up/Down keep a column across lines, Home/End stay on the line, pasted CR/CRLF become LF, and the window keeps a vertical offset (`editOffsetY`) that follows the caret and the wheel. Its geometry comes from the multi-line edit layout (`Text::caretPoint`, `Text::position(value, x, y)`).
Extended fields use the renderer's clipped DirectWrite layout for caret
movement, selection and hit testing.

DividerInput handles `jui_divider`: pointer capture and drag along the bar's
axis, the resize cursor (through the window's `WM_SETCURSOR`), arrow/Home/End
key resizing, Escape to restore and double-click reset. Each move writes the
app-owned extent and calls `JuiWindow::relayout`, which lays out the existing
tree and moves `jui_slot` child windows without calling the screen function.
For `JUI_DIVIDER_BATCHED`, the first changed extent is applied immediately;
later moves retain only the latest requested extent until a monotonic deadline
based on the monitor's nominal refresh rate at gesture start (30–144 Hz,
60 Hz fallback). The pointer path can meet sub-10 ms deadlines; a Win32
window timer provides a trailing update when pointer events stop, subject to
its minimum interval and message-loop latency. Release flushes the final
extent; Escape discards pending movement before restoring the original size.
This is layout pacing, not synchronization to actual swapchain presentation.

Command menus use the compact choice panel and neutral menu rows. JUI
draws the panel border in the client area and can align a menu to the
right edge of a visible, named control.

`ScrubInput.cpp` implements `jui_scrub`: a text label that adjusts a value
by dragging (one whole step per 2 DIPs, Shift ×10, Alt tenths) or by the
wheel, with Escape or lost capture reporting a cancel. The callback, state
and tag are copied at the press, so a refresh during the drag is safe.

`CommandPalette.cpp` implements `jui::CommandPalette` (declared in `jui.h`): a popup with a
search field over a fuzzy-filtered command list (word starts and consecutive
letters rank higher). Up/Down move, Enter runs, Escape closes; the command
runs after the popup has closed, as with `CommandMenu`.
