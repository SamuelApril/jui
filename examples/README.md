# JUI examples

## Copy-paste starters

Each starter is one file. Copy it into an empty folder and build it against
the SDK.

| Example | Language | Shows |
| --- | --- | --- |
| [hello](hello/main.c) | C | The smallest app: a counter with two buttons. |
| [todo](todo/main.c) | C | A list from your own array: add with Enter or a button, tick tasks off, clear done ones. |
| [form](form/main.c) | C | Text and password fields, a dropdown, a checkbox, and a Sign up button that is enabled only when the form is valid. |
| [draw](draw/main.c) | C | Drawing on the GPU: a bar chart with gradients, rounded bars, circles and lines. |
| [tabs](tabs/main.cpp) | C++ | Tabs that switch pages, a two-column grid, settings bound to variables. |
| [python](python/hello.py) | Python | The same API from Python's `ctypes`, no packages needed. |

With GCC or Clang (put `jui.dll` from the SDK's `bin` folder next to the program):

```powershell
gcc main.c -I C:\jui\include -L C:\jui\bin -ljui -o app.exe
```

With MSVC, from a Developer PowerShell for Visual Studio:

```powershell
cl /std:c11 /MT main.c /I C:\jui\include /link /LIBPATH:C:\jui\lib jui.lib
cl /std:c++17 /MT /EHsc main.cpp /I C:\jui\include /link /LIBPATH:C:\jui\lib jui.lib
```

Use `/MD` with `C:\jui\lib\md` if your project uses the DLL runtime.

## A CMake project template

[sdk-consumer](sdk-consumer) is a small CMake project that finds the SDK with
`find_package(JUI)` and copies its `app.jss` next to the program. Edit the
stylesheet while the app runs and it updates.

```powershell
cmake -S sdk-consumer -B build -A x64 -DCMAKE_PREFIX_PATH=C:\jui
cmake --build build --config Release
```

## Larger samples

The [calculator](calculator/README.md) (C) and [preferences](preferences/README.md)
(C++) are complete apps written in the callback style: a screen function
passed to `jui_run`, with click functions instead of `if (jui_button(...))`.
Both styles use the same controls and can be mixed in one codebase.

From a source build, every example is in `build/Release`: `jui-hello.exe`,
`jui-todo.exe`, `jui-form.exe`, `jui-draw.exe`, `jui-tabs.exe`,
`JuicerJuiCalculator.exe` and `JuicerJuiPreferences.exe`.
