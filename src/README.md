# JUI implementation

[Core](layout/core/README.md) stores the view, [layout](layout/README.md) places
controls in logical units, and [render](render/README.md) builds JGE frames.
The Win32 host binds the tree to an HWND and drives its lifetime.
[Style](style/README.md) parses JSS into immutable rules and applies selective
cascade updates. File watching stays in the platform host.

[JSON](json/README.md) is independent of the platform host and GPU backend. So are
[encoding](encoding/README.md) (base64) and [values](values/README.md)
(version numbers).
