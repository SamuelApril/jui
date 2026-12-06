# JUI architecture

JUI provides declarative C controls, retained layout, JSS, a Windows host,
and managed canvases. Applications include `jui.h` and link `JUI::NativeUI`.

1. An application declares a screen and attaches actions to controls.
2. JUI reconciles the control identities with retained state, resolves styles,
   and computes layout.
3. Native input goes through window and control routing. Accessible
   children expose the current actionable controls.
4. JUI records the scene or calls the managed canvas painter. JGE owns the
   device, resources, and submission.

Juicer's `AppWindow` connects the native shell to Workspace and its other
pages. Document and language state are owned by desktop services and engines.
Dedicated SourceView, terminal, browser and Visual Code canvases use JUI for
window, input and graphics services. Their interaction state stays with
their owners.

[Current controls](current-syntax.md) · [Input](native-input.md) ·
[Desktop host](desktop-shell.md) · [GPU architecture](../engines/gpu/architecture.md)
