# Juicer Native UI

JUI builds native interfaces from ordinary C or C++ with one include,
`<jui.h>`, and one library, `jui.lib`. The Win32 host presents every
client-area frame through the hardware Juicer GPU Engine, which is compiled
into that same library. The calculator is a standalone native application.

- [SDK reference](docs/sdk.md): the single document shipped beside `jui.h` and `jui.lib`.

- [Juicer GPU Engine](<Juicer GPU Engine/README.md>) owns graphics devices, drawing resources and presentation.
- [Public API](include/README.md)
- [Write a screen with containers and JSS](docs/syntax.md)
- [Window and control reference](docs/current-syntax.md)
- [Framework architecture](docs/architecture.md)
- [Implementation](src/README.md)
- [Native host](platform/README.md)
- [C calculator and C++ preferences](examples/README.md)
- [Windows hardware verification](tests/README.md)
- [JSS live styles and supported syntax](docs/stylesheets.md)

From the repository root, configure JUI directly. This build needs the
Windows SDK and a C/C++ toolchain. Use `#include <jui.h>` and link `jui.lib`
(CMake target `JUI::NativeUI`) for graphics, controls, the painter and the
desktop shell. JGE is compiled into that static archive. The header contains declarations
only, and static consumers link the implementation objects they reference.
Window creation, GPU allocation and file watchers require their own calls.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --component SDK --prefix <sdk>
```

Run `build/Release/JuicerJuiCalculator.exe` for a native window.
Run `build/Release/JuicerJuiPreferences.exe` to try the C++ example.
To place the standalone Windows executable in the distribution directory,
run `cmake --install build --config Release --component Calculator
--prefix dist/windows/JUI-Calculator`.
`cmake --install build --config Release --component Preferences
--prefix dist/windows/JUI-Preferences` installs the C++ example.
It also installs `preferences.jss`. Pass its absolute path as the example's first
argument to opt into live editing. Production launches have no file watcher.

## Shared painter

The C painter is declared in `<jui.h>` and built into JUI. It
records bounded ordered shapes, gradients, images and coverage masks through JGE.
The controls use the retained scene and the same JGE backend. See
[implementation status](docs/painter-foundation.md).

## Desktop shell

Use the shell API in `<jui.h>` to host an existing native content tree
under a JUI-owned top-level and JGE caption. This adapter is separate from ordinary
screen declarations. Juicer uses it for the Windows outer window and native pages
embedded underneath. See [ownership and validation](docs/desktop-shell.md).

The bounded UTF-8 JSON service reads and writes external formats without a
window or a graphics device. [JSON reference](docs/current-syntax.md#json-for-file-formats-and-protocols).

The C++ data services under the same header cover identifier validation,
UTF-8 validation, calendar and timestamp conversions, encoded URLs, Windows libraries,
exclusive file locks and extension-based content types.
[Data and system services](docs/current-syntax.md#text-dates-urls-and-system-services)

The Windows SDK supplies owner-thread HANDLE waits and system media preferences for native renderers and viewports.

Virtual list rows can borrow SVG icons, cached as masks at the rendered size.

A window event reports client resizes and DPI changes for responsive screens. Items can be focused by their JSS ID.

Managed canvases can schedule frames for external renderers and forward the native input port.
