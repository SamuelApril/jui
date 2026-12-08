# Windows canvas

Canvas.cpp owns the drawing child, the owner-thread device lease and the
low-level surface calls. Raw canvas callers supply their frame callbacks and
placement. Destroying a canvas cancels its scheduled wake and releases the
surface.

CanvasView.cpp implements the managed custom view declared in jui.h. One
HWND can present and receive focus, input and accessibility requests. A hidden
or zero-area view acquires no device, painter or surface. A shown view
borrows the graphics service shared by active consumers. Hiding it retires
its own painter and surface. It can draw again when shown.

Requests coalesce through the [frame scheduler](../frames/README.md). A
ready surface takes a scene from the draw callback. The painter starts with
2,048 quads, and a full scene can grow it up to 65,536 quads subject to the
device budget. A busy Present retries the prepared frame. The owner gets
geometry and frame-result callbacks and can post tagged work to the window
thread. [DXGI flip presentation](https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/for-best-performance--use-dxgi-flip-model) · [Public use](../../../../../../docs/jui/syntax.md#a-custom-drawing-view).

A managed drawing view receiving JGE_DEVICE_LOST cancels its wake, releases
client drawing resources and drops its painter and surface. It makes one
automatic recovery attempt before another successful presentation, acquiring
a healthy shared device on the next draw. The presented generation remains the
last successful frame. A persistent failure still reports a failed frame.
Raw canvases and external presenters own their device-dependent resources
and retain responsibility for recovery.

An external presenter uses the managed window and frame queue with its own surface.
