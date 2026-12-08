# GPU architecture

JGE is the native graphics module inside JUI. The public C contracts manage
devices, surfaces, resources, draw scenes and completion. JUI turns
application views into scene submissions. On Windows the implementation
uses Direct3D 11, DXGI surface presentation, and native text/raster services
through the frontend that owns the content.

| Boundary | Owner |
| --- | --- |
| Render devices, textures, surfaces and submissions | JGE |
| Scene recording, native controls, and input scheduling | JUI |
| Source geometry, terminal cells, and browser render commands | The owning view or engine adapter |

Views submit while their native surfaces are alive. Text/glyph resources are
shared at the device boundary. Scene references and completions determine
resource lifetime. Cache and raster costs are bounded by each host's policy.
Use the software WARP test backend for deterministic coverage of compatible
operations and test the hardware path on supported drivers.

[Module source](<../../Juicer GPU Engine/README.md>)
· [Windows platform rendering](windows.md)
