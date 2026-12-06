# Juicer GPU Engine

JGE is the C/C++ graphics module inside [JUI](../README.md). Its C
interface owns devices and surfaces. Clients keep control of drawing semantics
and window lifecycle. The Windows backend links to D3D11, DXGI and Win32 SDK
libraries. The engine builds
independently of the desktop.

The first backend creates hardware and WARP devices, exposes adapter properties
and provides a thread-owned D3D11 interop lease. A Win32 host can create a flip
surface, clear the back buffer, present it and resize or suspend it. HWND flip
chains keep the previous frame at its original pixel size while a resized
frame is pending. The surface clear color fills the newly exposed area. With
`JGE_WIN32_SURFACE_TRANSPARENT` the surface presents through one
DirectComposition visual with premultiplied alpha, for windows created with
`WS_EX_NOREDIRECTIONBITMAP` over a system backdrop. JBE uses
JGE devices in the desktop build. The browser's Direct2D and swapchain code
still owns its rendering and presentation.

The render API handles vertex streams, R8 or BGRA8 textures, bounded partial
uploads, precompiled pipelines, ordered scissored draws and reusable GPU
completion markers. A native editor renderer uses it above the shared engine.

| Directory | Responsibility |
| --- | --- |
| [jui.h](../include/jui.h) | Public JUI and JGE C declarations |
| [src](src/README.md) | Portable contract and dispatch |
| [backends](backends/README.md) | Native graphics API implementations |
| [cmake](cmake/README.md) | Offline shader compiler integration |
| [tests](tests/README.md) | C ABI and native surface checks |

The desktop links `JUI::NativeUI` statically. The standalone graphics
fixture compiles the same JGE sources and uses the same header and target.

```powershell
cmake -S 'src/frameworks/Juicer Native UI/Juicer GPU Engine' -B build/jge -DBUILD_TESTING=ON
cmake --build build/jge --config Release
ctest --test-dir build/jge -C Release --output-on-failure
```

Add `--fresh` to the configure command once if `build/jge` still points to
the former source directory. The Windows pixel tests use the SDK's FXC to
compile their fixtures. Use
`-DJGE_BUILD_D3D11=OFF` to build only the portable contract. See the
[implementation and migration guide](../../../../docs/engines/gpu/README.md) for
the current scope, evidence, and next work.

Offscreen composition in `jui.h` provides accounted renderable R8/BGRA8
textures, clear/preserve passes and target-feedback rejection. The JUI painter
uses the same JGE draw path for windows and layers.
