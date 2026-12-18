# JUI — Juicer Native UI

**GPU-drawn native apps for Windows, written like plain code.** One header,
one library. Every frame is drawn on the GPU (Direct3D 11) by the built-in
Juicer GPU Engine. Call it from C, C++, or any language that can call a DLL.

```c
#include <jui.h>

int main(void)
{
    int count = 0;

    while (jui_window("Hello JUI")) {
        jui_title("Counter");
        jui_textf("You clicked %d times.", count);

        jui_row() {
            if (jui_button("Add one", "primary")) count++;
            if (jui_button("Reset")) count = 0;
        }
    }
}
```

<p>
  <img src="docs/images/hello.png" alt="The counter app above, after three clicks" width="322">
</p>

That is the whole program. Your data lives in normal variables. Each pass of
the loop says what the window shows; a button returns `true` when it was
clicked. JUI sleeps while nothing happens (an idle window uses no CPU), keeps
focus, scrolling and selection for you, and redraws only what changed.

## The ideas, in one minute

| You write | It means |
| --- | --- |
| `while (jui_window("Title")) { ... }` | Open a window; the loop runs once per change. Code after the loop runs when it closes. |
| `if (jui_button("Save")) save();` | A button. `true` on the pass after a click. |
| `jui_input("Name", name);` | A text field that edits your `char name[64]`. |
| `jui_checkbox("Dark mode", &dark);` | A checkbox bound to your `bool`. |
| `jui_choice("Size", sizes, &size);` | A dropdown over your array of strings. |
| `jui_row() { ... }` | Put the items in braces side by side. Also `jui_column`, `jui_grid(3)`, `jui_scroll`, `jui_section("Title")`. |
| `jui_button("Delete", "danger")` | The last argument is a class list, like `class="..."` in HTML. |
| `jui_stylesheet("app.jss");` | Load a CSS-like stylesheet, like `<link rel="stylesheet">`. |
| `jui_draw(300, 160) { jui_circle(...); }` | Draw shapes on the GPU. |

Built-in class words work without any stylesheet: `primary` and `danger`
(filled buttons), `muted` and `success` (text colors), `grow` (take the free
space of the row) and `disabled`.

## Styles

JSS is CSS for JUI. Put `app.jss` next to your program:

```css
@import "theme.jss";

:root   { --accent: #2f6fed; }
button  { radius: 10dp; }
.primary { background: var(--accent); }
.primary:hover { background: #3d7dff; }
```

```c
jui_stylesheet("app.jss");               /* the whole app */
if (page == SETTINGS)
    jui_stylesheet("settings.jss");      /* only while Settings is shown */
```

Declare as many sheets as you like, anywhere. They cascade in order and stay
on while their line runs. Files load before the window opens, and saving one
updates the running app. Mistakes print `app.jss:12:5: message` and keep the
last good look. See [JSS styles](docs/stylesheets.md).

## Features

- **Controls:** buttons, checkboxes, text fields, password fields, multi-line
  text, dropdowns, searchable choices, tabs, virtual lists with millions of
  rows, trees, tables, tooltips, command palettes and prompts.
- **Layout and styles:** rows, columns, grids, stacks and split panes. JSS sets
  colors, gradients, radius, borders, shadows, transitions, blur and Mica or
  Acrylic glass backdrops.
- **GPU drawing:** `jui_draw` for shapes in the loop; the full painter for
  images, GPU text and your own HLSL pixel shaders; canvases for editors,
  viewers and 3D.
- **Native behavior:** per-monitor DPI, IME, clipboard, drag and drop, screen
  reader accessibility (MSAA) and dark title bars.
- **Services:** UTF-8 JSON, settings, timers, workers, file watching, atomic
  files, processes, SVG and image decoding.
- **Any compiler, any language:** MSVC links the static library; GCC, Clang,
  Zig, Python, C#, Rust and anything else with a C FFI use `jui.dll`.

## Get started

### Download the SDK

Download `jui-<version>-windows-x64.zip` from [Releases](../../releases) and
unzip it, for example to `C:\jui`:

```
include/jui.h       the only header
bin/jui.dll         for GCC, Clang and other languages (no runtime needed)
bin/jui_dll.lib     MSVC import library for jui.dll
lib/jui.lib         MSVC static library, /MT (juid.lib: Debug)
lib/md/jui.lib      MSVC static library, /MD (juid.lib: Debug)
lib/cmake/JUI/      find_package(JUI)
```

**GCC or Clang (MinGW, MSYS2, LLVM):** like raylib, one command. Ship
`jui.dll` next to your program.

```powershell
gcc main.c -I C:\jui\include -L C:\jui\bin -ljui -o app.exe
```

**MSVC (Developer PowerShell):** links statically, no DLL to ship.

```powershell
cl /std:c11 /MT main.c /I C:\jui\include /link /LIBPATH:C:\jui\lib jui.lib
```

**CMake:** point `CMAKE_PREFIX_PATH` at the SDK, then
`find_package(JUI CONFIG REQUIRED)` and link `JUI::NativeUI`. See
[sdk-consumer](examples/sdk-consumer).

**Other languages:** load `jui.dll` and call the same functions. The
[Python example](examples/python/hello.py) uses only the standard library. See
[Other languages and compilers](docs/other-languages.md).

### Build from source

You need Visual Studio 2022 or newer (C++ workload, Windows 10/11 SDK) and
CMake 3.24 or newer.

```powershell
git clone <this repository> jui
cmake -S jui -B jui/build -A x64
cmake --build jui/build --config Release
```

To use JUI inside your own CMake project: `add_subdirectory(path/to/jui jui)`
and link `JUI::NativeUI`.

## Examples

Each starter is one file you can copy.

| Example | Shows |
| --- | --- |
| [hello](examples/hello/main.c) | The smallest app: a counter. |
| [todo](examples/todo/main.c) | A list from your own array: add on Enter, tick off, clear done. |
| [form](examples/form/main.c) | Fields, a password, a dropdown, a checkbox and a button enabled only when valid. |
| [draw](examples/draw/main.c) | GPU shapes: a bar chart with gradients, circles and lines. |
| [tabs](examples/tabs/main.cpp) | C++: tabs that switch pages and a grid. |
| [python](examples/python/hello.py) | JUI from Python with `ctypes`. |
| [sdk-consumer](examples/sdk-consumer) | A CMake project with a live-reloaded stylesheet. |
| [calculator](examples/calculator), [preferences](examples/preferences) | Larger apps in the callback style. |

<p>
  <img src="docs/images/todo.png" alt="The todo example" width="270">
  <img src="docs/images/form.png" alt="The form example" width="270">
  <img src="docs/images/draw.png" alt="The draw example: a GPU bar chart" width="270">
  <img src="docs/images/tabs.png" alt="The tabs example" width="270">
</p>

After a source build, run them from `build/Release`, for example
`build/Release/jui-todo.exe`.

## Documentation

| I want to… | Read |
| --- | --- |
| Find the right call for a task | [Cheat sheet](docs/cheat-sheet.html) (open it in a browser) |
| Learn how screens are written | [JUI syntax](docs/syntax.md) (callback style: `jui_run` and click functions) |
| Call JUI from GCC, Clang or another language | [Other languages and compilers](docs/other-languages.md) |
| Look up a control or window call | [Control reference](docs/current-syntax.md) |
| Arrange and style things | [Container layout](docs/container-layout.md), [JSS styles](docs/stylesheets.md) |
| Draw custom content | [Painter](docs/painter-foundation.md), [input](docs/native-input.md) |
| Ship the SDK or link it | [SDK reference](docs/sdk.md) |
| Understand the internals | [Architecture](docs/architecture.md), [GPU engine](docs/gpu/README.md) |

The full index is in [docs/README.md](docs/README.md).

## Repository layout

```
include/jui.h            public API (C, C++ and HLSL)
src/                     platform-independent core: layout, styles, rendering, JSON
platform/windows/        Win32 host: windows, controls, input, text, services
Juicer GPU Engine/       JGE: GPU devices, resources and presentation (D3D11 backend)
examples/                starters and sample apps
tests/                   contract and hardware tests (run with ctest)
docs/                    guides and reference
cmake/, *.cmake          build helpers and the find_package config
scripts/package.ps1      builds the prebuilt SDK zip
```

## Platform support

JUI runs on **Windows 10 and 11, x64**, with a Direct3D 11 GPU. Devices you
create yourself can also use the WARP software renderer (`JgeDeviceDesc.adapter`). The library itself is
built with MSVC; applications can use MSVC, GCC (tested with MinGW GCC 16) or
any compiler through `jui.dll`. Clang has not been tested yet.

macOS, Linux and other backends are not written yet. The code keeps
platform-independent logic in `src/` and the GPU engine in its own module, so
new hosts and backends can be added next to `platform/windows` and
`Juicer GPU Engine/backends/d3d11`. See [CONTRIBUTING.md](CONTRIBUTING.md) if
you'd like to help.

## Tests

```powershell
ctest --test-dir build -C Release --output-on-failure
```

Hardware tests open real windows and use the GPU. On machines without one they
report "skipped".

## License

[MIT](LICENSE). Parts of the text renderer adapt code from Microsoft Terminal
(MIT). See [src/render/licenses](src/render/licenses).
