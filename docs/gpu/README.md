# Juicer GPU Engine

JGE is the graphics module of Juicer Native UI. Its C interfaces own
device and surface lifetime, resources, draw operations and completion.
Windows uses Direct3D 11 and DXGI. The native UI connects its window and
canvas geometry to these interfaces.

| Topic | Reference |
| --- | --- |
| Device, resources and view boundaries | [Architecture](architecture.md) |
| Windows surface, text and rendering | [Windows backend](windows.md), [source rendering](rendering.md) |
| Text quality and measurement | [Editor and terminal text (Juicer)](../../../JuicerDesktop/docs/editor/editor-terminal-text-quality.md) |
| Source and build | [JGE module](<../../Juicer GPU Engine/README.md>) |
