# Windows integration

The [public header](../../include/jui.h) declares Windows embedding, the JUI
shell and native services. All implementation lives in private folders under
this directory.

| Folder | Responsibility |
| --- | --- |
| [host](host/README.md) | HWND lifecycle, control targeting, modality and accessibility |
| [input](input/README.md) | Native events, composition, Unicode clipboard and graphemes |
| [text](text/README.md) | DirectWrite fonts, UTF-8 layout, hit testing and positioned glyphs |
| [canvas](canvas/README.md) | Shared GPU device and drawing surfaces for dedicated HWNDs |
| [frames](frames/README.md) | Shared frame wake, DXGI readiness and retry policy |
| [controls](controls/README.md) | Text fields, dropdowns, virtual-list interaction and row accessibility |
| [styles](styles/README.md) | JSS publication and opt-in file watching |
| [shell](shell/README.md) | Desktop chrome, artwork, caption drawing and system window behavior |
| [services](services/README.md) | Windows file dialogs and DirectWrite font and raster services |

View declarations and layout live under [src/layout](../../src/layout/README.md).
The GPU device and rendering backend live under [Juicer GPU Engine](<../../Juicer GPU Engine/README.md>).
