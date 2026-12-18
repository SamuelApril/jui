# JUI SDK

JUI (Juicer Native UI) is a native Windows UI framework for C and C++. It
ships as **one library and one header**:

| File | Purpose |
| --- | --- |
| `lib/jui.lib` | Static library: windows, controls, layout, JSS styles, text, painter, input, services and the Juicer GPU Engine (JGE, Direct3D 11). |
| `lib/juid.lib` | The same library, Debug build. |
| `lib/md/jui.lib`, `lib/md/juid.lib` | Release and Debug builds against the DLL MSVC runtime (`/MD`, `/MDd`). |
| `lib/cmake/JUI/` | `find_package(JUI)` support and the CMake build helpers. |
| `bin/jui.dll` | The C API as a DLL with its own runtime, for GCC, Clang and other languages. See [other languages](other-languages.md). |
| `bin/jui_dll.lib` | MSVC import library for `jui.dll`. |
| `include/jui.h` | The only public header, for C, C++ and HLSL region shaders. |
| `doc/jui.md` | This reference. |

Build it yourself with `scripts/package.ps1`, or download it from the
project's releases.

## Use it

```c
#include <jui.h>
```

Link `jui.lib`. With MSVC, `jui.h` also requests the Windows SDK libraries JUI
needs (`d2d1 d3d11 dxgi dcomp dwrite user32 gdi32 oleacc oleaut32 ole32
shell32 uuid imm32 dwmapi windowscodecs shlwapi comctl32 advapi32 uxtheme
runtimeobject`)
through `#pragma comment(lib, ...)`. Define `JUI_NO_AUTOLINK` before the
include to list them yourself. Other toolchains link them explicitly.

```powershell
cl /std:c++17 /MT /EHsc app.cpp /I <sdk>\include /link /LIBPATH:<sdk>\lib jui.lib
cl /std:c11 /MT app.c /I <sdk>\include /link /LIBPATH:<sdk>\lib jui.lib
```

- **Runtime:** `lib/jui.lib` uses the static MSVC runtime (`/MT`) and
  `lib/md/jui.lib` the DLL runtime (`/MD`). Link the one that matches your
  application, and the `juid.lib` beside it for Debug builds. With CMake,
  `find_package(JUI CONFIG REQUIRED)` picks the matching flavor from
  `CMAKE_MSVC_RUNTIME_LIBRARY`; set `JUI_MSVC_RUNTIME` to `static` or `dll` to
  override it.
- **Language:** the C declarations need only `<stddef.h>`, `<stdint.h>` and,
  in C, `<stdbool.h>`. The C++ section (namespaces `jui` and `jui::drawing`)
  is visible to C++17 and newer.
- **Platform:** Windows 10 or newer with a Direct3D 11 device. Windows report
  `JUI_GPU_UNAVAILABLE` when no device can be created; `JgeDeviceDesc.adapter`
  selects hardware, software (WARP) or automatic (hardware first).
- **Initialization:** including the header does nothing at run time. Windows,
  GPU devices, timers and file watchers exist only after their own calls.

A complete program:

```c
#include <jui.h>
#include <stdio.h>

static int count;
static char label[32];
static void increment(void) { ++count; }

static void screen(void) {
    snprintf(label, sizeof label, "%d", count);
    jui_title("Counter");
    jui_value(label);
    jui_button("Add one", increment);
}

int main(void) { return jui_run("Counter", screen); }
```

The screen function declares the view; JUI calls it again after an action
and keeps native state (focus, scroll, selection) across declarations.

### Region shaders

HLSL pixel shaders drawn with `jui_painter_region` or `jui::drawing::Shader`
include the same header:

```hlsl
#include "jui.h"
cbuffer Region : register(b1) { float4 color; };
float4 fragmentMain(JuiRegionFragment f) : SV_Target { return color * f.uv.x; }
```

Compile with `/D JUI_SHADER=1` and the header's directory on the include
path. The `JUI_SHADER` section declares only `JuiRegionFragment` and
`juiRegionSize`; every C/C++ declaration is skipped. `b0` belongs to JUI's
painter pass. CMake's `jge_dxbc_header` passes both flags automatically.

### Build from source with CMake

```cmake
add_subdirectory("path/to/Juicer Native UI" jui)
target_link_libraries(app PRIVATE JUI::NativeUI)
```

The target produces the same `jui.lib`. A parent project also receives three
build helpers: `jge_dxbc_header` (ahead-of-time HLSL to a C array),
`jui_embed_files` (SVG/template tables for `jui_embedded_find`) and
`jui_embed_stylesheet` (JSS as a counted string). The SDK package itself is
made with:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --target JuicerNativeUI
cmake --install build --config Release --component SDK --prefix <sdk>
```

### Compilers

MSVC (Visual Studio 2022, x64) builds and tests the library and the SDK.
The packaged libraries are built with the Visual Studio 2022 toolset (v143)
so they link into Visual Studio 2022 and newer projects. A library built with a
newer toolset does not link into an older one.
clang-cl shares MSVC's ABI, runtime and `#pragma comment(lib)` handling and is
expected to work against the same `jui.lib`, but it has not been verified yet.
MinGW/GCC and plain clang (GNU ABI) need their own build of the library and
explicit Windows SDK link flags; that port is planned and not done.

## Contracts shared by every call

- **Threads.** A window, its controls, canvases and GPU device belong to the
  thread that created them. Worker threads hand results back through
  `jui_dispatch_post` / `jui::post` (bounded; `jui::deliver` waits for space
  off the UI thread) or `jui::Deferred`.
- **Versioned structs.** Descriptors and results start with `size` and
  `abi_version`; set them to `sizeof(struct)` and `JUI_ABI_VERSION` (or
  `JGE_ABI_VERSION` for `Jge*` types).
- **Status codes.** JGE calls return `JgeStatus` (`JGE_OK`, `JGE_NOT_READY`,
  `JGE_OCCLUDED`, `JGE_DEVICE_LOST`, `JGE_LIMIT`, ...); window and declaration
  calls return `JUI_OK` or a `JUI_*` error. Nothing throws across the API.
- **Text** is UTF-8 everywhere. Labels and color strings are copied during
  the call; application state passed to callbacks is borrowed.
- **Ownership.** Every `*_create` / `*_open` has a matching `*_destroy` /
  `*_close` / `*_release`. Borrowed pointers are valid only for the duration
  of the callback that supplied them.
- **Bounds.** Queues, caches and painter recordings have fixed capacities and
  report `JGE_LIMIT` instead of growing without limit.

## API map

Functions are grouped by prefix; the header comments next to each
declaration are the detailed reference.

| Area | Declarations |
| --- | --- |
| GPU devices, surfaces, textures, pipelines, offscreen targets | `jge_device_*`, `jge_surface_*`, `jge_win32_surface_create`, `jge_texture_*`, `jge_pipeline_*`, `jge_vertex_buffer_*`, `jge_target_*`, `jge_completion_*`, `jge_d3d11_interop` |
| Windows and screens (declarative views rebuilt by a screen callback) | `jui_run`, `jui_run_with_state`, `jui_run_with_stylesheet`, `jui_state`, `jui_win32_open`, `jui_win32_mount`, `jui_win32_message_loop`, `jui_win32_refresh`, `jui_win32_close`, `jui_window_*`, `jui_on_*`, `jui_event_*` |
| Containers and layout | `jui_container`, `jui_container_*`, `jui_class`, `jui_end`, `jui_split_*`, `jui_divider`, `jui_scroll_*`, `jui_slot` (native child windows), `jui_fill` |
| Controls | `jui_title`, `jui_text`, `jui_code`, `jui_value`, `jui_button`, `jui_split_button`, `jui_checkbox`, inputs, `jui_choice*`, `jui_list*`, `jui_tabs*`, trees (`JuiTreeModel`, `JUI_TREE_EDITABLE`), tables (`JuiTableCell`, `JUI_TABLE_ELLIPSIS`), `jui_tooltip*`, `jui_placeholder`, `jui::CommandMenu`, `jui::CommandPalette`, `jui::Prompt` |
| Styles (JSS) | `jui_stylesheet_*`, `jui_theme_*`, `jui_id`, `jui_tag`, `jui_parse_color` |
| Painter and custom drawing | `jui_painter_*`, `jui_canvas_*` (managed canvases, frame requests and presented generations), `jui_shader_*`, `jui::drawing::Paint`, `Color`, `Theme`, `Text`, `Icon`, `Curve`, `Tree`, `Shader` |
| Text | `jui_text_format_*`, `jui_text_layout_*` (width `0` = natural unwrapped width), `jui_text_fonts_*`, `jui::fonts::Catalog` |
| Input, clipboard, drag and drop | `jui_input_*`, `JuiInputEvent`, `jui_clipboard_*`, `jui_drag_*`, `jui_drop_*`, `jui::DropTarget`, `jui::DragData` |
| Desktop shell (own caption over a native content tree) | `jui_shell_*` |
| Accessibility | `jui_accessibility_*` |
| Scheduling | `jui_dispatch_*`, `jui_handle_wait_*`, `jui_timer_*`, `jui::Timer`, `jui::Deferred`, `jui::WorkQueue`, `jui::Signal` |
| Files and processes | `jui_directory_*`, `jui_file_*`, `jui::filesystem`, `jui::File`, `jui::AtomicFile`, `jui::FileLock`, `jui::Process` |
| Data | `jui_json_*` (bounded reader/writer), `jui_settings_*` / `jui::Settings`, `jui::Url`, `jui::Time`, `jui::VersionNumber`, `jui::text` |
| Images and icons | `jui_svg_*`, `jui_raster_*`, `jui::DecodedImage`, `jui_embedded_find` |

## Diagnostics

Set `JUI_PERF_TRACE=1` before launch to emit per-thread layout, arrange,
slot-placement, resize, render and Present timings to the debugger output
about once per second. The disabled path performs one cached environment
read and nothing else.

## Versioning

`JUI_ABI_VERSION` and `JGE_ABI_VERSION` change when a versioned struct
changes incompatibly. Rebuild applications against the matching header and
library pair; the static library carries no separate runtime version.
