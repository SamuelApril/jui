# JUI documentation

JUI builds Win32 interfaces from C and C++. Include `jui.h` and link
`JUI::NativeUI` (or `jui.lib`). The library contains the Juicer GPU Engine and
owns native windows, controls, layout, input, and rendering. New here? Start
with the [examples](../examples/README.md), then [JUI syntax](syntax.md).

| Topic | Reference |
| --- | --- |
| Find the call for a task ("I want to…") | [Cheat sheet](cheat-sheet.html) (open in a browser; examples compile against `jui.h`) |
| Declare windows, content and controls | [JUI syntax](syntax.md), [control reference](current-syntax.md) |
| Size, place, and style layout | [Container layout](container-layout.md), [JSS styles](stylesheets.md) |
| Application hosting and native forms | [Desktop shell](desktop-shell.md), [native forms](native-forms.md) |
| Managed painting, text, and input | [Painter](painter-foundation.md), [Windows input](native-input.md), [editor viewports](juicer/editor-native-viewport.md) |
| Build and embed | [Architecture](architecture.md), [SDK](sdk.md) |
| Use GCC, Clang, Python or another language | [Other languages and compilers](other-languages.md) |
| Test | [Validation](validation.md), [stylesheet checks](stylesheets-validation.md) |
| See how a large app uses JUI | [Juicer notes](juicer/): editor viewport, review lists, version-control setup |

[Framework source](<../README.md>) ·
[GPU engine](gpu/README.md)
