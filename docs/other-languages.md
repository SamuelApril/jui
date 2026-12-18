# Other languages and compilers

JUI's whole API is plain C functions. The SDK ships it two ways:

| File | For |
| --- | --- |
| `lib/jui.lib`, `lib/md/jui.lib` | MSVC. Static: nothing extra to ship. |
| `bin/jui.dll` | Everything else: GCC, Clang, Zig, and any language with a C FFI. |

`jui.dll` carries its own C++ runtime and needs only Windows system DLLs, so
it runs on any Windows 10 or 11 PC. Ship it next to your program. It exports
every `jui_*` and `jge_*` function in `jui.h` (the C++ `jui::` classes are
header conveniences for MSVC builds and are not part of the DLL).

## GCC and Clang

MinGW-w64, MSYS2 and LLVM can link the DLL directly, like raylib:

```powershell
gcc main.c -I C:\jui\include -L C:\jui\bin -ljui -o app.exe
clang main.c -I C:\jui\include -L C:\jui\bin -ljui -o app.exe
copy C:\jui\bin\jui.dll .
```

The shorthands in `jui.h` (optional class arguments, `jui_row() { ... }`,
`jui_input("Name", buffer)`) use C23's `__VA_OPT__`, which GCC 8+, Clang 12+
and MSVC (`/std:c11` or newer) all support.

Tested: MinGW GCC 16.1 with `-Wall` (no warnings). Clang should work the same
way but has not been tested yet.

## MSVC with the DLL

Most MSVC projects should link the static `jui.lib`. To use the DLL instead,
link the import library:

```powershell
cl /std:c11 main.c /I C:\jui\include /link /LIBPATH:C:\jui\bin jui_dll.lib
```

## Other languages

Load `jui.dll` and declare the functions you call. Strings are UTF-8 and
NUL-terminated. Text fields edit a buffer you own, so pass a writable byte
buffer and its size.

### Python (ctypes, standard library only)

See [examples/python/hello.py](../examples/python/hello.py). Tested with
Python 3.14.

```python
jui = ctypes.CDLL("jui.dll")
jui.jui_window.restype = ctypes.c_bool
jui.jui_button.restype = ctypes.c_bool
while jui.jui_window(b"Hello"):
    if jui.jui_button(b"Click me", b"primary"):
        print("clicked")
```

### Other languages

The same pattern works from any language with a C FFI. These have not been
tested yet:

- **C#:** `[DllImport("jui.dll")]` with strings marshaled as UTF-8
  (`[MarshalAs(UnmanagedType.LPUTF8Str)]`) and `bool` returns marshaled as
  `UnmanagedType.U1`.
- **Rust:** an `extern "C"` block with `#[link(name = "jui")]`.
- **Zig:** `@cImport(@cInclude("jui.h"))` and link `jui`.
- **Go:** cgo with `#include <jui.h>` and `-ljui`.

Things to keep in mind across languages:

- Call JUI from one thread: the one that calls `jui_window`.
- Buffers you pass to `jui_input`, `jui_checkbox` and `jui_choice` must stay
  alive while the window shows them; JUI writes into them.
- The brace shorthands are C macros. Other languages call the functions under
  them: `jui_row_begin(NULL)` … `jui_end()`, `jui_draw_begin(w, h, NULL)` …
  `jui_draw_end()`.
