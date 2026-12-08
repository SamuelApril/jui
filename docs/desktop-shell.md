# Windows desktop shell

The shell is a JUI Win32 window. `AppShell.cpp` owns the desktop surface,
caption, native child slots, and startup visibility. `AppWindow` composes
Workspace, Visual Code, and Diagnostics and routes the active page's focus
and commands.

JUI handles caption title and window controls, native resize, DPI, input,
and HWND lifetime. A page owns the native controls and canvases it mounts.
The shell synchronizes visible slots when a page changes. Editor groups,
terminal placement, and document persistence belong to Workspace.

The `--capture` startup flag writes a BMP through the native window capture
service. Isolated startup uses `--settings <path>` and `--smoke-test`.
[Startup flow](../../JuicerDesktop/docs/app/bootstrap.md) · [Deployment checks](../../JuicerDesktop/docs/WINDOWS-DEPLOYMENT-AUDIT.md)

The top-level shell reports interactive resize begin and end events on the
same owner-thread callback as layout. The Workspace uses those events to
commit the visible terminal grid's final dimensions.
