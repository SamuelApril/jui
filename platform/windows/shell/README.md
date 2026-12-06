# Desktop shell

`Shell` owns the outer HWND, its JGE surface and attached child ownership.
`ShellInput.cpp` handles native caption hit testing, focus, resize and commands.
`jui_win32_resize_frame` supplies the same physical frame insets to the shell
and embedded controls that need space near the window edge. It queries the
Windows sizing frame and caption padding for the requested DPI.
[Windows DPI-aware metrics](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-getsystemmetricsfordpi).
`ShellPaint.cpp` records caption geometry with the JUI painter and uses
the [shared frame scheduler](../frames/README.md) for presentation.
`ShellArtwork.cpp` decodes bounded caption artwork through WIC.
`ShellAccessibility.cpp` exposes caption commands through MSAA.

The desktop attaches the existing workspace as a child. See
[ownership and validation](../../../../../../docs/jui/desktop-shell.md).
