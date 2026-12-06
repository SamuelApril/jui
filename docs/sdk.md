# JUI repository and SDK

JUI lives in the Juicer checkout as an independently built framework under
`src/frameworks/Juicer Native UI`. JUI and its JGE rendering can be built
from a single revision. A public SDK and an independent release cadence are
design milestones. [Framework CMake entry point](
<../../src/frameworks/Juicer Native UI/CMakeLists.txt>).

## Build ownership

JUI owns its CMake entry point, include root, tests, examples and the JGE source. The Win32
host uses the Windows SDK and owns the calculator's event loop. JUI and JGE
link into the calculator executable.

| Consumer | Build path |
| --- | --- |
| Standalone source build | Configure the JUI directory, include `<jui.h>`, and link `JUI::NativeUI`. |
| Parent CMake project | Add the JUI directory and use the same header and target for controls, painter, shell and JGE graphics. |
| Future installed SDK | Load the installed package with `find_package(JUI CONFIG REQUIRED)` and link its exported target. |

The calculator is the first standalone consumer. JUI's install exports and
IDE integration remain future work.
[JGE CMake entry point](<../../src/frameworks/Juicer Native UI/Juicer GPU Engine/CMakeLists.txt>).
[CMake exporting and importing targets](https://cmake.org/cmake/help/v3.24/guide/importing-exporting/index.html).

## Modules and binaries

Layout, controls, text, scene composition, and host integration live in
separate implementation files in one static archive. The header declares the
C API and allocates nothing. Callers pull in referenced objects through
ordinary static linkage. An external SDK can use that same
implementation to produce a shared library with C exports, such as
`jui.dll` on Windows, an import library and public headers. Split out a
shared library when its feature is independently deployed or truly optional.

Use one JUI runtime per host and share a JGE device where clients belong to
the same device and submission domain. If in-process plugins need JUI, give
them the host's interface and handles, or have the host and plugins load the
same SDK library. Standalone applications and preview processes own their
own runtime instances.

C++ wrappers can use the same C entry points. They share the lifetime rules
of the handles they own or borrow.

## One C ABI

Expose C-linkage functions, opaque handles for objects with a lifetime,
simple parameters, and typed callbacks with per-instance context. Use UTF-8
at the public boundary. Specify the calling convention, struct sizes and
versions, which thread owns each handle, and how long borrowed data stays
valid. Return status values for errors. The library releases allocations it
owns, or writes into caller-provided storage. C++ exceptions and private
class layouts stay inside the library.
[C exports on Windows](https://learn.microsoft.com/en-us/cpp/build/exporting-c-functions-for-use-in-c-or-cpp-language-executables?view=msvc-170) ·
[Allocator ownership across DLLs](https://learn.microsoft.com/en-us/cpp/c-runtime-library/potential-errors-passing-crt-objects-across-dll-boundaries?view=msvc-170).

| Language | How it uses JUI |
| --- | --- |
| C and procedural callers | Use the public header, functions and handles directly. |
| C++ and object-oriented callers | Use the C API directly or thin wrappers with methods and RAII for ownership. |
| Rust | Bind the C symbols and provide wrappers that enforce handle, callback and thread lifetimes. |
| Python or C# | Load the shared library through FFI and expose native-language classes or functions. Keep the callback objects live while registered. |

The first SDK should exercise the C interface with a standalone calculator
and the same interface from the C++ desktop. Add external bindings when
those contracts are stable enough to test. A binding enables runtime calls.
Language-aware live preview and source mapping are separate tooling features.
[Rust FFI](https://doc.rust-lang.org/stable/nomicon/ffi.html) ·
[Python ctypes](https://docs.python.org/3/library/ctypes.html) ·
[.NET P/Invoke](https://learn.microsoft.com/en-us/dotnet/standard/native-interop/pinvoke).
