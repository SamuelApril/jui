# Juicer GPU Engine

JGE is the C/C++ graphics module inside [JUI](../README.md). Its C
interface owns devices and surfaces. Clients keep control of drawing semantics
and window lifecycle. The Windows backend links to D3D11, DXGI and Win32 SDK
libraries. The engine builds
independently of the desktop.

The first backend creates hardware and WARP devices, exposes adapter properties
and provides a thread-owned D3D11 interop lease. A Win32 host can create a
window surface, clear it, present it and resize or suspend it. Every window
surface on a UI thread presents through one DirectComposition tree that
mirrors the HWND tree (see [backends/d3d11](backends/d3d11/README.md)).
Moving several panels and repainting them inside one JUI geometry frame
therefore reaches the screen as one atomic update, as in Chrome's
DirectComposition presenter. With `JGE_WIN32_SURFACE_TRANSPARENT` the surface
keeps premultiplied alpha for windows over a system backdrop. Content that
renders on its own joins the same tree through `jge_win32_composition_*`
(jui.h): the embedded browser shows its composition swap chain there, and the
mobile emulator adds its phone shell as an overlay.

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
[implementation and migration guide](../docs/gpu/README.md) for
the current scope, evidence, and next work.

Offscreen composition in `jui.h` provides accounted renderable R8/BGRA8
textures, clear/preserve passes and target-feedback rejection. The JUI painter
uses the same JGE draw path for windows and layers.
