#ifndef JUI_H
#define JUI_H

/* jui.h is JUI's single public header for C, C++ and HLSL.
   C and C++ include <jui.h> and link the one static library, jui.lib.
   HLSL region shaders include "jui.h" too; jge_dxbc_header defines
   JUI_SHADER (DXC also defines __HLSL_VERSION), which selects only the
   shader contract below and skips every C/C++ declaration. */
#if defined(JUI_SHADER) || defined(__HLSL_VERSION)
/* Input contract for JUI shader regions (jui_painter_region, jui::drawing::Shader).
   A region's pixel shader runs after JUI's painter vertex stage, so its input
   must be exactly this structure (same order and semantics). Example:

     #include "jui.h"
     cbuffer Region : register(b1) { float4 color; };   // per-region data
     float4 fragmentMain(JuiRegionFragment f) : SV_Target {
         return float4(color.rgb * f.uv.x, 1);          // premultiplied output
     }

   b0 carries JUI's pass data and must not be redeclared with other meaning. */
struct JuiRegionFragment {
    float4 position : SV_POSITION; /* Physical pixel center in the target. */
    float2 uv : TEXCOORD0;         /* 0..1 across the region. */
    float2 local : TEXCOORD1;      /* 0..1 across the region (same as uv). */
    float4 top : COLOR0;           /* Unused by regions. */
    float4 bottom : COLOR1;        /* Unused by regions. */
    float4 shape : TEXCOORD2;      /* xy: half the region size in physical pixels. */
    float kind : TEXCOORD3;        /* Unused by regions. */
};
/* Region size in physical pixels. */
float2 juiRegionSize(JuiRegionFragment f) { return f.shape.xy * 2; }
#else /* C and C++ */

#include <stddef.h>
#include <stdint.h>
#ifndef __cplusplus
#include <stdbool.h>
#endif

/* MSVC consumers link only jui.lib: the Windows SDK libraries JUI and its
   GPU engine use are requested here. Define JUI_NO_AUTOLINK to list them
   yourself (d2d1 d3d11 dxgi dcomp dwrite user32 gdi32 oleacc oleaut32 ole32
   shell32 uuid imm32 dwmapi windowscodecs shlwapi comctl32 advapi32 uxtheme). */
#if defined(_MSC_VER) && !defined(JUI_NO_AUTOLINK)
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "oleacc.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "imm32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "runtimeobject.lib")
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* JGE device, surface and result contracts. */
#define JGE_ABI_VERSION 1u

typedef uint32_t JgeStatus;
enum {
    JGE_OK = 0,
    JGE_INVALID_ARGUMENT,
    JGE_UNSUPPORTED,
    JGE_OUT_OF_MEMORY,
    JGE_WRONG_THREAD,
    JGE_NOT_READY,
    JGE_OCCLUDED,
    JGE_DEVICE_LOST,
    JGE_PLATFORM_ERROR,
    JGE_LIMIT
};

typedef uint32_t JgeBackend;
enum { JGE_BACKEND_AUTO = 0, JGE_BACKEND_D3D11 };

typedef uint32_t JgeAdapterMode;
enum { JGE_ADAPTER_AUTO = 0, JGE_ADAPTER_HARDWARE, JGE_ADAPTER_SOFTWARE };

typedef struct JgeDevice JgeDevice;
typedef struct JgeSurface JgeSurface;

/* Initialize size and abi_version for every versioned descriptor and result. */
typedef struct JgeDeviceDesc {
    uint32_t size;
    uint32_t abi_version;
    JgeBackend backend;
    JgeAdapterMode adapter; /* Auto tries hardware before a software device. */
} JgeDeviceDesc;

typedef struct JgeDeviceInfo {
    uint32_t size;
    uint32_t abi_version;
    JgeBackend backend;
    JgeAdapterMode adapter;
    uint32_t vendor_id;
    uint32_t device_id;
    uint32_t texture_2d_limit;
    uint64_t dedicated_video_bytes; /* Adapter capacity, independent of residency. */
    char name[384]; /* UTF-8, including the terminator. */
} JgeDeviceInfo;

/* The creating thread owns the device, its surfaces and all native access.
   Keep handles alive until any access ends and release them before that thread exits.
   After device loss, release dependent surfaces and create a fresh device. */
JgeStatus jge_device_create(const JgeDeviceDesc *desc, JgeDevice **out);
JgeStatus jge_device_retain(JgeDevice *device);
JgeStatus jge_device_release(JgeDevice *device);
JgeStatus jge_device_info(const JgeDevice *device, JgeDeviceInfo *out);
JgeStatus jge_device_status(const JgeDevice *device);

typedef struct JgeColor {
    float r, g, b, a; /* Stored UNORM channel values in [0, 1]. */
} JgeColor;

/* A surface holds a device reference. Dimensions are physical pixels. A zero
   dimension suspends the surface and releases its back buffers. Resize discards
   the frame once it accepts the dimensions. Retry failed buffer allocations. */
JgeStatus jge_surface_resize(JgeSurface *surface, uint32_t width, uint32_t height);
/* Each clear prepares one full frame. Retry a busy clear or present later.
   A busy present keeps the frame prepared by clear or jge_surface_render. */
JgeStatus jge_surface_clear(JgeSurface *surface, JgeColor color);
JgeStatus jge_surface_present(JgeSurface *surface);
JgeStatus jge_surface_destroy(JgeSurface *surface);

/* JGE drawing and resource contracts. */
typedef struct JgeVertexBuffer JgeVertexBuffer;
typedef struct JgeTexture JgeTexture;
typedef struct JgePipeline JgePipeline;
typedef struct JgeCompletion JgeCompletion;

typedef struct JgeResourceStats {
    uint32_t size;
    uint32_t abi_version;
    uint64_t limit_bytes;
    uint64_t vertex_bytes;
    uint64_t texture_bytes;
} JgeResourceStats;

/* Budget live vertex and sampled texture payloads together (64 MiB initially).
   Released handles stop counting immediately. Driver memory, pending GPU
   retirement, swapchains and native interop are outside this budget. */
JgeStatus jge_device_resource_limit(JgeDevice *device, uint64_t bytes);
JgeStatus jge_device_resource_stats(const JgeDevice *device, JgeResourceStats *out);

typedef struct JgeVertexBufferDesc {
    uint32_t size;
    uint32_t abi_version;
    uint32_t capacity_bytes;
} JgeVertexBufferDesc;

JgeStatus jge_vertex_buffer_create(JgeDevice *device, const JgeVertexBufferDesc *desc,
                                   JgeVertexBuffer **out);
/* Replaces the entire initialized range. The bytes are consumed by the call.
   The backend may stage an upload. Schedule updates when a frame is ready. */
JgeStatus jge_vertex_buffer_write(JgeVertexBuffer *buffer, const void *data, uint32_t bytes);
JgeStatus jge_vertex_buffer_destroy(JgeVertexBuffer *buffer);

typedef uint32_t JgeTextureFormat;
enum { JGE_TEXTURE_R8_UNORM = 1, JGE_TEXTURE_BGRA8_UNORM, JGE_TEXTURE_RGBA32_FLOAT, JGE_TEXTURE_RGBA8_UNORM };

typedef struct JgeTextureDesc {
    uint32_t size;
    uint32_t abi_version;
    uint32_t width, height;
    JgeTextureFormat format;
} JgeTextureDesc;

typedef struct JgeRect {
    uint32_t x, y, width, height;
} JgeRect;

/* One sampled image, one mip. Unwritten texels have undefined values. Region
   coordinates start at the top left. Source bytes are consumed by the call. */
JgeStatus jge_texture_create(JgeDevice *device, const JgeTextureDesc *desc, JgeTexture **out);
/* Query immutable storage dimensions/format on the device owner. */
JgeStatus jge_texture_info(const JgeTexture *texture, JgeTextureDesc *out);
JgeStatus jge_texture_write(JgeTexture *texture, JgeRect region, const void *data,
                           size_t bytes, uint32_t row_bytes);
/* Explicit synchronous readback for captures and export. Normal drawing and
   presentation do not download pixels. Bytes have the texture's own format. */
JgeStatus jge_texture_read(const JgeTexture *texture, JgeRect region, void *data,
                          size_t bytes, uint32_t row_bytes);
JgeStatus jge_texture_destroy(JgeTexture *texture);

typedef uint32_t JgeShaderFormat;
enum { JGE_SHADER_DXBC = 1 };

typedef struct JgeShaderCode {
    const void *data;
    size_t bytes;
    JgeShaderFormat format;
} JgeShaderCode;

typedef uint32_t JgeVertexFormat;
enum { JGE_VERTEX_FLOAT2 = 1, JGE_VERTEX_FLOAT4, JGE_VERTEX_UNORM8X4 };

typedef struct JgeVertexAttribute {
    uint32_t offset;
    JgeVertexFormat format;
} JgeVertexAttribute;

typedef uint32_t JgeBlendMode;
enum {
    JGE_BLEND_REPLACE = 0,
    JGE_BLEND_PREMULTIPLIED,
    JGE_BLEND_LCD, /* RGB source-1 coverage, with destination alpha preserved. */
    JGE_BLEND_INVERT /* Invert destination RGB with an opaque white source. */
};

typedef uint32_t JgeFilter;
enum { JGE_FILTER_NEAREST = 0, JGE_FILTER_LINEAR, JGE_FILTER_LINEAR_REPEAT_X, JGE_FILTER_LINEAR_MIRROR_X };

/* Triangle lists with one vertex stream. DXBC inputs use ATTR0, ATTR1, etc.
   The fragment stage may sample texture t0 with sampler s0. Surfaces are BGRA8
   UNORM. Offscreen passes can also draw into RGBA8 and R8 textures.
   Premultiplied blending expects premultiplied shader output.
   LCD shaders output premultiplied RGB at SV_Target0 and RGB coverage at
   SV_Target1. Use these draws on an opaque destination with a known pixel geometry.
   Create pipelines from trusted application shader bytecode. */
typedef struct JgePipelineDesc {
    uint32_t size;
    uint32_t abi_version;
    JgeShaderCode vertex, fragment;
    const JgeVertexAttribute *attributes;
    uint32_t attribute_count, stride;
    JgeBlendMode blend;
    JgeFilter filter;
} JgePipelineDesc;

JgeStatus jge_pipeline_create(JgeDevice *device, const JgePipelineDesc *desc, JgePipeline **out);
JgeStatus jge_pipeline_destroy(JgePipeline *pipeline);

typedef struct JgeDraw {
    const JgePipeline *pipeline;
    const JgeTexture *texture; /* Optional for shaders that do not sample. */
    uint32_t first_vertex, vertex_count;
    JgeRect clip; /* Nonempty, in bounds, physical pixels from the top left. */
    /* Optional data bound at b1 in both stages for this draw only (the pass
       data stays at b0). A multiple of 16 bytes, at most 4096, consumed
       synchronously like the pass. Leave zero for ordinary draws. */
    const void *parameters;
    uint32_t parameter_bytes;
} JgeDraw;

typedef struct JgeRenderPass {
    uint32_t size;
    uint32_t abi_version;
    const JgeVertexBuffer *vertices;
    const JgeDraw *draws;
    uint32_t draw_count;
    JgeColor clear;
    /* Optional data bound at b0 in both stages for the whole pass. Use a
       multiple of 16 bytes, at most 4096. The bytes are consumed synchronously. */
    const void *parameters;
    uint32_t parameter_bytes;
} JgeRenderPass;

/* Poll and reserve capacity before updating resources. Device must own the
   surface. Present consumes the permit. */
JgeStatus jge_surface_ready(JgeSurface *surface, const JgeDevice *device);
/* Current allocated physical extent. Both dimensions are zero when suspended. */
JgeStatus jge_surface_size(const JgeSurface *surface, uint32_t *width, uint32_t *height);

/* Validate the pass, acquire frame capacity, clear the surface and draw in
   list order. The pass consumes caller arrays during this call. Keep handles
   live through the call. A successful pass prepares a frame for present. */
JgeStatus jge_surface_render(JgeSurface *surface, const JgeRenderPass *pass);

/* Reusable marker for commands already recorded on the device owner thread.
   Status polls without forcing submission or waiting. A pending marker cannot
   be signaled again. Present submits ordinary frames. Call device_submit when
   submitting work without a subsequent present, then poll at a later time. */
JgeStatus jge_completion_create(JgeDevice *device, JgeCompletion **out);
JgeStatus jge_completion_signal(JgeCompletion *completion);
JgeStatus jge_completion_status(JgeCompletion *completion);
JgeStatus jge_completion_destroy(JgeCompletion *completion);
JgeStatus jge_device_submit(JgeDevice *device);

/* JGE offscreen composition. */
typedef uint32_t JgeLoadOp;
enum { JGE_LOAD_CLEAR = 0, JGE_LOAD_PRESERVE };

/* Create one sampled, renderable image with no additional backing copy.
   Supports R8 coverage and BGRA8/RGBA8 premultiplied color, one mip, physical pixels.
   Storage counts in texture_bytes and the device resource limit. Contents are
   undefined until cleared, written or drawn. Destroy with jge_texture_destroy.
   Existing sampled-only textures cannot become targets implicitly. */
JgeStatus jge_target_create(JgeDevice *device, const JgeTextureDesc *desc, JgeTexture **out);

/* Execute an ordered offscreen pass on the device owner. CLEAR initializes the
   entire image; PRESERVE keeps existing pixels and ignores pass.clear. Results
   are stored for subsequent passes and sampling. Reject target feedback before
   modifying any pixels. Arrays and handles obey jge_surface_render's synchronous
   lifetime contract. No swapchain permit or presentation is involved; submit
   explicitly when this work will not be followed by a surface present. */
JgeStatus jge_target_render(JgeTexture *target, const JgeRenderPass *pass, JgeLoadOp load);

/* JGE Direct3D 11 interop. */
struct ID3D11Device;
struct ID3D11DeviceContext;
struct IDXGIFactory2;
struct ID3D11Texture2D;
struct ID3D11ShaderResourceView;
struct ID3D11RenderTargetView;

typedef struct JgeD3D11Interop {
    uint32_t size;
    uint32_t abi_version;
    struct ID3D11Device *device;
    struct ID3D11DeviceContext *context;
    struct IDXGIFactory2 *factory;
} JgeD3D11Interop;

/* Borrow native handles while retaining the JGE device. Keep context and DXGI
   calls on the owner thread. Finish external drawing batches before calling
   back into JGE. External drawing must set its own context state. Interop
   resources have their own lifetimes and accounting. */
JgeStatus jge_d3d11_interop(const JgeDevice *device, JgeD3D11Interop *out);

typedef struct JgeD3D11TextureInterop {
    uint32_t size, abi_version;
    struct ID3D11Texture2D *texture;
    struct ID3D11ShaderResourceView *sample_view;
    struct ID3D11RenderTargetView *target_view; /* NULL for sampled-only images. */
} JgeD3D11TextureInterop;

/* Borrow the existing image, with no allocation, copy or AddRef. Keep its JGE
   handle live and external work on the same device owner. Finish external batches
   and unbind their views before JGE draws. Do not resize/release these borrowed
   interfaces. A compatible DXGI surface can be used by a Direct2D adapter.
   The backing image remains part of JGE's texture accounting. */
JgeStatus jge_d3d11_texture_interop(const JgeTexture *texture, JgeD3D11TextureInterop *out);

/* JGE presentation on Win32. */
enum {
    /* Present through DirectComposition with premultiplied alpha, so window
       pixels may be translucent over a system backdrop (Mica, Acrylic). The
       window must be created with WS_EX_NOREDIRECTIONBITMAP. */
    JGE_WIN32_SURFACE_TRANSPARENT = 1
};
typedef struct JgeWin32SurfaceDesc {
    uint32_t size;
    uint32_t abi_version;
    void *hwnd;
    uint32_t width;
    uint32_t height;
    uint32_t flags; /* JGE_WIN32_SURFACE_*; absent in descriptors that end at height. */
} JgeWin32SurfaceDesc;

/* Borrow a live HWND in the current process until surface destruction. The
   host must give JGE sole presentation ownership for this window. Window alpha
   is ignored unless the surface is transparent. The host supplies pixel sizes
   on resize. */
JgeStatus jge_win32_surface_create(JgeDevice *device, const JgeWin32SurfaceDesc *desc,
                                  JgeSurface **out);

/* Every JGE window surface on a UI thread presents through one
   DirectComposition tree (an IDCompositionDesktopDevice) mirroring the HWND
   tree. Content that renders on its own joins that tree on the same thread:
   - content: an IDCompositionSurface or composition swap chain (IUnknown *)
     shown in `hwnd`'s client area beneath its child windows; NULL removes it.
   - overlay: an IDCompositionVisual made with jge_win32_composition_device(),
     shown above `hwnd`'s child windows; NULL removes it.
   The tree follows the HWND's position, clip, visibility and z-order. Call
   jge_win32_composition_commit() after updating overlay surfaces. */
void *jge_win32_composition_device(void);
JgeStatus jge_win32_composition_content(void *hwnd, void *content);
JgeStatus jge_win32_composition_overlay(void *hwnd, void *visual);
void jge_win32_composition_commit(void);
/* Fill the surface's top-level window with one colour (0xRRGGBBAA, alpha
   ignored) beneath everything presented in it. Area a window gains before
   its content presents (a resize, a pane opening) shows this colour instead
   of whatever is behind the window. The last call per window wins. */
JgeStatus jge_win32_surface_backdrop(JgeSurface *surface, uint32_t rgba);

/* JUI declarative views and native application services. */
#define JUI_ABI_VERSION 1u

typedef struct JuiCanvas JuiCanvas;
typedef void (*JuiCanvasFrame)(void *state);

/* Attach a dedicated drawing child to a live parent HWND on the calling UI
   thread. The child passes native input through to the host. The host owns its
   parent HWND. The drawing device and surface open at the first nonzero
   resize. Active canvases share a device on their owner thread. */
JgeStatus jui_win32_canvas_create(void *parent, JuiCanvas **out);
JgeStatus jui_canvas_destroy(JuiCanvas *canvas);
/* Coalesce a frame callback on the owner thread. A zero delay can advance
   an explicitly delayed callback. Destroying the canvas cancels the wake. */
JgeStatus jui_canvas_queue_frame(JuiCanvas *canvas, JuiCanvasFrame frame, void *state, uint32_t delay_ms);
/* Retry the last queued callback after JGE_NOT_READY. GPU backpressure wakes
   on the surface's presentation signal. A pending wake coalesces new damage. */
JgeStatus jui_canvas_retry_frame(JuiCanvas *canvas);
/* The device is borrowed after the first nonzero resize. */
JgeDevice *jui_canvas_device(const JuiCanvas *canvas);
JgeStatus jui_canvas_resize(JuiCanvas *canvas, uint32_t width, uint32_t height);
JgeStatus jui_canvas_ready(JuiCanvas *canvas);
JgeStatus jui_canvas_render(JuiCanvas *canvas, const JgeRenderPass *pass);
JgeStatus jui_canvas_present(JuiCanvas *canvas);

typedef void (*JuiView)(void);
typedef void (*JuiClick)(void);

/* Native input events. The window owner supplies focus, capture and event
   routing. Coordinates are in physical client pixels. Text and IME events
   borrow UTF-8 bytes through the synchronous sink call. */
typedef uint32_t JuiInputKind;
enum {
    JUI_INPUT_KEY_DOWN = 1, JUI_INPUT_KEY_UP, JUI_INPUT_TEXT,
    JUI_INPUT_COMPOSITION_START, JUI_INPUT_COMPOSITION_UPDATE, JUI_INPUT_COMPOSITION_END,
    JUI_INPUT_POINTER_MOVE, JUI_INPUT_POINTER_DOWN, JUI_INPUT_POINTER_UP,
    JUI_INPUT_POINTER_DOUBLE_CLICK, JUI_INPUT_POINTER_ENTER, JUI_INPUT_POINTER_LEAVE,
    JUI_INPUT_WHEEL, JUI_INPUT_CAPTURE_LOST, JUI_INPUT_CANCEL,
    JUI_INPUT_FOCUS_IN, JUI_INPUT_FOCUS_OUT, JUI_INPUT_CONTEXT_MENU
};
enum {
    JUI_MOD_SHIFT = 1, JUI_MOD_CONTROL = 2, JUI_MOD_ALT = 4, JUI_MOD_META = 8, JUI_MOD_ALT_GRAPH = 16,
    JUI_KEY_EXTENDED = 1, JUI_KEY_REPEAT = 2, JUI_KEY_SYSTEM = 4, JUI_KEY_TEXT = 8
};
/* Common virtual keys. Use ASCII uppercase letters and digits for their keys. */
enum {
    JUI_KEY_BACKSPACE = 0x08, JUI_KEY_TAB = 0x09, JUI_KEY_ENTER = 0x0d,
    JUI_KEY_SHIFT = 0x10, JUI_KEY_CONTROL = 0x11, JUI_KEY_ALT = 0x12,
    JUI_KEY_ESCAPE = 0x1b, JUI_KEY_SPACE = 0x20,
    JUI_KEY_PAGE_UP = 0x21, JUI_KEY_PAGE_DOWN = 0x22, JUI_KEY_END = 0x23, JUI_KEY_HOME = 0x24,
    JUI_KEY_LEFT = 0x25, JUI_KEY_UP_ARROW = 0x26, JUI_KEY_RIGHT = 0x27, JUI_KEY_DOWN_ARROW = 0x28,
    JUI_KEY_INSERT = 0x2d, JUI_KEY_DELETE = 0x2e, JUI_KEY_LEFT_META = 0x5b, JUI_KEY_RIGHT_META = 0x5c,
    JUI_KEY_NUMPAD_0 = 0x60, JUI_KEY_NUMPAD_9 = 0x69,
    JUI_KEY_F1 = 0x70, JUI_KEY_F24 = 0x87
};
enum { JUI_POINTER_MOUSE = 1, JUI_POINTER_TOUCH, JUI_POINTER_PEN };
enum { JUI_POINTER_PRIMARY = 1, JUI_POINTER_IN_RANGE = 2, JUI_POINTER_IN_CONTACT = 4, JUI_POINTER_KEYBOARD_MENU = 8 };
enum {
    JUI_BUTTON_LEFT = 1, JUI_BUTTON_RIGHT = 2, JUI_BUTTON_MIDDLE = 4,
    JUI_BUTTON_BACK = 8, JUI_BUTTON_FORWARD = 16
};
typedef struct JuiInputKey {
    uint32_t key, scan_code, repeat_count, flags; /* Win32 key and scan code. */
    const char *utf8; /* Optional logical key from the active keyboard layout. */
    uint32_t bytes;
} JuiInputKey;
typedef struct JuiInputPointer {
    uint32_t device, id, button, buttons, flags;
    int32_t x, y;
    float wheel_x, wheel_y; /* Wheel detents, including fractional deltas. */
    float pressure;         /* Normalized pressure, or -1 if unavailable. */
} JuiInputPointer;
typedef struct JuiInputText {
    const char *utf8;
    size_t bytes, caret;    /* Composition caret as a UTF-8 byte offset. */
    size_t target_start, target_end; /* Half-open UTF-8 span of the active IME clause. */
    uint32_t repeat_count;  /* Keyboard repeats in one native message. */
} JuiInputText;
typedef struct JuiInputEvent {
    JuiInputKind kind;
    uint32_t modifiers;
    union {
        JuiInputKey key;
        JuiInputPointer pointer;
        JuiInputText text;
    } data;
} JuiInputEvent;
typedef bool (*JuiInputSink)(void *context, const JuiInputEvent *event);

enum { JUI_INPUT_TEXT_OFF = 0, JUI_INPUT_SYSTEM_IME, JUI_INPUT_INLINE_IME };
typedef struct JuiWin32Input {
    uint32_t size, abi_version;
    uint32_t text_mode;
    uint16_t pending_surrogate; /* Dispatcher state. Initialize to zero. */
    bool composing, tracking_mouse; /* Dispatcher state. Initialize to false. */
    bool logical_keys; /* Resolve printable keys without consuming text. */
} JuiWin32Input;
/* Forward a native message from the HWND owner thread. True means use the
   returned window-procedure result. Otherwise forward to the existing host
   procedure. Keep the input and its window alive through callbacks. Modern
   pointer events have a nonzero ID. Use default processing for devices the
   host leaves to Windows' mouse promotion. */
bool jui_win32_input_message(JuiWin32Input *input, void *window, uint32_t message,
                            uintptr_t word, intptr_t parameter, JuiInputSink sink,
                            void *context, intptr_t *result);
/* Update the system composition and candidate position from a client-pixel
   caret rectangle. Hosts can call this during a composition or a caret move. */
bool jui_win32_input_caret(void *window, int32_t x, int32_t y, int32_t width, int32_t height);

/* Attach native input to a host-owned HWND on its window thread. Unhandled
   messages continue to the host window procedure. Bind the focused HWND for
   keys and the content HWND for pointer input, or select both on one HWND. */
typedef struct JuiInputPort JuiInputPort;
typedef bool (*JuiInputPortSink)(void *, JuiInputPort *, const JuiInputEvent *);
enum { JUI_PORT_KEYS = 1, JUI_PORT_POINTER = 2, JUI_PORT_IBEAM = 4, JUI_PORT_SYSTEM_TEXT = 8,
       JUI_PORT_LOGICAL_KEYS = 16 };
typedef uint32_t JuiCursor;
enum { JUI_CURSOR_DEFAULT, JUI_CURSOR_ARROW, JUI_CURSOR_IBEAM, JUI_CURSOR_HAND, JUI_CURSOR_MOVE,
       JUI_CURSOR_RESIZE_VERTICAL, JUI_CURSOR_RESIZE_HORIZONTAL, JUI_CURSOR_CROSSHAIR,
       JUI_CURSOR_WAIT, JUI_CURSOR_PROGRESS, JUI_CURSOR_NOT_ALLOWED, JUI_CURSOR_GRAB,
       JUI_CURSOR_GRABBING, JUI_CURSOR_HELP, JUI_CURSOR_HIDDEN, JUI_CURSOR_RESIZE_NE_SW,
       JUI_CURSOR_RESIZE_NW_SE, JUI_CURSOR_SPLIT_HORIZONTAL, JUI_CURSOR_SPLIT_VERTICAL };
typedef struct JuiInputPortDesc {
    uint32_t size, abi_version;
    void *window;
    JuiInputPortSink sink;
    void *context;
    uint32_t flags, text_mode;
} JuiInputPortDesc;
JgeStatus jui_win32_input_bind(const JuiInputPortDesc *desc, JuiInputPort **out);
void jui_input_unbind(JuiInputPort *port);
bool jui_input_capture(JuiInputPort *port, bool enabled);
/* One lazy native tooltip for the current hover region. Coordinates and the
   hit rectangle are client pixels. Supply a null handle on first use. The text
   is copied, and the OS supplies hover timing. Use only on the owner thread. */
typedef struct JuiTooltip JuiTooltip;
JgeStatus jui_win32_tooltip_set(void *owner, JuiTooltip **, const char *utf8,
                               JgeRect region, int32_t pointer_x, int32_t pointer_y);
void jui_tooltip_hide(JuiTooltip *);
void jui_tooltip_destroy(JuiTooltip *);
/* Owner-thread one-shot for UI actions. Rearming replaces the pending call.
   Closing the native owner cancels it. Destroy the handle with its client. */
typedef struct JuiTimer JuiTimer;
JgeStatus jui_win32_after(void *owner, JuiTimer **, uint32_t delay_ms, void (*callback)(void *), void *state);
bool jui_timer_pending(const JuiTimer *);
void jui_timer_cancel(JuiTimer *);
void jui_timer_destroy(JuiTimer *);

/* A message-only window for callbacks from native workers. Create, close and
   access its HWND on the owner thread. Workers retain the queue until they
   finish posting. A successful post owns state and disposes it after delivery
   or closure. Failed posts leave ownership with the caller. */
typedef struct JuiDispatch JuiDispatch;
typedef void (*JuiDispatchTask)(void *);
JgeStatus jui_win32_dispatch_create(JuiDispatch **out);
JuiDispatch *jui_dispatch_retain(JuiDispatch *);
void jui_dispatch_release(JuiDispatch *);
void jui_dispatch_close(JuiDispatch *);
void *jui_win32_dispatch_window(const JuiDispatch *);
JgeStatus jui_dispatch_post(JuiDispatch *, JuiDispatchTask run, void *state, JuiDispatchTask dispose);

/* One-shot Win32 wait, delivered on the dispatcher's thread. Create, arm,
   inspect and destroy on that thread. A handle is borrowed until delivery or
   cancellation returns. Rearming cancels pending delivery of the old arm. */
typedef struct JuiHandleWait JuiHandleWait;
JgeStatus jui_win32_wait_create(JuiDispatch *, JuiDispatchTask, void *state, JuiHandleWait **out);
JgeStatus jui_win32_wait_arm(JuiHandleWait *, void *handle);
bool jui_handle_wait_pending(const JuiHandleWait *);
void jui_handle_wait_cancel(JuiHandleWait *);
void jui_handle_wait_destroy(JuiHandleWait *);

/* Windows desktop preferences and connected input capabilities. */
typedef struct JuiSystemMedia {
    uint32_t touch_points;
    bool dark, reduced_motion, high_contrast, fine_pointer;
} JuiSystemMedia;
bool jui_system_reduced_motion(void);
JuiSystemMedia jui_system_media(void);

/* Watches a directory on the dispatcher's window thread. A callback borrows
   the changed paths relative to that directory, in UTF-8. An overflow asks
   the client to recheck the directory. Close the watch on the owner thread. */
typedef struct JuiDirectoryWatch JuiDirectoryWatch;
typedef struct JuiDirectoryChange {
    const char *path;
    size_t length;
} JuiDirectoryChange;
typedef void (*JuiDirectoryChanged)(void *, const JuiDirectoryChange *, size_t count, bool overflow);
typedef struct JuiDirectoryWatchDesc {
    uint32_t size, abi_version;
    JuiDispatch *dispatch;
    const char *path;
    JuiDirectoryChanged changed;
    void *state;
    bool recursive;
} JuiDirectoryWatchDesc;
JgeStatus jui_directory_watch(const JuiDirectoryWatchDesc *, JuiDirectoryWatch **out);
bool jui_directory_watch_active(JuiDirectoryWatch *);
void jui_directory_watch_destroy(JuiDirectoryWatch *);

/* Persistent application settings: one typed key/value store per file.
   Keys are UTF-8 paths such as "layout/width" (at most 512 bytes); values are
   a flag, a 64-bit number, UTF-8 text or bytes (at most 1 MiB each, 16 MiB per
   file). The store lives in memory. Changes reach disk on a background
   thread, coalesced, through an atomic file replacement. Every call is
   thread-safe. A missing or unreadable file opens empty. Close flushes. */
typedef struct JuiSettings JuiSettings;
typedef enum JuiSettingKind {
    JUI_SETTING_NONE, JUI_SETTING_FLAG, JUI_SETTING_NUMBER, JUI_SETTING_TEXT, JUI_SETTING_BYTES
} JuiSettingKind;
JgeStatus jui_settings_open(const char *utf8_path, JuiSettings **out);
void jui_settings_close(JuiSettings *);
/* Writes pending changes now; false when the file could not be replaced. */
bool jui_settings_flush(JuiSettings *);
JuiSettingKind jui_settings_kind(JuiSettings *, const char *key, size_t key_bytes);
/* Text "true"/"1" and nonzero numbers read as true. */
bool jui_settings_flag(JuiSettings *, const char *key, size_t key_bytes, bool fallback);
int64_t jui_settings_number(JuiSettings *, const char *key, size_t key_bytes, int64_t fallback);
/* Copies a text or bytes value; returns its full size. Pass a null output
   to query the size. Returns 0 for a missing key or another kind. */
size_t jui_settings_read(JuiSettings *, const char *key, size_t key_bytes, void *out, size_t capacity);
void jui_settings_set_flag(JuiSettings *, const char *key, size_t key_bytes, bool value);
void jui_settings_set_number(JuiSettings *, const char *key, size_t key_bytes, int64_t value);
void jui_settings_set_text(JuiSettings *, const char *key, size_t key_bytes, const char *utf8, size_t bytes);
void jui_settings_set_bytes(JuiSettings *, const char *key, size_t key_bytes, const void *data, size_t bytes);
void jui_settings_remove(JuiSettings *, const char *key, size_t key_bytes);
/* Removes the key and every key below "prefix/". */
void jui_settings_remove_group(JuiSettings *, const char *prefix, size_t prefix_bytes);
/* Bounded, UTF-8 JSON for external file formats and protocols. */
typedef enum JuiJsonStatus {
    JUI_JSON_OK, JUI_JSON_INVALID_ARGUMENT, JUI_JSON_SYNTAX, JUI_JSON_ENCODING,
    JUI_JSON_LIMIT, JUI_JSON_STATE, JUI_JSON_SINK_ERROR
} JuiJsonStatus;
typedef enum JuiJsonKind {
    JUI_JSON_MISSING, JUI_JSON_NULL, JUI_JSON_BOOLEAN, JUI_JSON_NUMBER,
    JUI_JSON_STRING, JUI_JSON_ARRAY, JUI_JSON_OBJECT
} JuiJsonKind;
#define JUI_JSON_MAX_DEPTH 64u
enum { JUI_JSON_ALLOW_COMMENTS = 1, JUI_JSON_ALLOW_TRAILING_COMMAS = 2 };
typedef struct JuiJsonLimits {
    size_t max_bytes;       /* Zero uses 8 MiB. */
    uint32_t max_depth;     /* Zero uses 64. Maximum is JUI_JSON_MAX_DEPTH. */
    uint32_t flags;         /* Zero requires standard JSON. */
} JuiJsonLimits;

/* Borrowed spans. Keep the original input unchanged and alive while using
   values or iterators. Initialize spans only through the reader and iterator. */
typedef struct JuiJsonValue {
    const char *utf8;
    size_t bytes;
    JuiJsonKind kind;
    uint32_t flags;
} JuiJsonValue;
typedef struct JuiJsonIterator {
    JuiJsonValue container;
    size_t offset;
} JuiJsonIterator;

/* Validate one entire value, including all descendants. If validation fails,
   out is empty and error_offset (optional) identifies the failing byte. */
JuiJsonStatus jui_json_read(const char *utf8, size_t bytes, JuiJsonLimits limits,
                           JuiJsonValue *out, size_t *error_offset);
bool jui_json_iterate(JuiJsonValue, JuiJsonIterator *out);
/* Arrays return an empty key. Pass NULL for key when it is not needed. */
bool jui_json_next(JuiJsonIterator *, JuiJsonValue *key, JuiJsonValue *out);
/* Member names are compared as decoded UTF-8. Lookup returns the last match. */
bool jui_json_find(JuiJsonValue object, const char *key, size_t bytes, JuiJsonValue *out);
/* Query decoded byte count with a null buffer. A short buffer is unchanged.
   Output is counted UTF-8, can contain NUL, and has no appended terminator.
   The output buffer must not overlap the borrowed input. */
bool jui_json_string(JuiJsonValue, char *out, size_t capacity, size_t *bytes);
bool jui_json_bool(JuiJsonValue, bool *out);
bool jui_json_i64(JuiJsonValue, int64_t *out);
bool jui_json_u64(JuiJsonValue, uint64_t *out);
bool jui_json_f64(JuiJsonValue, double *out);

/* Supply a sink that consumes each counted chunk synchronously. Its limits
   use bytes and depth. Set the reader-only flags to zero. The first
   error latches. Use output only after jui_json_finish returns JUI_JSON_OK. */
typedef bool (*JuiJsonSink)(void *context, const char *utf8, size_t bytes);
typedef struct JuiJsonWriter {
    JuiJsonSink sink;
    void *context;
    size_t bytes, max_bytes;
    uint32_t depth, max_depth;
    JuiJsonStatus status;
    bool root_written, finished;
    uint8_t stack[JUI_JSON_MAX_DEPTH];
} JuiJsonWriter;
JuiJsonStatus jui_json_writer_init(JuiJsonWriter *, JuiJsonSink, void *context, JuiJsonLimits);
bool jui_json_begin(JuiJsonWriter *, JuiJsonKind container);
bool jui_json_end(JuiJsonWriter *);
bool jui_json_key(JuiJsonWriter *, const char *utf8, size_t bytes);
bool jui_json_write_string(JuiJsonWriter *, const char *utf8, size_t bytes);
bool jui_json_write_bool(JuiJsonWriter *, bool);
bool jui_json_write_i64(JuiJsonWriter *, int64_t);
bool jui_json_write_u64(JuiJsonWriter *, uint64_t);
bool jui_json_write_f64(JuiJsonWriter *, double);
bool jui_json_write_null(JuiJsonWriter *);
JuiJsonStatus jui_json_finish(JuiJsonWriter *);

/* Assign a system cursor to the pointer port. DEFAULT clears the override. */
bool jui_input_cursor(JuiInputPort *port, JuiCursor cursor);
bool jui_input_caret(JuiInputPort *port, int32_t x, int32_t y, int32_t width, int32_t height);
bool jui_input_focus(JuiInputPort *port);
bool jui_input_focused(const JuiInputPort *port);
bool jui_input_cancel_composition(JuiInputPort *port);
/* Read the system wheel preference. A negative result means one page. */
int jui_input_wheel_units(bool horizontal);

/* Describe virtual controls on a custom canvas in physical client pixels.
   Child zero describes the canvas. Children 1..count follow navigation order.
   Names remain valid until the next callback. Read callbacks are synchronous
   on the window thread. Queue actions that could destroy or rebuild the view. */
typedef struct JuiAccessiblePort JuiAccessiblePort;
enum { JUI_ACCESS_PANE, JUI_ACCESS_TAB, JUI_ACCESS_BUTTON, JUI_ACCESS_SCROLLBAR, JUI_ACCESS_TEXT, JUI_ACCESS_TREE_ITEM };
enum {
    JUI_ACCESS_FOCUSABLE = 1, JUI_ACCESS_FOCUSED = 2, JUI_ACCESS_SELECTED = 4,
    JUI_ACCESS_UNAVAILABLE = 8, JUI_ACCESS_HIDDEN = 16, JUI_ACCESS_CHECKED = 32,
    JUI_ACCESS_ACTIONABLE = 64, JUI_ACCESS_EXPANDED = 128, JUI_ACCESS_COLLAPSED = 256
};
enum { JUI_ACCESS_ACTIVATE, JUI_ACCESS_FOCUS };
enum { JUI_ACCESS_STRUCTURE, JUI_ACCESS_FOCUS_CHANGED, JUI_ACCESS_VALUE_CHANGED };
typedef struct JuiAccessibleItem {
    const char *name;
    uint32_t role, flags;
    JgeRect rect;
} JuiAccessibleItem;
typedef bool (*JuiAccessibleText)(void *, const char *utf8, size_t bytes);
typedef struct JuiAccessibleDesc {
    uint32_t size, abi_version;
    void *window, *context;
    uint32_t (*count)(void *);
    bool (*read)(void *, uint32_t child, JuiAccessibleItem *);
    bool (*action)(void *, uint32_t child, uint32_t action);
    bool (*value)(void *, uint32_t child, JuiAccessibleText, void *sink);
} JuiAccessibleDesc;
JgeStatus jui_win32_accessibility_bind(const JuiAccessibleDesc *, JuiAccessiblePort **);
void jui_accessibility_unbind(JuiAccessiblePort *);
/* Call with coherent state. Notifications are delivered after this call. */
void jui_accessibility_changed(JuiAccessiblePort *, uint32_t event, uint32_t child);

/* A zero-initialized scrollbar model for a custom-drawn view. Value, maximum
   and page use caller units. Geometry and pointer offsets share the track's
   coordinate space. The caller paints the track and honors capture changes. */
typedef struct JuiScrollBar {
    int32_t value, maximum, page;
    int32_t track, minimum_thumb;
    double grab; /* Private drag state. */
    bool hovered, dragging;
} JuiScrollBar;
enum {
    JUI_SCROLL_HANDLED = 1, JUI_SCROLL_CHANGED = 2, JUI_SCROLL_REDRAW = 4,
    JUI_SCROLL_CAPTURE = 8, JUI_SCROLL_RELEASE = 16
};
void jui_scrollbar_range(JuiScrollBar *bar, int32_t maximum, int32_t page, int32_t track, int32_t minimum_thumb);
bool jui_scrollbar_value(JuiScrollBar *bar, int64_t value);
void jui_scrollbar_thumb(const JuiScrollBar *bar, float *start, float *length);
uint32_t jui_scrollbar_pointer(JuiScrollBar *bar, JuiInputKind kind, int32_t offset, bool inside, uint32_t button);

/* Split an axis in logical pixels. Keep one entry per child in display order.
   preferred is its saved share. A collapsible child with preferred zero stays
   closed across resizes. Layout writes offset and extent without allocating. */
typedef struct JuiSplitItem {
    int32_t preferred, minimum, offset, extent;
    bool collapsible;
} JuiSplitItem;
void jui_split_layout(JuiSplitItem *, size_t count, int32_t available, int32_t gap);
/* Layout two panes with a fixed preferred extent for one pane. Bit 0/1 of
   hidden identifies an explicitly hidden pane. The preferred extent is kept
   so it can be restored after a temporary shortage of space. */
void jui_split_layout_pinned(JuiSplitItem *, int32_t available, int32_t gap,
                             uint32_t pinned, int32_t maximum, uint32_t hidden);
/* A divider is identified by the child after it, starting at one. */
size_t jui_split_hit(const JuiSplitItem *, size_t count, int32_t coordinate);
bool jui_split_move(JuiSplitItem *, size_t count, size_t divider, int32_t delta);

typedef bool (*JuiClipboardTextSink)(void *context, const char *utf8, size_t bytes);
/* Unicode text clipboard. Read returns UTF-8 with LF line separators and
   calls the sink after closing the clipboard. The byte limit bounds paste.
   Single-line reads stop at the first control character. */
bool jui_clipboard_has_text(void);
int jui_clipboard_read_text(void *owner, size_t max_bytes, bool single_line,
                            JuiClipboardTextSink sink, void *context);
/* A zero-length value publishes empty Unicode text. */
int jui_clipboard_write_text(void *owner, const char *utf8, size_t bytes);

typedef bool (*JuiClipboardFilesSink)(void *context, const char *const *paths, size_t count,
                                     bool cut, uint32_t sequence);
/* Shell file clipboard. Paths borrow UTF-8 storage for the sink call, made
   after closing the clipboard. A nonzero expected sequence only replaces
   that snapshot. An empty replacement is allowed for a matching sequence. */
bool jui_clipboard_has_files(void);
int jui_clipboard_read_files(void *owner, JuiClipboardFilesSink sink, void *context);
int jui_clipboard_write_files(void *owner, const char *const *paths, size_t count,
                             bool cut, uint32_t expected_sequence);

/* Windows OLE drag and drop. The callback returns one offered action or NONE.
   Positions use physical pixels, with logical_x/y in 96-DPI client units.
   The borrowed data, and any results from its readers, are
   valid only during the callback. Register/destroy on the same thread.
   For a target-owned file move, return JUI_DRAG_MOVE | JUI_DRAG_TARGET_MOVES
   from DROP to tell the Shell to leave source files to the target. */
enum { JUI_DRAG_NONE = 0, JUI_DRAG_COPY = 1, JUI_DRAG_MOVE = 2, JUI_DRAG_LINK = 4 };
enum { JUI_DRAG_TARGET_MOVES = 8 };
enum { JUI_DRAG_MAX_PATHS = 1024, JUI_DRAG_MAX_BYTES = 8 * 1024 * 1024 };
typedef enum JuiDragPhase { JUI_DRAG_ENTER, JUI_DRAG_OVER, JUI_DRAG_LEAVE, JUI_DRAG_DROP } JuiDragPhase;
typedef struct JuiDragData JuiDragData;
typedef struct JuiDropTarget JuiDropTarget;
typedef struct JuiDropEvent {
    JuiDragPhase phase;
    int32_t x, y;
    int32_t screen_x, screen_y;
    uint32_t modifiers, effects;
    const JuiDragData *data;
    int32_t logical_x, logical_y;
    void *window;
} JuiDropEvent;
typedef uint32_t (*JuiDropCallback)(void *state, const JuiDropEvent *);
typedef struct JuiDragFormat {
    const char *name; /* Registered Windows clipboard format, UTF-8. */
    const void *data;
    size_t bytes;
} JuiDragFormat;
typedef struct JuiDragSource {
    const char *const *paths; /* Absolute, NUL-terminated UTF-8 paths. */
    size_t path_count;
    const char *text;
    size_t text_bytes;
    const JuiDragFormat *formats;
    size_t format_count;
    uint32_t effects, preferred;
    const void *local_context; /* Same-thread data, never serialized. */
    const void *local_type;    /* Identity token for the local data type. */
} JuiDragSource;

JgeStatus jui_win32_drop_target(void *window, JuiDropCallback, void *state, JuiDropTarget **);
void jui_drop_target_destroy(JuiDropTarget *);
void *jui_drop_target_window(const JuiDropTarget *);
uint32_t jui_win32_drag(const JuiDragSource *); /* Synchronous left-button drag loop. */
bool jui_drag_has(const JuiDragData *, const char *format);
const char *const *jui_drag_paths(const JuiDragData *, size_t *count);
const char *jui_drag_text(const JuiDragData *, size_t *bytes);
const void *jui_drag_bytes(const JuiDragData *, const char *format, size_t *bytes);
uint32_t jui_drag_preferred(const JuiDragData *);
const void *jui_drag_local_context(const JuiDragData *, const void *type);

/* Unicode scalar categories for text input and navigation. ASCII uses no OS resources. */
enum { JUI_TEXT_OTHER, JUI_TEXT_LETTER, JUI_TEXT_NUMBER, JUI_TEXT_MARK };
unsigned jui_text_category(uint32_t scalar);
/* Return the length and byte offset of the borrowed text after trimming
   Unicode White_Space. Interior bytes and ill-formed UTF-8 are left intact. */
size_t jui_text_trim(const char *utf8, size_t bytes, size_t *offset);
/* Find the adjacent Unicode grapheme boundary in a borrowed, valid UTF-8 span.
   Start at a scalar boundary. A move beyond the span stops at its end. */
int jui_text_grapheme(const char *utf8, size_t bytes, size_t from, bool forward, size_t *boundary);

/* Optional defaults for one window. Leave any field NULL to use JUI's
   default. Colors use #RGB, #RGBA, #RRGGBB or #RRGGBBAA. */
typedef struct JuiTheme {
    const char *window_background;
    const char *button_background;
    const char *value_background;
    const char *text_color;
    const char *section_text_color;
    const char *disabled_text_color;
    const char *button_border_color;
    const char *focus_color;
} JuiTheme;

enum {
    JUI_OK = 0,
    JUI_INVALID_VIEW = 1,
    JUI_GPU_UNAVAILABLE = 2,
    JUI_PLATFORM_ERROR = 3
};

/* Optional trailing arguments: C++ callers may leave them out; C callers get
   the same through the shorthand macros at the end of this header. */
#ifdef __cplusplus
#define JUI_OPTIONAL(value) = value
#else
#define JUI_OPTIONAL(value)
#endif

/* ---- Windows ----------------------------------------------------------------
   The simplest program is a loop. Each pass declares what the window shows;
   jui_window sleeps until something happens (a click, a key, a resize) and
   returns false once the window is closed:

     int count = 0;
     while (jui_window("Counter")) {
         jui_textf("Count: %d", count);
         if (jui_button("Add one")) count++;
     }

   The first call opens the window. Code before the loop runs once (setup),
   code after it runs once the window is closed (cleanup). The title can
   change on any pass. Idle windows use no CPU. */
bool jui_window(const char *title);
/* Why the last window closed or failed to open: JUI_OK after a normal close,
   JUI_GPU_UNAVAILABLE when no Direct3D 11 device exists (also printed). */
int jui_window_status(void);

/* Callback style, for applications that keep the screen in a function:
   jui_run calls screen whenever the window needs a new declaration. */
int jui_run(const char *title, JuiView screen);
int jui_run_with_state(const char *title, JuiView screen, void *state);

/* ---- Content ----------------------------------------------------------------
   Call these inside the loop (or the screen function). Items stack from top
   to bottom. Labels are UTF-8 and copied. Every item takes an optional class
   list for JSS, written right on the item: jui_button("Save", "primary").
   The class word "disabled" also disables the control. */
/* A heading inside the window. */
void jui_title(const char *text, const char *classes JUI_OPTIONAL(NULL));
/* A plain text label. */
void jui_text(const char *text, const char *classes JUI_OPTIONAL(NULL));
/* Text formatted like printf: jui_textf("%d of %d done", done, total). */
void jui_textf(const char *format, ...);
/* Format a label for any control, like sprintf into a buffer JUI keeps until
   the next pass: jui_button(jui_format("Delete %d items", n)). */
const char *jui_format(const char *format, ...);
/* One line of read-only monospace text, such as a source excerpt. It does not
   wrap; the parent's clip bounds a long line. */
void jui_code(const char *text, const char *classes JUI_OPTIONAL(NULL));
/* A read-only display panel with large, right-aligned text. */
void jui_value(const char *text, const char *classes JUI_OPTIONAL(NULL));
/* A button. Returns true on the pass after it was clicked (mouse, keyboard or
   assistive technology):  if (jui_button("Save")) save(); */
bool jui_button(const char *label, const char *classes JUI_OPTIONAL(NULL));
/* Callback style: a button that calls on_click when used. NULL disables it.
   C++ can also write jui_button(label, on_click). */
void jui_button_callback(const char *label, JuiClick on_click);
/* A primary action and an independently actionable menu chevron. Both names
   are exposed to assistive technology. Pass NULL to disable either action. */
void jui_split_button(const char *label, JuiClick primary, const char *menu_name, JuiClick menu);
/* A checkbox that updates the supplied bool on activation. Keep that variable
   alive while the control is shown. NULL displays a disabled checkbox. */
bool jui_checkbox(const char *label, bool *checked, const char *classes JUI_OPTIONAL(NULL));
/* (Returns true on the pass after the user toggled it.) */
/* Edit a NUL-terminated, single-line UTF-8 buffer. The caller retains the
   buffer. Capacity includes the terminator and is capped at 64 KiB + 1. */
#define JUI_INPUT_MAX_BYTES 65536u
/* Returns true on the pass after the user edited it. In C, pass a char array
   and leave out the capacity: jui_input("Name", name). */
bool jui_input(const char *placeholder, char *text, size_t capacity, const char *classes JUI_OPTIONAL(NULL));
/* True right after Enter was pressed in the field declared just before:
     jui_input("New task", task);
     if (jui_submitted()) add(task); */
bool jui_submitted(void);
/* A password field: masked, no copy or cut, hidden from accessibility. */
bool jui_password(const char *placeholder, char *text, size_t capacity, const char *classes JUI_OPTIONAL(NULL));
/* Single-line secret entry. The view stores and paints mask characters, the
   field blocks clipboard copy and cut, and accessibility cannot read its
   value. The caller owns and is responsible for clearing the UTF-8 buffer. */
void jui_input_secret(const char *placeholder, char *text, size_t capacity); /* Older name of jui_password. */
/* Edit a NUL-terminated, multi-line UTF-8 buffer: lines end with '\n'. Enter
   inserts a line break, Up/Down move between lines, Home/End go to the line's
   ends (Ctrl: the text's), paste keeps lines ("\r\n" becomes '\n') and the
   wheel or caret scrolls the area. It opens about five lines tall and shares
   the input's caret, selection, IME, clipboard and editable-text MSAA role.
   Capacity includes the terminator and is capped at 64 KiB + 1. JSS element
   selector: text_area. jui_on_change reports edits; jui_on_submit does not
   apply. */
bool jui_text_area(const char *label, char *text, size_t capacity, const char *classes JUI_OPTIONAL(NULL));
/* A bounded, non-editable dropdown. Labels are copied, count is 1..256;
   selected is a caller-owned index or JUI_NO_SELECTION (shows the label as a
   placeholder) and must remain live while displayed. */
/* Returns true on the pass after the user picked an option. In C, pass the
   options array and leave out the count: jui_choice("Size", sizes, &size). */
bool jui_choice(const char *label, const char *const *options, uint32_t count, uint32_t *selected,
                const char *classes JUI_OPTIONAL(NULL));
enum { JUI_TAB_DISABLED = 1, JUI_TAB_CLOSABLE = 2, JUI_TABS_OVERFLOW = 1, JUI_TABS_COMPACT = 2 };
typedef struct JuiTabItem { const char *label; uint32_t flags; } JuiTabItem;
typedef void (*JuiTabClose)(void *state, uint32_t tab);
typedef void (*JuiTabMove)(void *state, uint32_t tab, uint32_t destination);
/* Optional per-tab decoration. SVG and text are copied on declaration.
   A zero tint uses the strip's ink. State describes the trailing glyph to AT. */
typedef struct JuiTabDecoration {
    const char *icon, *glyph, *detail, *state;
    uint32_t icon_bytes, glyph_bytes, icon_rgba, glyph_rgba;
} JuiTabDecoration;
typedef struct JuiTabsOptions {
    uint32_t size, abi_version, flags;
    JuiTabClose close;
    void *state;
    const JuiTabDecoration *decorations; /* Optional array of count entries. */
    JuiTabMove move; /* Optional drag-to-reorder callback. */
} JuiTabsOptions;
/* Copy up to 256 labels. Selection is caller-owned and can be JUI_NO_SELECTION.
   jui_on_change handles selection. A close callback can remove the tab on
   redeclaration. Middle-click also closes a closable item. With overflow
   enabled a menu exposes tabs outside the strip. Compact strips are 28 dp. */
bool jui_tabs(const char *label, const JuiTabItem *items, uint32_t count,
              uint32_t *selected, const JuiTabsOptions *options JUI_OPTIONAL(NULL));
/* Run a function after a checkbox, input or choice changes. */
void jui_on_change(JuiClick changed);
/* Run a field action on Enter while this input has focus. */
void jui_on_submit(JuiClick submitted);
/* Disable the preceding control without changing its binding or value. */
void jui_enabled(bool enabled);
/* Describe the preceding item in a hover tooltip and to assistive technology.
   The text is copied, at most 4095 bytes; NULL or an empty string removes it.
   Changing it alone does not relayout or repaint the window. */
void jui_tooltip(const char *text);
/* Draws SVG markup (at most JUI_LIST_ICON_MAX_BYTES) on the preceding button,
   before its label, tinted with the button's text color for one-color icons.
   JUI_ICON_ONLY draws the icon alone in a square button; the label stays the
   accessible name, so pair it with jui_tooltip. The markup is copied. */
enum { JUI_ICON_ONLY = 1 };
void jui_icon(const char *svg, size_t bytes, uint32_t flags);
/* Associate a compact application value with the preceding control's callback.
   jui_event_tag is valid only during its action/change callback. */
void jui_tag(uintptr_t tag);
uintptr_t jui_event_tag(void);
/* Virtual rows are borrowed through a model, not expanded into view nodes.
   read runs on the owner thread for visible or accessibility-requested rows;
   keep it fast and side-effect free. Returned UTF-8 spans live until the next model callback
   and contain at most 4095 bytes. revision changes whenever row data changes. */
enum { JUI_ROW_CHECKABLE=1, JUI_ROW_CHECKED=2, JUI_ROW_DISABLED=4, JUI_ROW_CURRENT=8, JUI_ROW_SEPARATOR=16 };
enum { JUI_LIST_SELECT=1, JUI_LIST_ACTIVATE, JUI_LIST_TOGGLE, JUI_LIST_COPY };
/* Menu lists use an inset highlight inside a transient surface. */
enum { JUI_LIST_MONOSPACE=1, JUI_LIST_MENU=2 };
#define JUI_NO_SELECTION UINT32_MAX
#define JUI_LIST_ICON_MAX_BYTES 16384u
/* Optional SVG markup and label are borrowed until the next model callback.
   JUI draws the icon as a square before the label, using a cached coverage
   mask. icon_rgba (0xRRGGBBAA) sets its tint. Zero uses the average painted
   color, intended for single-color SVGs. Disabled rows use disabled text ink. */
typedef struct JuiListRow {
    const char *text;
    uint32_t bytes, flags;
    const char *icon;
    uint32_t icon_bytes, icon_rgba;
    const char *tooltip; /* Optional counted help, including on disabled rows. */
    uint32_t tooltip_bytes;
} JuiListRow;
typedef struct JuiListModel {
    uint32_t size, abi_version, count;
    float row_height; /* Fixed logical row extent, 16..128. */
    uint64_t revision;
    void *state;
    int (*read)(void *state, uint32_t row, JuiListRow *out);
    void (*action)(void *state, uint32_t row, uint32_t action);
    uint32_t flags;
    float *horizontal_scroll; /* Optional logical offset; caller-owned. */
    float content_width; /* 0..65536 logical units; 0 disables horizontal scroll. */
} JuiListModel;
/* Copies model metadata; its callbacks/state, selected and scroll must remain
   live. count may be 0..4,194,304 (16,777,216 combined per view); selected is a row or JUI_NO_SELECTION.
   A list is one focus stop. Arrows/Page/Home/End select, Space/Enter activate,
   Ctrl+C requests COPY. Disabled rows may be inspected but not activated. */
void jui_list(const char *label, const JuiListModel *model, uint32_t *selected, float *scroll);
/* A searchable selector over borrowed labels. Only size, version, count,
   state and read are used. The backing collection must live until refresh;
   opening copies metadata and filters row identities without copying labels. */
void jui_choice_model(const char *label, const JuiListModel *model, uint32_t *selected);
void jui_searchable_choice(const char *label, const char *const *options, uint32_t count, uint32_t *selected);

enum { JUI_TREE_BRANCH = 1, JUI_TREE_EXPANDED = 2, JUI_TREE_DISABLED = 4,
       JUI_TREE_MARKED = 16, JUI_TREE_INACTIVE = 32, JUI_TREE_RENAMABLE = 64, JUI_TREE_REMOVABLE = 128 };
enum {
    JUI_TREE_SELECT = JUI_LIST_SELECT, JUI_TREE_ACTIVATE = JUI_LIST_ACTIVATE,
    JUI_TREE_EXPAND = 5, JUI_TREE_COLLAPSE, JUI_TREE_CONTEXT, JUI_TREE_COMMAND = 9, JUI_TREE_DELETE
};
enum { JUI_TREE_BEFORE = 1, JUI_TREE_INSIDE, JUI_TREE_AFTER };
/* icon and detail are optional and borrowed like text. icon is SVG markup
   drawn as a tinted square before the label, exactly as for JuiListRow
   (icon_rgba 0 uses the icon's own average colour). detail is a short span
   drawn after the label in the muted section ink, for a type or a count. */
typedef struct JuiTreeIcon {
    const char *svg;
    uint32_t bytes, rgba;
} JuiTreeIcon;
typedef struct JuiTreeStyle {
    uint32_t hover_rgba, selected_rgba, detail_rgba, selected_detail_rgba;
    float icon_size, detail_size, heading_size;
} JuiTreeStyle;
typedef struct JuiTreeRow {
    const char *text;
    uint32_t bytes, depth, parent, flags; /* parent is a previous visible row or JUI_NO_SELECTION. */
    const char *icon;
    uint32_t icon_bytes, icon_rgba;
    const char *detail;
    uint32_t detail_bytes;
    const char *tooltip, *description;
    uint32_t tooltip_bytes, description_bytes;
    JuiTreeIcon badges[2], command;
    uint32_t selected_icon_rgba;
    bool heading, middle_ellipsis;
} JuiTreeRow;
typedef struct JuiTreeModel {
    uint32_t size, abi_version, count;
    float row_height;
    uint64_t revision;
    void *state;
    int (*read)(void *state, uint32_t row, JuiTreeRow *out);
    void (*action)(void *state, uint32_t row, uint32_t action);
    /* Optional. Validate without side effects when commit is false.
       A reorderable tree also dispatches context clicks as row actions. */
    bool (*reorder)(void *state, uint32_t source, uint32_t target, uint32_t slot, bool commit);
    const JuiTreeStyle *style; /* Optional, copied when the tree is declared. */
    void (*type_ahead)(void *state, const char *utf8, uint32_t bytes);
} JuiTreeModel;
/* Same borrowing and row budgets as jui_list. The app publishes visible rows
   in depth-first order and owns expansion, selection and scroll. Right/Left
   open/close a branch or move to its first child/parent. */
void jui_tree(const char *label, const JuiTreeModel *model, uint32_t *selected, float *scroll);

enum { JUI_TABLE_MONOSPACE = 1, JUI_TABLE_CELL_COLOR = 2 };
typedef struct JuiTableCell {
    const char *text;
    uint32_t bytes, flags, rgba;
} JuiTableCell;
typedef struct JuiTableColumn {
    const char *label;
    float width;      /* Initial width in logical units. */
    float *resized;   /* Optional live width initialized by the caller. */
} JuiTableColumn;
typedef struct JuiTableModel {
    uint32_t size, abi_version, count, column_count;
    float row_height;
    uint64_t revision;
    void *state;
    const JuiTableColumn *columns;
    int (*read)(void *state, uint32_t row, uint32_t column, JuiTableCell *out);
    void (*action)(void *state, uint32_t row, uint32_t action);
    void (*sort)(void *state, uint32_t column, bool descending);
    float *horizontal_scroll;
    uint32_t sorted_column, stretch_column; /* JUI_NO_SELECTION for either. */
    bool descending;
} JuiTableModel;
/* Copies column headings and model metadata. Reuses the list selection and
   keyboard contract. The model reads visible or accessibility-requested
   cells on demand. One click selects, double click or Enter activates. */
void jui_table(const char *label, const JuiTableModel *model, uint32_t *selected, float *scroll);
/* Open a group styled by JSS. Classes are copied; NULL uses the default
   vertical layout. Balance each container with jui_end in the same view. */
void jui_container(const char *classes);
void jui_end(void);
/* Resizable boundary between two siblings of a row (a vertical bar) or a
   column (a horizontal bar). The divider owns the main-axis size, in DIPs,
   of one neighbor: the item declared just before it, or with
   JUI_DIVIDER_AFTER the item just after it. Layout gives that neighbor
   *extent clamped to [minimum, maximum] and to the space the other siblings
   leave after reserve DIPs; a temporary shortage does not rewrite *extent.
   Dragging, or the arrow keys, Home and End while it has focus, write
   *extent and lay the existing view out again without describing it;
   Escape during a drag restores the start. jui_on_change on the divider
   runs when a drag ends and after each key resize. Activation (double
   click, Enter or Space) runs reset, which may be NULL. The label names it
   for assistive technology (MSAA grip role). JSS selector: divider; width
   sets its thickness along the axis (default 6), background its fill. */
/* Every divider drag step is a compositor-aligned geometry frame. BATCHED
   additionally keeps the drag's capture across application refreshes, for
   dividers that resize native child windows. COLLAPSIBLE lets the neighbor
   close: *extent 0 is laid out as 0 despite minimum, and a drag below
   minimum snaps to minimum within half of it and to 0 past that, so a pane
   that cannot draw narrower than minimum never shows as an empty strip. */
enum { JUI_DIVIDER_AFTER = 1, JUI_DIVIDER_BATCHED = 2, JUI_DIVIDER_COLLAPSIBLE = 4 };
typedef struct JuiDivider {
    uint32_t size, abi_version;
    float *extent;                    /* App-owned, DIPs; read at every layout. */
    float minimum, maximum, reserve;  /* DIPs; maximum <= 0 means unbounded. */
    uint32_t flags;
} JuiDivider;
void jui_divider(const char *label, const JuiDivider *divider, JuiClick reset);
/* Optional pointer gesture hooks on the preceding divider. The end hook
   also runs when drag capture is lost or Escape restores the start size. */
void jui_divider_gesture(JuiClick begin, JuiClick end);
/* Make the preceding jui_text a scrubby label, as in Photoshop and Figma:
   dragging it left or right, or turning the wheel over it, adjusts a value
   without typing. One step per 2 DIPs of drag; Shift multiplies by 10 and
   Alt by 0.1. A drag reports BEGIN, then MOVE with the steps accumulated
   since the press, then END (commit) or CANCEL (Escape or lost capture:
   restore the value from BEGIN). A wheel detent reports STEP with +1 or -1
   (scaled by the same modifiers), which the app commits at once. The
   cursor shows horizontal resize over the label. tag is the label's
   jui_tag. The callback runs on the window's thread; it may refresh. */
enum { JUI_SCRUB_BEGIN = 1, JUI_SCRUB_MOVE, JUI_SCRUB_END, JUI_SCRUB_CANCEL, JUI_SCRUB_STEP };
typedef void (*JuiScrubChange)(void *state, uintptr_t tag, double steps, uint32_t phase);
void jui_scrub(JuiScrubChange change, void *state);
/* A weighted row or column. Declare one region per item, with exactly one
   jui_split_divider between adjacent regions, then close with jui_end.
   Items are borrowed until the next successful declaration or destruction.
   Layout writes offsets and extents in DIPs. Divider input updates the
   preferred weights through jui_split_move. */
void jui_split_container(const char *classes, bool row, JuiSplitItem *items, size_t count, int32_t gap);
void jui_split_divider(const char *label);
/* Reserve a laid-out area for a native child window. After every layout JUI
   shows child_window, a borrowed HWND that is a direct child of this view's
   window on the same thread, at the item's clipped rectangle, and hides it
   when a later declaration drops the item or the area is empty. With place
   instead, JUI reports the physical client rectangle (visible false when
   dropped or empty) so the app can position a window it keeps; jui_tag
   values reach place as tag. Pass both NULL for an empty area. The caller
   owns the child. Give the slot jui_fill or a divider to size it.
   JSS selector: slot. */
typedef void (*JuiSlotPlace)(void *state, uintptr_t tag, JgeRect area, bool visible);
void jui_slot(void *child_window, JuiSlotPlace place);
/* Set the preceding slot's main-axis extent in its row or column, in DIPs.
   The slot yields space down to minimum to leave reserve DIPs for the
   remaining siblings. A tighter parent can shrink the slot below minimum. */
void jui_slot_extent(float extent, float minimum, float reserve);
/* Apply the same main-axis sizing rule to the preceding jui_container,
   so a fixed region can contain more than one child. */
void jui_container_extent(float extent, float minimum, float reserve);
/* ---- Groups ------------------------------------------------------------------
   Braces show where a group starts and ends:

     jui_row("toolbar") {
         jui_button("Save", "primary");
         jui_button("Cancel");
     }

   jui_row, jui_column, jui_grid, jui_stack, jui_scroll and jui_section are
   shorthands (end of this header) over these paired calls, which any
   language can call directly. Close each with jui_end. */
void jui_row_begin(const char *classes);
void jui_column_begin(const char *classes);
void jui_grid_begin(uint32_t columns, const char *classes);
void jui_stack_begin(const char *classes); /* Children layered in one box, later on top. */
void jui_scroll_begin(const char *classes);
void jui_section_begin(const char *title, const char *classes);

/* ---- Drawing on the GPU -------------------------------------------------------
   A drawing area of a fixed size in dp. Shapes are placed from its top left
   corner and redrawn by the GPU only when they change:

     jui_draw(200, 120) {
         jui_round_rect(0, 0, 200, 120, 16, jui_rgb(24, 24, 32));
         jui_circle(100, 60, 30, jui_rgb(47, 111, 237));
         jui_line(10, 110, 190, 20, 3, JUI_WHITE);
     }

   Colors are 0xRRGGBBAA; jui_rgb and jui_rgba build them. Corners, circles
   and edges are antialiased by the shader. For your own shaders, textures and
   3D, see JuiCanvas and JuiPainter below. */
void jui_draw_begin(float width, float height, const char *classes);
void jui_draw_end(void);
void jui_rect(float x, float y, float width, float height, uint32_t color);
void jui_round_rect(float x, float y, float width, float height, float radius, uint32_t color);
void jui_circle(float center_x, float center_y, float radius, uint32_t color);
void jui_ring(float center_x, float center_y, float radius, float thickness, uint32_t color);
void jui_outline(float x, float y, float width, float height, float radius, float thickness, uint32_t color);
/* A vertical gradient from top to bottom color. */
void jui_gradient(float x, float y, float width, float height, float radius, uint32_t top, uint32_t bottom);
void jui_line(float x1, float y1, float x2, float y2, float thickness, uint32_t color);
#define jui_rgba(r, g, b, a) ((uint32_t)(r) << 24 | (uint32_t)(g) << 16 | (uint32_t)(b) << 8 | (uint32_t)(a))
#define jui_rgb(r, g, b) jui_rgba(r, g, b, 255)
#define JUI_WHITE 0xffffffffu
#define JUI_BLACK 0x000000ffu

/* Callback style groups (C++ can call these as jui_section(title, fn) and so on). */
/* Put the contents below an optional heading. */
void jui_section(const char *title, JuiView contents);
/* Put the contents side by side. */
void jui_row(JuiView contents);
/* Stack the contents vertically. */
void jui_column(JuiView contents);
/* Put the contents in a vertically scrollable viewport. */
void jui_scroll(JuiView contents);
/* Fill equal-width columns in order, wrapping onto subsequent rows. */
void jui_grid(uint32_t columns, JuiView contents);

/* Call in the screen function to set the initial client size in DIPs.
   JUI fits the contents when this is omitted. */
void jui_window_size(float width, float height);
/* Apply window-wide color defaults from the screen function. JUI reads
   the colors during this call. Pass NULL to restore the default theme. */
void jui_theme(const JuiTheme *theme);

/* The following settings apply to the preceding item in this function.
   After a group call, the group itself is the preceding item. */
/* Use multiple columns for the preceding item inside a grid. */
void jui_span(uint32_t columns);
/* Set the preceding item's preferred width in DIPs. */
void jui_width(float width);
/* Set the preceding control's height in DIPs, replacing its built-in minimum
   (36 dp buttons, 32 dp fields). Compact toolbars use 24-26 dp. Groups ignore it. */
void jui_height(float height);
/* Set the space between children of the preceding row, grid or section. */
void jui_gap(float gap);
/* Give the preceding item its share of the available space along its parent. */
void jui_fill(void);
/* Align the contents of the preceding row to the right. */
void jui_align_right(void);
/* Mark the preceding button as the selected item. */
void jui_selected(bool selected);
/* Store the preceding scroll area's position in the supplied float, in DIPs. */
void jui_scroll_position(float *position);
/* Set the inner margin of this screen in logical pixels. */
void jui_window_padding(float padding);
/* Set a control or group's fill. NULL restores the default. */
void jui_background(const char *color);
/* Set a control's text or a section's heading color. NULL restores the default. */
void jui_text_color(const char *color);

/* ---- Stylesheets (JSS) -------------------------------------------------------
   Like <link rel="stylesheet"> in HTML: name a .jss file and ship it next to
   your program. Call it anywhere, as often as you like:

     jui_stylesheet("app.jss");            // whole app
     if (page == SETTINGS) {
         jui_stylesheet("settings.jss");   // only while Settings is shown
         ...
     }

   Sheets apply in the order they are declared (later rules win) and stay on
   only while their line runs. Inside a .jss file, @import "other.jss"; pulls
   in another file, relative to the importing file. Program paths are looked
   up next to the program, then in its parent folders (handy while the program
   sits in build/), then in the current folder. Files load before the window
   first appears, and saving one updates the running app. A mistake prints
   "file.jss:12:5: message" and keeps the last good look. */
void jui_stylesheet(const char *path);
/* Inline JSS, like a <style> tag: jui_style("button { radius: 12dp; }"). */
void jui_style(const char *source);
/* Space-separated ASCII identifiers, up to eight classes, for the preceding
   item. Replaces its class list. IDs select styles; they are not reconciliation
   keys. Explicit property calls take precedence over every JSS rule. */
void jui_class(const char *classes);
void jui_id(const char *id);

typedef struct JuiStylesheet JuiStylesheet;
typedef struct JuiStyleDiagnostic {
    uint32_t line, column; /* 1-based source position; zero for non-source errors. */
    char message[160];
} JuiStyleDiagnostic;
/* Compile immutable data on any thread. Maximum source: 64 KiB. No file IO,
   application callbacks or GPU work. On failure *out is NULL. The diagnostic
   is optional. A successful empty source is a stylesheet that clears rules. */
int jui_stylesheet_parse(const char *source, size_t bytes, JuiStylesheet **out,
                         JuiStyleDiagnostic *diagnostic);
void jui_stylesheet_release(JuiStylesheet *sheet);

/* The application theme: one parsed stylesheet whose :root tokens name the
   application's colors and measures (--editor-paper: #0b0d0f;). Code that
   draws its own pixels (canvases, painters) reads tokens by name here rather
   than keeping color literals, and form windows can apply the same sheet.
   Call on the UI thread. The sheet is retained; NULL clears the theme. Each
   set advances the generation, so cached values know when to look again. */
void jui_theme_set(JuiStylesheet *sheet);
JuiStylesheet *jui_theme_get(void); /* Borrowed; valid until the next set. */
uint32_t jui_theme_generation(void);
/* A resolved token value by name, without the leading "--", or NULL. The
   string is borrowed until the next jui_theme_set. */
const char *jui_theme_token(const char *name);
/* A token read as a color (RRGGBBAA) or a dp length. False when the theme
   lacks it or it has another type; the output is then left unchanged. */
bool jui_theme_color(const char *name, uint32_t *rgba);
/* Parse a CSS hexadecimal literal (#RGB, #RGBA, #RRGGBB or #RRGGBBAA)
   to RRGGBBAA. A malformed input leaves the output unchanged. */
bool jui_parse_color(const char *literal, uint32_t *rgba);
bool jui_theme_length(const char *name, float *dp);
/* Run a standalone screen with a parsed sheet before its first layout. The
   window retains the sheet for the lifetime of its active style. */
int jui_run_with_stylesheet(const char *title, JuiView screen, void *state, JuiStylesheet *sheet);

/* Supply per-view state when needed. The pointer belongs to the caller and
   is available inside view and action callbacks on the owner thread. */
void *jui_state(void);
/* Request closure of the window whose event handler is running. */
void jui_close(void);


typedef struct JuiPainter JuiPainter;

/* Fixed capacities bound retained CPU and GPU geometry. No allocation occurs
   when adding a quad. The painter retains its device and obeys its owner thread.
   The painter, control host and JGE backend use the same JUI target. */
typedef struct JuiPainterDesc {
    uint32_t size, abi_version;
    uint32_t quad_capacity, batch_capacity;
} JuiPainterDesc;

/* Logical capacities exclude allocator/driver overhead. Upload totals are
   cumulative for this painter, so warm-scene reuse can be observed directly. */
typedef struct JuiPainterStats {
    uint32_t size, abi_version;
    uint64_t cpu_capacity_bytes, vertex_capacity_bytes;
    uint64_t upload_count, uploaded_bytes;
    uint32_t quad_count, batch_count;
} JuiPainterStats;

typedef uint32_t JuiPaintKind;
enum {
    JUI_PAINT_SOLID = 0, JUI_PAINT_IMAGE, JUI_PAINT_MASK, JUI_PAINT_GLYPH,
    JUI_PAINT_WAVE, JUI_PAINT_DOTS, JUI_PAINT_DASH, JUI_PAINT_DITHER, JUI_PAINT_CHECKER,
    /* The half of the local rectangle where u + v <= 1 (u, v in 0..1), with
       antialiased edges; the transform places its corners. Use x = y = 0,
       width = height = 1 and map (1,0) and (0,1) to the triangle's sides. */
    JUI_PAINT_TRIANGLE,
    /* Outer rounded-box shadow. stroke is Gaussian sigma (at least .5
       physical pixels); u0/v0 carry the shadow's local x/y offset. */
    JUI_PAINT_SHADOW
};

typedef struct JuiPaintTransform {
    float xx, xy, yx, yy, tx, ty; /* x'=xx*x+xy*y+tx; y'=yx*x+yy*y+ty. */
} JuiPaintTransform;

/* All coordinates are physical pixels; resolve DPI before recording. The local
   rectangle uses x/y/width/height, then transform maps it to the target. Clip is
   an axis-aligned target rectangle, intersected with target bounds. Colors are
   straight RGBA [0,1], premultiplied and then interpolated top to bottom in
   UNORM output space. Use equal colors for a solid fill/tint.
   radius rounds corners; stroke=0 fills, positive stroke draws an inside border.
   Images contain premultiplied color; masks and glyphs use R8 coverage.
   Wave, dots and dash use stroke as the pattern's physical pixel scale.
   Dither alternates colors at physical pixel boundaries. Checker uses stroke as
   the physical cell size and anchors the first cell at the quad's top left.
   Image and mask UVs are normalized. Glyph quads use atlas texel coordinates
   with physical pixel placement.
   Referenced textures are borrowed and must stay live through render/reset.
   This synchronous recorder does not transfer ownership across threads. */
typedef struct JuiPaintQuad {
    uint32_t size, abi_version;
    JuiPaintKind kind;
    float x, y, width, height;
    float radius, stroke;
    JuiPaintTransform transform;
    JgeRect clip;
    JgeColor top, bottom;
    const JgeTexture *texture;
    float u0, v0, u1, v1;
} JuiPaintQuad;

JgeStatus jui_painter_create(JgeDevice *device, const JuiPainterDesc *desc, JuiPainter **out);
/* Grow geometry capacity and discard the current recording on success.
   Cached text resources stay live. Failed admission keeps the old capacity. */
JgeStatus jui_painter_reserve(JuiPainter *,uint32_t quads,uint32_t batches);
JgeStatus jui_painter_destroy(JuiPainter *painter);
JgeStatus jui_painter_stats(const JuiPainter *painter, JuiPainterStats *out);
bool jui_painter_hardware(const JuiPainter *painter);
/* Upload a sampled bitmap to the painter's device. Pixels are premultiplied
   BGRA8. The caller owns the returned handle and keeps it live while any
   recorded quad borrows it. */
typedef JgeTexture JuiBitmap;
JgeStatus jui_painter_upload_bitmap(JuiPainter *painter, uint32_t width, uint32_t height,
                                   const void *pixels, size_t size, uint32_t stride, JuiBitmap **out);
void jui_bitmap_destroy(JuiBitmap *bitmap);

typedef struct JuiRasterThumbnail {
    uint32_t size, abi_version;
    const void *bytes;
    size_t byte_count;
    uint32_t source_edge_limit;
    uint32_t width, height;
    bool stretch;
} JuiRasterThumbnail;
/* Decode the first raster frame into tightly packed premultiplied BGRA.
   The source is at most 4 MiB and 16 million pixels. The output box is at
   most 1024 x 1024. The encoded input and output storage may not overlap.
   Report the actual width and height after fitting the aspect ratio, or use
   the full box when stretch is true. The caller owns the pixel buffer. */
JgeStatus jui_raster_thumbnail(const JuiRasterThumbnail *desc, void *bgra, size_t capacity,
                               uint32_t *width, uint32_t *height);
/* Rasterize SVG markup into premultiplied BGRA8 at width x height physical
   pixels; the SVG viewBox scales to fit. A tint with nonzero alpha (0xRRGGBBAA)
   recolors every pixel and keeps its coverage, for monochrome icons. Uses the
   system SVG renderer (Direct2D, Windows 10 1703 or later) on the calling
   thread, which must have COM initialized. Output needs width*height*4 bytes;
   at most 1024 x 1024 pixels and 1 MiB of markup. */
JgeStatus jui_svg_rasterize(const char *svg, size_t bytes, uint32_t width, uint32_t height,
                            uint32_t tint_rgba, void *bgra, size_t capacity);
/* A file embedded at build time by jui_embed_files (EmbedFiles.cmake). Tables
   are sorted by name; find returns NULL for an unknown name. */
typedef struct JuiEmbeddedFile { const char *name; const char *data; size_t size; } JuiEmbeddedFile;
const JuiEmbeddedFile *jui_embedded_find(const JuiEmbeddedFile *files, size_t count, const char *name);
/* Reset the scene. A successful render retains it for reuse until begin. */
JgeStatus jui_painter_begin(JuiPainter *painter, uint32_t width, uint32_t height);
/* Failed admission leaves the recorded scene intact. Adjacent compatible draws
   merge; overlapping operations are never reordered. */
JgeStatus jui_painter_quad(JuiPainter *painter, const JuiPaintQuad *quad);

/* Shader regions: a rectangle filled by the application's own pixel shader,
   drawn in order with every other painter operation on the same canvas, so
   views never need a separate GPU path. The shader runs after JUI's painter
   vertex stage; declare its input by including jui.h from HLSL (JuiRegionFragment)
   (JuiRegionFragment: uv and local run 0..1 across the region, size.xy is
   the region's size in physical pixels). Region data is bound at b1
   (cbuffer ... : register(b1)); b0 holds JUI's pass data. Output
   premultiplied color. A shader belongs to one device; create it from
   trusted DXBC (for example compiled with jge_dxbc_header). */
typedef struct JuiShader JuiShader;
JgeStatus jui_shader_create(JgeDevice *device, JgeShaderCode fragment, JuiShader **out);
void jui_shader_destroy(JuiShader *shader);
typedef struct JuiPaintRegion {
    uint32_t size, abi_version;
    const JuiShader *shader;  /* Same device as the painter. */
    float x, y, width, height; /* Physical pixels. */
    JgeRect clip;
    const void *parameters;    /* Copied into the recording; at most 4096 bytes, */
    uint32_t parameter_bytes;  /* a multiple of 16. May be zero. */
} JuiPaintRegion;
/* Regions never merge with other draws; each takes one batch. */
JgeStatus jui_painter_region(JuiPainter *painter, const JuiPaintRegion *region);

/* Blob: one smooth shape covering several boxes, for highlights that span
   rows (text drafts, multi-row selections). Each box becomes a rounded
   rectangle and neighbours melt together with rounded concave joins (a
   smooth-minimum union of signed distance fields) instead of stair steps.
   An optional inner edge and outer glow follow the same outline. Boxes are
   in physical pixels; at most JUI_BLOB_MAX_BOXES per call (split taller
   shapes into bands with overlapping neighbour rows). Colors are straight
   alpha. One draw, using a pipeline the painter owns. */
#define JUI_BLOB_MAX_BOXES 120u
typedef struct JuiPaintBlob {
    uint32_t size, abi_version;
    const float *boxes;          /* count * (x, y, width, height) */
    uint32_t count;
    float radius;                /* corner radius */
    float blend;                 /* smooth-union distance; 0 = sharp union */
    float edge_width;            /* inner edge band; 0 = none */
    float glow;                  /* outer glow radius; 0 = none */
    JgeColor fill, edge, glow_color;
    JgeRect clip;
} JuiPaintBlob;
JgeStatus jui_painter_blob(JuiPainter *painter, const JuiPaintBlob *blob);
JgeStatus jui_painter_surface(JuiPainter *painter, JgeSurface *surface, JgeColor clear);
JgeStatus jui_painter_target(JuiPainter *painter, JgeTexture *target, JgeColor clear, JgeLoadOp load);
JgeStatus jui_canvas_paint(JuiCanvas *canvas, JuiPainter *painter, JgeColor clear);



typedef struct JuiWindow JuiWindow;
enum { JUI_WINDOW_CLOSE_REQUEST = 1, JUI_WINDOW_CLOSED = 2, JUI_WINDOW_RESIZED = 3 };
typedef int (*JuiWindowEvent)(void *state, uint32_t event);
/* Owner-thread window hook. Return zero to veto CLOSE_REQUEST. CLOSED and
   RESIZED are notifications. RESIZED follows a nonempty client reflow,
   including DPI changes. Post any redeclaration or destruction to run after
   the window callback returns. */
int jui_win32_window_events(JuiWindow *window, JuiWindowEvent callback, void *state);
/* Owner-thread window modality. Disables the same-thread owner chain and
   restores only owners it disabled, on release, destruction or native close. */
int jui_win32_modal(JuiWindow *window, int enabled);
/* Host adapters combine this native owner-chain state with their own modal
   policy. WM_NOTIFY with this code announces changes on each owner HWND. */
int jui_win32_modal_blocks(void *owner);
#define JUI_WIN32_MODAL_CHANGED ((uint32_t)(-24002))
/* Request normal close, including its veto. Safe from view action callbacks. */
void jui_win32_close(JuiWindow *window);
/* Windows common folder picker; UTF-8 in/out. Returns JUI_OK, JUI_CANCELLED,
   JUI_INVALID_VIEW (including insufficient capacity), or JUI_PLATFORM_ERROR.
   Cancellation/failure leaves output unchanged. Uses the callback window if
   owner is NULL. Runs the OS modal dialog on the calling UI/STA thread. */
enum { JUI_CANCELLED = 4 };
int jui_win32_pick_folder(JuiWindow *owner, const char *title, const char *initial,
                          char *output, size_t capacity);
/* Open a UTF-8 path or URL using its Windows association. Pass a native
   filesystem path for files and directories. Runs on the owner UI thread,
   accepts an optional HWND, and leaves error reporting to the caller. */
int jui_win32_open_external(void *owner, const char *target);

typedef uint32_t JuiFileDialogMode;
enum { JUI_FILE_OPEN, JUI_FILE_SAVE, JUI_FILE_FOLDER };
typedef struct JuiFileFilter {
    const char *name;
    const char *patterns; /* Windows patterns separated by semicolons, for example "*.txt;*.md". */
} JuiFileFilter;
typedef struct JuiFileDialogDesc {
    uint32_t size, abi_version;
    JuiFileDialogMode mode;
    void *owner; /* Optional native window on the current thread. */
    const char *title;
    const char *initial; /* Optional initial directory or suggested file path. */
    const JuiFileFilter *filters;
    uint32_t filter_count;
    const char *default_extension; /* Optional save extension without a dot. */
} JuiFileDialogDesc;

/* Show the system chooser for one file or directory on the calling UI thread.
   Inputs and result are UTF-8. Cancel or failure preserves the output buffer. */
int jui_file_dialog(const JuiFileDialogDesc *desc, char *output, size_t capacity);

typedef struct JuiFontDesc {
    uint32_t size, abi_version;
    const char *file;   /* Optional UTF-8 local OpenType path. */
    const char *family; /* Optional UTF-8 installed family; used if file is unavailable. */
    float em_size;      /* Units of the caller's text layout. */
    uint32_t scalar;    /* Unicode scalar to measure. A missing glyph reports JUI_INVALID_VIEW. */
} JuiFontDesc;

typedef struct JuiFontMetrics {
    float advance, ascent, descent, line_gap;
} JuiFontMetrics;

/* Measure the first face of a local font or the regular face of an installed
   family. No window or GPU is needed. Output changes on success. */
int jui_font_metrics(const JuiFontDesc *desc, JuiFontMetrics *out);

/* Native text layout. Geometry is in logical pixels, offsets are UTF-8
   bytes, and colors are RRGGBBAA. All objects are owner-thread confined. */
typedef struct JuiTextFonts JuiTextFonts;
typedef struct JuiTextFormat JuiTextFormat;
typedef struct JuiTextLayout JuiTextLayout;
typedef struct JuiTextFace JuiTextFace;
enum { JUI_TEXT_ITALIC = 1, JUI_TEXT_UNDERLINE = 2, JUI_TEXT_WRAP = 4, JUI_TEXT_STRIKE = 8,
    JUI_TEXT_WRAP_INDENT = 16 }; /* Preserve leading horizontal whitespace on wrapped continuations of a single logical line. */
/* Family alias for the platform UI face: on Windows 11, Segoe UI Variable in
   its Small, Text or Display optical size for the em size; otherwise Segoe UI. */
#define JUI_SYSTEM_UI "system-ui"
/* The installed UTF-8 family JUI_SYSTEM_UI resolves to at this em size. */
const char *jui_text_ui_family(float em);
typedef struct JuiTextFormatDesc {
    uint32_t size, abi_version;
    const JuiTextFonts *fonts;
    /* Empty selects the first family in fonts, when supplied. JUI_SYSTEM_UI
       selects the platform UI face for the em size. */
    const char *family;
    float em;
    uint16_t weight, flags;
} JuiTextFormatDesc;
typedef struct JuiTextSpan {
    uint32_t start, end, rgba;
    uint16_t weight, flags;
} JuiTextSpan;
typedef struct JuiTextLayoutDesc {
    uint32_t size, abi_version;
    const char *utf8;
    size_t bytes;
    const JuiTextSpan *spans; /* Sorted, non-overlapping style ranges. */
    size_t span_count;
    float width, tab, line_height, baseline;
    uint32_t flags;
    size_t byte_limit; /* Mapping and style storage, excluding DirectWrite internals. */
} JuiTextLayoutDesc;
typedef struct JuiTextLayoutInfo {
    float width, height;
    uint32_t lines;
    size_t retained_bytes;
} JuiTextLayoutInfo;
typedef struct JuiTextLine { uint32_t start, end; float y, height; } JuiTextLine;
typedef struct JuiTextHit { uint32_t byte, cluster_start, cluster_end; float x, y, height; bool inside; } JuiTextHit;
typedef struct JuiTextRect { float x, y, width, height; } JuiTextRect;
typedef bool (*JuiTextRectSink)(void *, const JuiTextRect *);
enum { JUI_TEXT_GLYPH_SIDEWAYS = 1, JUI_TEXT_GLYPH_COLOR_LAYER = 2 };
typedef struct JuiTextGlyph { float x, y; uint16_t index, flags; } JuiTextGlyph;
typedef struct JuiTextRenderParams {
    float gamma_ratios[4], gamma, contrast, grayscale_contrast, cleartype_level;
    int32_t pixel_geometry; /* 0 flat, 1 RGB, 2 BGR. */
} JuiTextRenderParams;
/* Read the Windows monitor's text policy for a native HWND. */
JgeStatus jui_win32_text_parameters(void *window, JuiTextRenderParams *out);
JgeStatus jui_painter_text_parameters(JuiPainter *painter, const JuiTextRenderParams *parameters);
/* LCD is opt-in for opaque, pixel-aligned output. Set it before recording.
   The painter also requires a hardware device, eligible display parameters,
   and opaque foreground. Color font layers use ordinary alpha blending. */
JgeStatus jui_painter_opaque_text(JuiPainter *painter, bool lcd);
typedef struct JuiPaintTextDesc {
    uint32_t size, abi_version;
    const JuiTextLayout *layout;
    float x, y, scale; /* Physical origin and physical pixels per layout DIP. */
    uint32_t rgba;
    const JgeRect *clips; /* Disjoint physical rectangles, borrowed for this call. */
    size_t clip_count;
    bool override_style;
} JuiPaintTextDesc;
/* Shape positions come from the layout. Masks are cached on the painter's
   device. If an atlas fills, begin retires it and the scene can be recorded again. */
JgeStatus jui_painter_text(JuiPainter *painter, const JuiPaintTextDesc *desc);
typedef struct JuiPaintGlyphRun {
    uint32_t size, abi_version;
    const JuiTextFace *face;
    const JuiTextGlyph *glyphs; /* Logical positions relative to the origin. */
    size_t count;
    float x, y, scale, em; /* Physical origin, pixels per DIP, and logical em. */
    uint32_t rgba;
    JgeRect clip;
} JuiPaintGlyphRun;
/* Record glyphs with caller-defined positions, for example a text grid.
   Glyphs and their face are borrowed during the call. */
JgeStatus jui_painter_glyph_run(JuiPainter *painter, const JuiPaintGlyphRun *run);
typedef struct JuiGlyphAtlasStats {
    uint32_t size, abi_version, pages, faces, entries;
    uint64_t hits, misses, texture_bytes;
} JuiGlyphAtlasStats;
/* Shared atlas totals, which can be reported by more than one painter. */
JgeStatus jui_painter_glyph_stats(const JuiPainter *, JuiGlyphAtlasStats *);

/* A custom view records into the existing JUI canvas. Mount and destroy it
   on the UI thread. Only a visible, nonempty view acquires GPU resources.
   The painter and device are borrowed during draw. Draw may be replayed if
   the painter grows. Keep mutations and input handling outside that callback. */
typedef struct JuiCanvasDraw {
    JuiPainter *painter;
    JgeDevice *device;
    uint32_t pixel_width, pixel_height;
    double scale;
} JuiCanvasDraw;
typedef struct JuiCanvasViewDesc {
    uint32_t size, abi_version;
    void *state;
    JgeStatus (*draw)(void *, const JuiCanvasDraw *);
    void (*geometry)(void *, int32_t width, int32_t height, double scale);
    void (*release)(void *); /* Retire client device resources before the painter. */
    void (*detached)(void *);
    void (*posted)(void *, uint32_t);
    void (*presented)(void *, bool success);
    JgeColor clear;
    /* Text uses subpixel coverage automatically when clear is opaque, the
       device is hardware and the monitor has horizontal RGB/BGR stripes. */
    bool interactive;
    /* Alternatively, the client owns the renderer targeting the canvas HWND.
       JUI provides native layout, input and coalesced owner-thread frames.
       Release is called before the view hides or its HWND is retired. */
    void (*external_frame)(void *);
    void (*system_changed)(void *);
} JuiCanvasViewDesc;
typedef struct JuiCanvasInfo {
    uint32_t size, abi_version;
    JgeStatus status;
    uint64_t frames;
    JuiTextRenderParams text;
    JuiPainterStats geometry;
    JuiGlyphAtlasStats glyphs;
    bool lcd;
    uint32_t pixel_width, pixel_height;
    double scale;
} JuiCanvasInfo;
/* Create hidden. The returned HWND is both the draw target and the optional
   input/accessibility target. Destroy the handle even if its parent closes. */
JgeStatus jui_win32_canvas_view(void *parent, const JuiCanvasViewDesc *, JuiCanvas **out);
void *jui_win32_canvas_window(const JuiCanvas *);
void *jui_win32_canvas_parent(const JuiCanvas *);
void *jui_win32_canvas_root(const JuiCanvas *);
/* Top-level native owner of a window on this UI thread. */
void *jui_win32_root(void *window);
/* Local points are logical pixels at the anchor HWND's DPI. Screen points
   are physical desktop pixels and may be negative on another monitor. */
int jui_win32_to_screen(void *window, int32_t x, int32_t y, int32_t *screen_x, int32_t *screen_y);
int jui_win32_pointer_location(void *window, int32_t *x, int32_t *y);
JgeStatus jui_canvas_view_fit(JuiCanvas *);
JgeStatus jui_canvas_view_show(JuiCanvas *, bool visible);
JgeStatus jui_canvas_view_request(JuiCanvas *);
/* Optional content fences for managed (not external) canvases, owner thread only.
   A successful request assigns a nonzero, increasing generation per canvas.
   Hidden views retain the request until they can draw. Ignore the output on
   failure. Requests may coalesce; a later generation supersedes earlier ones.
   Publish the content before requesting its generation. */
JgeStatus jui_canvas_view_request_generation(JuiCanvas *, uint64_t *generation);
/* Last generation successfully submitted to Present, initially zero. Query
   at entry to the existing successful presented callback; a value lower than
   the requested generation does not complete that request. This is historical
   (including across suspension), not a compositor/display visibility fence. */
JgeStatus jui_canvas_view_presented_generation(const JuiCanvas *, uint64_t *generation);
JgeStatus jui_canvas_view_post(JuiCanvas *, uint32_t message);
JgeStatus jui_canvas_view_info(const JuiCanvas *, JuiCanvasInfo *);
/* The face, glyphs and decoration rect are borrowed for the callback.
   Retain the face explicitly if caching glyphs across layouts. */
typedef bool (*JuiTextGlyphSink)(void *, const JuiTextFace *, float em, uint32_t rgba,
                                 const JuiTextGlyph *, size_t count);
typedef bool (*JuiTextRuleSink)(void *, const JuiTextRect *, uint32_t rgba);
JgeStatus jui_text_fonts_create(const char *const *utf8_paths, size_t count, JuiTextFonts **out);
void jui_text_fonts_destroy(JuiTextFonts *fonts);
JgeStatus jui_text_format_create(const JuiTextFormatDesc *desc, JuiTextFormat **out);
void jui_text_format_destroy(JuiTextFormat *format);
JgeStatus jui_text_format_metrics(const JuiTextFormat *format, JuiFontMetrics *out);
/* Borrow the format's primary face. Map scalars without shaping or
   fallback. A missing glyph maps to zero. */
const JuiTextFace *jui_text_format_face(const JuiTextFormat *format);
JgeStatus jui_text_face_glyphs(const JuiTextFace *face, const uint32_t *scalars,
                               size_t count, uint16_t *glyphs);
JgeStatus jui_text_layout_create(const JuiTextFormat *format, const JuiTextLayoutDesc *desc, JuiTextLayout **out);
void jui_text_layout_destroy(JuiTextLayout *layout);
JgeStatus jui_text_layout_info(const JuiTextLayout *layout, JuiTextLayoutInfo *out);
JgeStatus jui_text_layout_line(const JuiTextLayout *layout, uint32_t row, JuiTextLine *out);
JgeStatus jui_text_layout_caret(const JuiTextLayout *layout, uint32_t byte, JuiTextHit *out);
JgeStatus jui_text_layout_hit(const JuiTextLayout *layout, float x, float y, JuiTextHit *out);
JgeStatus jui_text_layout_regions(const JuiTextLayout *layout, uint32_t start, uint32_t end,
                                  JuiTextRectSink sink, void *context);
/* override_style applies the supplied foreground to all monochrome glyphs. */
JgeStatus jui_text_layout_draw(const JuiTextLayout *layout, uint32_t rgba, bool override_style,
                               JuiTextGlyphSink glyphs, JuiTextRuleSink rules, void *context);
void jui_text_face_retain(const JuiTextFace *face);
void jui_text_face_release(const JuiTextFace *face);

struct DWRITE_GLYPH_RUN;
struct DWRITE_MATRIX;
typedef struct JuiWin32CoverageDesc {
    uint32_t size, abi_version;
    const struct DWRITE_GLYPH_RUN *run;
    const struct DWRITE_MATRIX *transform;
    float x, y;
    /* DirectWrite enums. A rendering mode of 0 (DWRITE_RENDERING_MODE_DEFAULT)
       uses the font's recommended mode and grid fit at the run's pixel size,
       honoring its hinting tables; outline and aliased recommendations fall
       back to natural symmetric. */
    uint32_t rendering_mode, measuring_mode, grid_fit_mode;
    bool lcd; /* Only for a renderer compositing onto an opaque surface. */
    size_t byte_limit;
} JuiWin32CoverageDesc;

typedef struct JuiGlyphCoverage {
    int32_t left, top;
    uint32_t width, height, channels;
    const uint8_t *pixels;
} JuiGlyphCoverage;
typedef bool (*JuiGlyphCoverageSink)(void *context, const JuiGlyphCoverage *coverage);

/* Rasterize a borrowed, already shaped run. The sink borrows packed R8 or
   RGB coverage for one call. Empty ink succeeds without calling the sink. */
JgeStatus jui_win32_glyph_coverage(const JuiWin32CoverageDesc *desc, JuiGlyphCoverageSink sink, void *context);
/* Rasterize a positioned layout glyph at the physical em size. The mask is
   relative to the integer origin, with phase measured in physical pixels. */
JgeStatus jui_text_glyph_coverage(const JuiTextFace *face, uint16_t glyph, uint16_t flags,
                                  float physical_em, float phase, size_t byte_limit,
                                  JuiGlyphCoverageSink sink, void *context);

/* Owner-thread publication for editors/hosts. Retains the compiled sheet, so
   the caller may release its reference after this call. Cannot be combined
   with jui_stylesheet(file) in the same view. NULL clears manual styles. */
int jui_win32_set_stylesheet(JuiWindow *window, JuiStylesheet *sheet);
typedef struct JuiStyleInfo {
    uint32_t size, abi_version;
    uint64_t generation;
    uint32_t examined_nodes, restyled_nodes, paint_nodes, layout_nodes;
    uint64_t retained_bytes; /* Active sheet/base estimate; excludes spare tree, watcher, OS/GPU. */
    JuiStyleDiagnostic diagnostic; /* Last load error, cleared on success. */
} JuiStyleInfo;
int jui_win32_style_info(const JuiWindow *window, JuiStyleInfo *out);

typedef struct JuiWin32View {
    uint32_t size, abi_version;
    void *parent; /* Live HWND on the calling thread. */
    JuiView screen;
    void *state;
} JuiWin32View;

/* Mount one native child filling the parent's client area. Call fit after
   parent resizes. The owner destroys the handle on the creating thread before
   releasing callback state. A parent may destroy the HWND first. */
int jui_win32_mount(const JuiWin32View *view, JuiWindow **out);
/* Mount directly into a physical client rectangle, including the initial surface allocation. */
int jui_win32_mount_region(const JuiWin32View *view, JgeRect area, JuiWindow **out);
/* Place and show a mounted child in its parent's physical client rectangle.
   Hiding preserves its position and does not transfer keyboard focus. */
int jui_win32_place_view(JuiWindow *view, JgeRect area, bool visible);
/* Geometry frames. Wrap one interactive layout step (an application-drawn
   resize grip, a panel opening) so that every JUI window or canvas whose
   geometry or drawing changes inside it presents before the outermost end
   returns, in the same composition as the child placement. `aligned` first
   waits for the compositor; pass true for pointer-driven drag steps only.
   Frames nest and belong to the calling thread. */
void jui_win32_geometry_begin(bool aligned);
void jui_win32_geometry_end(void);
/* Borrow the calling thread's focus HWND and check native child ownership. */
void *jui_win32_focused_window(void);
bool jui_win32_contains_window(void *parent, void *candidate);
/* True while an owned popup has keyboard focus on this thread. */
bool jui_win32_owned_popup_focused(void *window);
/* Transfer focus when traversal leaves the last or first retained control. */
typedef bool (*JuiWindowTraverse)(void *state, bool forward);
int jui_win32_traversal(JuiWindow *, JuiWindowTraverse, void *state);
void jui_win32_destroy(JuiWindow *window);
int jui_win32_fit(JuiWindow *window);
int jui_win32_refresh(JuiWindow *window);
/* Change a tagged retained slot's preferred extent and place the current tree. */
int jui_win32_set_slot_extent(JuiWindow *window, uintptr_t tag, float extent);
/* Dispatch tagged actions after the current input callback returns. The
   handler receives the view's state. Closing the view discards posted work. */
typedef void (*JuiWindowCommand)(void *state, uintptr_t tag);
int jui_win32_commands(JuiWindow *, JuiWindowCommand);
int jui_win32_post_command(JuiWindow *, uintptr_t tag);
/* Pump the owning thread until this modal window closes. An outer quit is
   reposted with its original exit code and returns JUI_CANCELLED. The caller
   retains the JuiWindow. */
int jui_win32_wait_modal(JuiWindow *);
/* Current laid-out content height in HWND client pixels, including padding.
   A host can position its scroll viewport after mounting, refreshing or fitting. */
uint32_t jui_win32_content_height(const JuiWindow *window);
/* Whole-view keyboard focus on an embedded control. */
void jui_win32_focus(JuiWindow *window, int backwards);
/* Focus the first interactive item with this jui_id on the owner thread. */
int jui_win32_focus_id(JuiWindow *window, const char *id);
/* The focused input's visible client rectangle in physical pixels. */
bool jui_win32_focused_input_rect(JuiWindow *window, JgeRect *rect);
/* Select the contents of the focused editable field. Returns zero if absent. */
int jui_win32_select_all(JuiWindow *window);
/* WM_NOTIFY code delivered to a mount parent at a Tab boundary. An NMHDR
   with this code carries the JUI HWND. idFrom is 0 forward or 1 backward.
   Return nonzero to handle traversal. Otherwise JUI wraps inside the view. */
#define JUI_WIN32_TAB_OUT ((uint32_t)(-24000))
/* At focus changes, this notification carries the control center's Y
   coordinate in client pixels in idFrom. A parent may scroll it into view. */
#define JUI_WIN32_FOCUS_MOVED ((uint32_t)(-24001))
void *jui_win32_hwnd(const JuiWindow *window);

/* Native page regions borrow HWNDs on the calling thread. Each page must be
   a direct child of parent. Fitting uses the physical client rectangle.
   Selection hides the previous page and fits/shows the new page without
   taking focus. NULL denotes an empty slot. The caller owns page lifetime. */
int jui_win32_fit_page(void *parent, void *page);
int jui_win32_place_page(void *parent, void *page, JgeRect area);
int jui_win32_client_extent(void *window, uint32_t *width, uint32_t *height, uint32_t *dpi);
int jui_win32_select_page(void *parent, void *previous, void *page);
/* Put a mounted view behind its sibling windows without moving, sizing or
   activating it, so sibling child windows of a host stay on top of it. */
int jui_win32_lower(JuiWindow *window);
/* Put a direct child HWND of a page host above its siblings without
   activating it, for overlapping cards a host stacks by recent use. */
int jui_win32_raise_page(void *parent, void *page);
/* Place a direct child HWND at a signed physical client position, which may
   extend past the parent's edges (cards panned partly out of a canvas). */
int jui_win32_move_page(void *parent, void *page, int32_t x, int32_t y, int32_t width, int32_t height);

/* Fill the client background of a borrowed HWND using the supplied HDC from
   WM_ERASEBKGND. The color is 0xRRGGBBAA. GDI fills an opaque background and
   both handles remain owned by the caller. Return true when the fill succeeds. */
bool jui_win32_fill_background(void *window, void *device_context, uint32_t rgba);

typedef struct JuiWin32Window {
    uint32_t size, abi_version;
    void *owner; /* Optional owner on this thread. */
    const char *title;
    JuiView screen;
    void *state;
    uint32_t minimum_width, minimum_height; /* Optional client size in DIPs. */
} JuiWin32Window;

/* Open a modeless top-level view under the caller's message loop. */
int jui_win32_open(const JuiWin32Window *desc, JuiWindow **out);
/* A borderless, GPU-composited form sized to the owner's client area.
   The caller may establish modality with jui_win32_modal after opening. */
int jui_win32_open_overlay(const JuiWin32Window *desc, uint32_t scrim_rgba, JuiWindow **out);
/* An in-window dialog: a captionless, rounded card centered over the owner's
   client area. It follows the owner's moves and resizes and is sized from
   jui_window_size (else the measured content), clamped to the owner. Without a
   visible owner it opens as jui_win32_open does. Pair with jui_win32_modal. */
int jui_win32_open_dialog(const JuiWin32Window *desc, JuiWindow **out);
/* Tuning for liquid-glass windows (`window { backdrop: liquid; }`), for the
   whole process. tint scales the sheet's tint strength (0 clear .. 2), frost
   is the body's blur radius in dp (0 .. 64), refraction scales how far the rim
   bends what is behind (0 .. 2) and light scales the rim highlights (0 .. 2).
   Liquid windows use it from their next arrangement. */
typedef struct JuiGlassTuning {
    uint32_t size;
    float tint, frost, refraction, light;
} JuiGlassTuning;
void jui_glass_tuning(const JuiGlassTuning *tuning);
void jui_win32_raise(JuiWindow *window);
int jui_win32_title(JuiWindow *, const char *utf8);
typedef struct JuiWindowPlacement {
    int32_t x, y, width, height; /* Normal outer bounds in screen pixels. */
    bool maximized;
} JuiWindowPlacement;
int jui_win32_window_placement(const JuiWindow *, JuiWindowPlacement *);
int jui_win32_restore_placement(JuiWindow *, const JuiWindowPlacement *);
/* A borderless top-level window that JUI does not draw into, for an external
   presenter (the JME device stage) that subclasses it and owns its pixels. It
   opens hidden. close runs on a close request (the host destroys the frame);
   context_menu receives physical screen coordinates. Owner thread only. */
enum { JUI_FRAME_TOPMOST = 1 };
typedef struct JuiWin32Frame {
    uint32_t size, abi_version;
    void *owner;
    const char *title;
    uint32_t flags;
    void (*close)(void *state);
    void (*context_menu)(void *state, int32_t screen_x, int32_t screen_y);
    void *state;
} JuiWin32Frame;
int jui_win32_frame_create(const JuiWin32Frame *desc, void **hwnd);
void jui_win32_frame_destroy(void *frame);
int jui_win32_frame_show(void *frame, bool visible);
int jui_win32_frame_title(void *frame, const char *utf8);
int jui_win32_frame_position(void *frame, int32_t *x, int32_t *y);
int jui_win32_frame_move(void *frame, int32_t x, int32_t y);
/* Move a mounted view under another parent HWND on the same thread and fit
   it there; its controls, focus state and children stay as they are. */
int jui_win32_reparent(JuiWindow *view, void *parent);
/* Set a top-level window's caption and taskbar icon from premultiplied BGRA
   pixels (up to 256 x 256); NULL clears it. */
int jui_win32_window_icon(void *window, const void *bgra, uint32_t width, uint32_t height);
/* Process setup for a host that runs its own loop: per-monitor DPI awareness
   (unless the process already chose) and an OLE apartment on this thread. */
int jui_win32_application_init(void);
/* The thread's message loop for a host with several JUI windows. The filter
   sees each message first; returning true consumes it. Returns the quit code. */
typedef struct JuiWin32Message { void *window; uint32_t message; uintptr_t word; intptr_t parameter; } JuiWin32Message;
typedef bool (*JuiMessageFilter)(void *state, const JuiWin32Message *message);
int jui_win32_message_loop(JuiMessageFilter filter, void *state);
void jui_win32_quit(int code);
/* Save a window's composed client pixels (native children included) as a
   32-bit BMP at a UTF-8 path, for captures and visual checks. */
int jui_win32_capture_bmp(void *window, const char *utf8_path);

typedef struct JuiWin32Popup {
    uint32_t size, abi_version;
    void *owner;
    int32_t x, y; /* Anchor in physical screen pixels. */
    uint32_t width, height; /* Logical client size. */
    const char *title;
    JuiView screen;
    void *state;
} JuiWin32Popup;

/* Open an owned popup clipped to the anchor monitor's work area. Deactivation
   or Escape closes it. The caller destroys the handle after the closed event. */
int jui_win32_open_popup(const JuiWin32Popup *desc, JuiWindow **out);


typedef struct JuiShell JuiShell;
enum { JUI_SHELL_LAYOUT = 1, JUI_SHELL_ACTIVATE, JUI_SHELL_CLOSE_REQUEST, JUI_SHELL_CLOSED,
    JUI_SHELL_RESIZE_BEGIN, JUI_SHELL_RESIZE_END };
/* Owner-thread callbacks. CLOSE_REQUEST returns nonzero to allow close. Other
   return values are ignored. Never destroy the shell from inside a callback. */
typedef int (*JuiShellEvent)(void *state, uint32_t event);
typedef intptr_t (*JuiShellMessage)(void *state, uint32_t message, uintptr_t word,
                                    intptr_t param, int *handled);
typedef struct JuiShellDesc {
    uint32_t size, abi_version;
    const char *title; /* UTF-8; copied, also exposed to taskbar/accessibility. */
    uint32_t width, height, minimum_width, minimum_height; /* DIPs, outer extent. */
    float caption_height; /* DIPs; at least 28 and less than minimum_height. */
    void *icon; /* Borrowed HICON, keep live until shell destruction. */
    void *state;
    JuiShellEvent event;
    JuiShellMessage message; /* Optional application messages, e.g. WM_COPYDATA. */
} JuiShellDesc;
typedef struct JuiShellInfo {
    uint32_t size, abi_version;
    uint32_t width, height, caption_height, dpi; /* Physical pixels; last usable extent while minimized. */
    int visible, maximized, minimized;
    JgeStatus graphics_status;
    uint64_t presented_frames;
} JuiShellInfo;
/* Native hosting adapter, not a screen declaration. Create hidden; the caller
   supplies/pumps a Windows message loop. Close asks the event callback, hides
   on acceptance and reports CLOSED. Destroy explicitly on the owner thread.
   Application views retain screen(), jui_* items and jui_run() above. */
JgeStatus jui_shell_create(const JuiShellDesc *desc, JuiShell **out);
JgeStatus jui_shell_destroy(JuiShell *shell);
void *jui_shell_hwnd(const JuiShell *shell);
JgeStatus jui_shell_info(const JuiShell *shell, JuiShellInfo *out);
/* The custom shell uses the same physical placement record as tool windows. */
int jui_shell_window_placement(const JuiShell *shell, JuiWindowPlacement *out);
int jui_shell_restore_placement(JuiShell *shell, const JuiWindowPlacement *saved);
typedef struct JuiResizeFrame { int32_t width, height; } JuiResizeFrame;
/* Physical pixels on each side of a captioned window at the specified DPI. */
JuiResizeFrame jui_win32_resize_frame(uint32_t dpi);
enum { JUI_SHELL_NORMAL = 0, JUI_SHELL_MAXIMIZED, JUI_SHELL_MINIMIZED, JUI_SHELL_HIDDEN };
JgeStatus jui_shell_show(JuiShell *shell, uint32_t state);
JgeStatus jui_shell_activate(JuiShell *shell);
/* Choose the borrowed native child for initial/restored keyboard focus. NULL
   clears it. A child must belong to this shell and the owner thread. This does
   not activate another application; an already active shell gives it focus. */
JgeStatus jui_shell_focus(JuiShell *shell, void *child);
JgeStatus jui_shell_close(JuiShell *shell);
/* Set copied premultiplied BGRA artwork; width/height physical pixels, displayed
   at dip_width by dip_height centered in the caption. NULL removes artwork.
   Native title metadata remains available independently of this optional asset. */
JgeStatus jui_shell_artwork(JuiShell *shell, const void *pixels, uint32_t width,
                           uint32_t height, uint32_t row_bytes, float dip_width, float dip_height);
typedef struct JuiShellImage {
    uint32_t size, abi_version;
    const void *bytes; /* Encoded PNG/JPEG/BMP; borrowed only during this call. */
    uint32_t byte_count;
    float height; /* DIPs; width preserves the encoded image's aspect ratio. */
} JuiShellImage;
/* Compose a centered row of native-decoded images. At most 16 images and 4 MiB
   of encoded input; CPU output is bounded to 16 MiB. Zero count clears artwork.
   Decoding/upload occurs only on this call, not during paint or input. */
JgeStatus jui_shell_artwork_images(JuiShell *shell, const JuiShellImage *images,
                                  uint32_t count, float gap);
/* Modal bridges disable both nonclient commands and the caption controls. */
JgeStatus jui_shell_enable(JuiShell *shell, int enabled);

/* Form, hover, table and tree extras. */
/* Override the empty-field hint while preserving the input's accessible label. */
void jui_placeholder(const char *text);
/* Focused control or virtual row bounds in client DIPs for modeless popovers. */
bool jui_win32_focus_bounds(JuiWindow *, JgeRect *);
/* Nonactivating multiline help tinted with the application's hover-card roles. */
void jui_tooltip_card(const char *text);
/* Optional JuiTableCell flag. Fit a label with an ellipsis and show its full
   text on hover. Set it only for labels that exceed the column's content width. */
enum { JUI_TABLE_ELLIPSIS = 4 };
/* Optional row flag and action for JuiTreeModel. F2 and a label double-click
   request editing. Branch disclosure and arrow navigation keep their actions. */
enum { JUI_TREE_EDITABLE = 8, JUI_TREE_EDIT = 8 };

#ifdef __cplusplus
} /* extern "C" */
#endif

#if defined(__cplusplus) && (__cplusplus >= 201703L || (defined(_MSVC_LANG) && _MSVC_LANG >= 201703L))
#include <string>
#include <system_error>
#include <string_view>
#include <utility>
#include <vector>
// Logical drawing conveniences for C++ custom views. C callers use the same
// JuiCanvasDraw and JuiPainter. These declarations create no runtime objects.
namespace jui::drawing {
template <class T> struct Point2 {
    T horizontal{}, vertical{};
    constexpr Point2() = default;
    constexpr Point2(T x, T y) : horizontal(x), vertical(y) {}
    template <class U> constexpr Point2(Point2<U> point) : horizontal(T(point.x())), vertical(T(point.y())) {}
    constexpr T x() const { return horizontal; }
    constexpr T y() const { return vertical; }
    constexpr void setX(T value) { horizontal = value; }
    constexpr void setY(T value) { vertical = value; }
    constexpr Point2 operator+(Point2 value) const { return {x() + value.x(), y() + value.y()}; }
    constexpr Point2 operator-(Point2 value) const { return {x() - value.x(), y() - value.y()}; }
    constexpr Point2 operator-() const { return {-x(), -y()}; }
    constexpr Point2 operator*(T factor) const { return {x() * factor, y() * factor}; }
    constexpr Point2 operator/(T divisor) const { return {x() / divisor, y() / divisor}; }
    Point2 &operator+=(Point2 value) { return *this = *this + value; }
    Point2 &operator-=(Point2 value) { return *this = *this - value; }
    constexpr bool operator==(Point2 value) const { return x() == value.x() && y() == value.y(); }
    constexpr bool operator!=(Point2 value) const { return !(*this == value); }
};
template <class T> struct Extent2 {
    T across{}, down{};
    constexpr Extent2() = default;
    constexpr Extent2(T width, T height) : across(width), down(height) {}
    constexpr T width() const { return across; }
    constexpr T height() const { return down; }
    constexpr bool operator==(Extent2 value) const { return width() == value.width() && height() == value.height(); }
    constexpr bool operator!=(Extent2 value) const { return !(*this == value); }
};
template <class T> struct Box2 {
    Point2<T> origin{};
    Extent2<T> extent{};
    constexpr Box2() = default;
    constexpr Box2(T x, T y, T width, T height) : origin(x, y), extent(width, height) {}
    constexpr Box2(Point2<T> point, Extent2<T> size) : origin(point), extent(size) {}
    template <class U> constexpr Box2(Box2<U> rect) : Box2(T(rect.x()), T(rect.y()), T(rect.width()), T(rect.height())) {}
    constexpr T x() const { return origin.x(); }
    constexpr T y() const { return origin.y(); }
    constexpr T width() const { return extent.width(); }
    constexpr T height() const { return extent.height(); }
    constexpr T left() const { return x(); }
    constexpr T top() const { return y(); }
    // Geometry uses half-open intervals, including integer hit boxes.
    constexpr T right() const { return x() + width(); }
    constexpr T bottom() const { return y() + height(); }
    constexpr Point2<T> topLeft() const { return origin; }
    constexpr Point2<T> center() const { return {x() + width() / 2, y() + height() / 2}; }
    constexpr Extent2<T> size() const { return extent; }
    constexpr bool empty() const { return width() <= 0 || height() <= 0; }
    constexpr bool contains(Point2<T> p) const { return p.x() >= x() && p.x() < right() && p.y() >= y() && p.y() < bottom(); }
    constexpr Box2 translated(T dx, T dy) const { return {x() + dx, y() + dy, width(), height()}; }
    constexpr Box2 translated(Point2<T> delta) const { return translated(delta.x(), delta.y()); }
    // The same size with its top-left at a point.
    constexpr Box2 moved(Point2<T> topLeft) const { return {topLeft.x(), topLeft.y(), width(), height()}; }
    // The box with two corners, in either order.
    static constexpr Box2 spanning(Point2<T> a, Point2<T> b) {
        return {a.x() < b.x() ? a.x() : b.x(), a.y() < b.y() ? a.y() : b.y(),
                a.x() < b.x() ? b.x() - a.x() : a.x() - b.x(), a.y() < b.y() ? b.y() - a.y() : a.y() - b.y()};
    }
    // Positive width and height with the same corners.
    constexpr Box2 normalized() const { return spanning(topLeft(), {right(), bottom()}); }
    constexpr bool intersects(Box2 other) const {
        return x() < other.right() && other.x() < right() && y() < other.bottom() && other.y() < bottom();
    }
    // The smallest box holding both; an empty box contributes nothing.
    constexpr Box2 united(Box2 other) const {
        if (other.empty()) return *this;
        if (empty()) return other;
        const T l = x() < other.x() ? x() : other.x(), t = y() < other.y() ? y() : other.y();
        const T r = right() > other.right() ? right() : other.right();
        const T b = bottom() > other.bottom() ? bottom() : other.bottom();
        return {l, t, r - l, b - t};
    }
    constexpr Box2 adjusted(T l, T t, T r, T b) const { return {x() + l, y() + t, width() + r - l, height() + b - t}; }
    constexpr Box2 intersected(Box2 other) const {
        const T a = x() > other.x() ? x() : other.x(), b = y() > other.y() ? y() : other.y();
        const T r = right() < other.right() ? right() : other.right();
        const T d = bottom() < other.bottom() ? bottom() : other.bottom();
        return {a, b, r > a ? r - a : T{}, d > b ? d - b : T{}};
    }
    constexpr bool operator==(Box2 value) const { return origin == value.origin && extent == value.extent; }
    constexpr bool operator!=(Box2 value) const { return !(*this == value); }
};
using Point = Point2<int>;
using FloatPoint = Point2<double>;
using Size = Extent2<int>;
using FloatSize = Extent2<double>;
using Box = Box2<int>;
using FloatBox = Box2<double>;

class Color {
public:
    constexpr Color() = default;
    constexpr Color(int r, int g, int b, int a = 255) : bits_(
        (uint32_t(r) << 24) | (uint32_t(g) << 16) | (uint32_t(b) << 8) | uint32_t(a)) {}
    static constexpr Color rgb(uint32_t value) { return Color(int(value >> 16), int((value >> 8) & 255), int(value & 255)); }
    constexpr uint32_t rgba() const { return bits_; }
    constexpr int red() const { return int(bits_ >> 24); }
    constexpr int green() const { return int((bits_ >> 16) & 255); }
    constexpr int blue() const { return int((bits_ >> 8) & 255); }
    constexpr int alpha() const { return int(bits_ & 255); }
    void setAlpha(int value) { bits_ = (bits_ & 0xffffff00u) | uint32_t(value < 0 ? 0 : value > 255 ? 255 : value); }
    constexpr bool operator==(Color other) const { return bits_ == other.bits_; }
    constexpr bool operator!=(Color other) const { return !(*this == other); }
private:
    uint32_t bits_ = 0;
};

// A theme color resolved once per theme generation: declare one per role,
// for example `static const Theme paper{"viewer-paper"};`, and use it where a
// Color is expected (rgba() gives the packed value). The theme owns the
// value; the optional fallback (RRGGBBAA, default transparent) only covers a
// missing token, so application code keeps no color literals.
class Theme {
public:
    constexpr Theme(const char *token, uint32_t fallback = 0) : token_(token), fallback_(fallback) {}
    uint32_t rgba() const { return color().rgba(); }
    Color color() const {
        const auto generation = jui_theme_generation();
        if (generation != generation_) {
            uint32_t value = fallback_;
            jui_theme_color(token_, &value);
            cached_ = value;
            generation_ = generation;
        }
        return Color(int(cached_ >> 24), int((cached_ >> 16) & 255), int((cached_ >> 8) & 255), int(cached_ & 255));
    }
    operator Color() const { return color(); }
private:
    const char *token_;
    uint32_t fallback_;
    mutable uint32_t cached_ = 0, generation_ = UINT32_MAX; // UI thread only.
};

class Curve;
// Records logical geometry into the host's current physical JUI frame.
class Paint {
public:
    Paint(JuiPainter *, JgeDevice *, Size pixels, Point origin, double scale);
    explicit Paint(const JuiCanvasDraw &frame) : Paint(frame.painter, frame.device,
        {int(frame.pixel_width), int(frame.pixel_height)}, {}, frame.scale) {}
    // save() keeps the clip and the coordinate mapping; restore() returns both.
    void save();
    void restore();
    // Later calls take coordinates u that map to the current logical ones as
    // (u - origin) * factor, as a camera does; widths, radii and text scale
    // with it. Undo it with restore() of a preceding save().
    void zoom(FloatPoint origin, double factor);
    void clipRect(FloatBox);
    JgeRect scissor(FloatBox) const;
    void fillRect(FloatBox, Color, double radius = 0, double stroke = 0);
    // Outer shadow with a CSS-style blur radius, in logical coordinates.
    void shadow(FloatBox, Color, double radius, FloatPoint offset, double blur);
    void line(FloatPoint, FloatPoint, Color, double width = 1);
    // Connected line segments through points; dash > 0 draws dash-long
    // marks with equal gaps along the whole path (logical units).
    void polyline(const FloatPoint *points, size_t count, Color, double width = 1, double dash = 0);
    void stroke(const Curve &, Color, double width = 1, double dash = 0);
    // A filled triangle, antialiased like the other shapes.
    void triangle(FloatPoint, FloatPoint, FloatPoint, Color);
    void pattern(FloatBox, JuiPaintKind, Color, double stroke, Color alternate = {});
    void image(FloatBox, const JgeTexture *);
    // Fills the box with a shader region (see jui_painter_region). Prefer
    // jui::drawing::Shader, which owns the device-bound shader for a view.
    void region(FloatBox, const JuiShader *, const void *parameters = nullptr, size_t bytes = 0);
    // One smooth shape over several boxes (see jui_painter_blob). Logical
    // units; any count (taller shapes are drawn in seamless bands).
    struct BlobStyle {
        Color fill, edge, glow;
        double radius = 4, blend = 6, edgeWidth = 0, glowRadius = 0;
    };
    void blob(const FloatBox *boxes, size_t count, const BlobStyle &);
    double scale() const { return scale_; }
    JgeStatus uploadBitmap(uint32_t width, uint32_t height, const void *pixels, size_t size,
                           uint32_t stride, JuiBitmap **out);
    void text(const JuiTextLayout *, FloatPoint, Color, bool overrideStyle = false);
    void text(const JuiTextLayout *, FloatPoint, Color, bool, const JgeRect *, size_t);
    JgeStatus status() const { return status_; }
    JgeDevice *device() const { return device_; }
    static JgeColor channels(Color);
private:
    void quad(JuiPaintKind, FloatBox, Color, Color, double radius, double stroke, JuiPaintTransform);
    FloatBox physical(FloatBox) const;
    JuiPainter *painter_;
    JgeDevice *device_;
    double scale_;
    FloatPoint origin_;
    JgeRect clip_;
    struct Saved { JgeRect clip; FloatPoint origin; double scale; };
    Saved saved_[12];
    size_t depth_ = 0;
    JgeStatus status_ = JGE_OK;
};

// Move-only ownership of a shaped label. Creating a font or layout is explicit.
template <class T, void (*Release)(T *)> class Handle {
public:
    Handle() = default;
    ~Handle() { reset(); }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    Handle(Handle &&other) noexcept : value_(other.value_) { other.value_ = nullptr; }
    Handle &operator=(Handle &&other) noexcept {
        if (this != &other) { reset(other.value_); other.value_ = nullptr; }
        return *this;
    }
    void reset(T *value = nullptr) { if (value_) Release(value_); value_ = value; }
    T *get() const { return value_; }
    explicit operator bool() const { return value_ != nullptr; }
private:
    T *value_ = nullptr;
};
struct Label {
    Handle<JuiTextLayout, jui_text_layout_destroy> layout;
    JuiTextLayoutInfo info{};
};
class Text {
public:
    void setFont(const char *family, float em, uint16_t weight = 400, uint16_t flags = 0);
    // A positive width wraps; flags add layout options such as JUI_TEXT_WRAP_INDENT.
    Label label(std::string_view text, float width = 0, const JuiTextSpan *styles = nullptr, size_t count = 0,
                uint32_t flags = 0) const;
    // Fit a single line at shaped cluster boundaries. Middle elision keeps the suffix.
    Label elide(std::string_view text, float width, bool middle = false) const;
    float advance() const { return metrics_.advance; }
    float lineHeight() const { return height_; }
    float ascent() const { return metrics_.ascent; }
private:
    Handle<JuiTextFormat, jui_text_format_destroy> format_;
    JuiFontMetrics metrics_{};
    float height_ = 0;
};
// Fixed-height virtual tree. The model lends one row at a time from its
// visible order. The control shapes only the viewport and keeps 64 labels.
struct TreeRow {
    std::string_view text;
    uint32_t depth = 0;
    bool branch = false, expanded = false, selected = false, muted = false;
};
struct TreeModel {
    void *state;
    bool (*read)(void *, int row, TreeRow &);
    void (*icon)(void *, int row, Paint &, Box) = nullptr;
};
enum class TreeAction { none, select, activate, openBranch, closeBranch };
struct TreeNavigation { TreeAction action = TreeAction::none; int row = -1; };
// A vector icon drawn through the painter. The SVG source is rasterized once
// per physical size and tint with jui_svg_rasterize and uploaded as one
// bitmap; draws reuse it. Call release() when the view drops its drawing
// resources (hide, device loss) so the texture leaves with the painter.
// A view's custom pixel shader. It creates its device-bound JuiShader on
// first draw (and again after the canvas device changes); call release()
// from the view's releaseDrawingResources(). The bytecode is borrowed and
// must outlive the object (FXC headers are static arrays).
class Shader {
public:
    explicit Shader(JgeShaderCode fragment) : fragment_(fragment) {}
    ~Shader() { release(); }
    Shader(const Shader &) = delete;
    Shader &operator=(const Shader &) = delete;
    // `parameters` arrive at b1; their size must be a multiple of 16 bytes.
    void draw(Paint &, FloatBox, const void *parameters = nullptr, size_t bytes = 0);
    void release();
    JgeStatus status() const { return status_; }
private:
    JgeShaderCode fragment_;
    JuiShader *shader_ = nullptr;
    JgeDevice *device_ = nullptr;
    JgeStatus status_ = JGE_OK;
};
// A chain of cubic Bezier segments (the QPainterPath subset Juicer draws:
// ropes, connectors and leader lines). It is flattened once into a cached
// polyline that length, sampling, hit testing, bounds and Paint::stroke share.
// Coordinates are the caller's (world or logical units).
class Curve {
public:
    Curve() = default;
    explicit Curve(FloatPoint start) : start_(start) {}
    void moveTo(FloatPoint start);       // Restart at a point, dropping the segments.
    void cubicTo(FloatPoint first, FloatPoint second, FloatPoint end);
    void lineTo(FloatPoint end);
    bool empty() const { return segments_.empty(); }
    FloatPoint start() const { return start_; }
    FloatPoint end() const;
    double length() const;
    FloatPoint pointAtLength(double distance) const; // Clamped to the ends.
    FloatPoint pointAt(double fraction) const;       // A fraction of the length, 0..1.
    double distance(FloatPoint) const;               // Nearest distance to the curve.
    FloatBox bounds() const;
    const std::vector<FloatPoint> &polyline() const;
private:
    struct Segment { FloatPoint first, second, end; };
    FloatPoint start_;
    std::vector<Segment> segments_;
    mutable std::vector<FloatPoint> flat_;
    mutable std::vector<double> lengths_;
};

class Icon {
public:
    Icon() = default;
    explicit Icon(std::string svg) : svg_(std::move(svg)) {}
    ~Icon() { release(); }
    Icon(const Icon &) = delete;
    Icon &operator=(const Icon &) = delete;
    void setSource(std::string svg);
    // A transparent tint keeps the SVG's own colors.
    void draw(Paint &, FloatBox, Color tint = {});
    void release();
private:
    std::string svg_;
    std::vector<uint8_t> pixels_;
    uint32_t width_ = 0, height_ = 0, tint_ = 0;
    JuiBitmap *texture_ = nullptr;
    bool failed_ = false;
};
class Tree {
public:
    void layout(Box, int rows, int rowHeight = 25);
    void invalidate();
    void setFont(const char *family, float em);
    void clear();
    Box bounds() const { return bounds_; }
    Box rowBox(int row) const;
    Box branchBox(int row, uint32_t depth) const;
    int hit(Point) const;
    int position() const { return scroll_.value; }
    void position(int);
    void reveal(int row);
    uint32_t scroll(const JuiInputEvent &, Point);
    TreeNavigation key(uint32_t virtualKey, int caret) const;
    void draw(Paint &, const TreeModel &, int hover, int caret, int drop, bool focused);
private:
    static constexpr int labelSlots = 64;
    struct Cached { int row = -1, width = 0; Label label; };
    Cached labels_[labelSlots];
    Text font_;
    Box bounds_{};
    JuiScrollBar scroll_{};
    int rows_ = 0, stride_ = 25;
    double wheel_ = 0;
    Box track() const;
    int indent(uint32_t depth) const;
};
} // namespace jui::drawing

#include <cstring>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
namespace jui {
using Task = std::function<void()>;

// Monotonic stopwatch. It is invalid until started; elapsed values of an
// invalid timer are zero. steady_clock uses QueryPerformanceCounter on Windows.
class ElapsedTimer final {
public:
    void start() noexcept { start_ = Clock::now(); valid_ = true; }
    // Milliseconds since the previous start, then starts again.
    int64_t restart() noexcept {
        const auto now = Clock::now();
        const auto value = valid_ ? milliseconds(now - start_) : 0;
        start_ = now;
        valid_ = true;
        return value;
    }
    int64_t elapsed() const noexcept { return valid_ ? milliseconds(Clock::now() - start_) : 0; }
    int64_t nsecsElapsed() const noexcept {
        return valid_ ? std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start_).count() : 0;
    }
    bool hasExpired(int64_t ms) const noexcept { return valid_ && ms >= 0 && elapsed() > ms; }
    bool isValid() const noexcept { return valid_; }
    void invalidate() noexcept { valid_ = false; }
private:
    using Clock = std::chrono::steady_clock;
    static int64_t milliseconds(Clock::duration value) noexcept {
        return std::chrono::duration_cast<std::chrono::milliseconds>(value).count();
    }
    Clock::time_point start_{};
    bool valid_ = false;
};

// Assigns a value for the current scope and restores the previous value when
// the scope ends, including by exception. Typical use: re-entrancy flags.
template <class T>
class ScopedValue final {
public:
    ScopedValue(T &target, T value) : target_(target), previous_(std::exchange(target, std::move(value))) {}
    ~ScopedValue() { target_ = std::move(previous_); }
    ScopedValue(const ScopedValue &) = delete;
    ScopedValue &operator=(const ScopedValue &) = delete;
private:
    T &target_;
    T previous_;
};

// Dotted numeric version such as 14.38.33130. parse reads leading segments
// separated by '.' and reports where it stopped, so callers can require a
// whole match or accept a suffix ("1.2.3-beta"). A longer version orders
// after its prefix even when the extra segments are zero (1.0 > 1); use
// normalized() to drop trailing zeros first. Segments are at most INT32_MAX.
class VersionNumber final {
public:
    VersionNumber() = default;
    explicit VersionNumber(std::vector<uint32_t> segments) : segments_(std::move(segments)) {}
    VersionNumber(std::initializer_list<uint32_t> segments) : segments_(segments) {}
    static VersionNumber parse(std::string_view text, size_t *end = nullptr);
    const std::vector<uint32_t> &segments() const noexcept { return segments_; }
    size_t size() const noexcept { return segments_.size(); }
    bool isNull() const noexcept { return segments_.empty(); }
    VersionNumber normalized() const;
    // True when this version's segments begin with all of `prefix`'s.
    bool startsWith(const VersionNumber &prefix) const noexcept;
    std::string text() const;
    static int compare(const VersionNumber &, const VersionNumber &) noexcept;
    friend bool operator==(const VersionNumber &a, const VersionNumber &b) noexcept { return compare(a, b) == 0; }
    friend bool operator!=(const VersionNumber &a, const VersionNumber &b) noexcept { return compare(a, b) != 0; }
    friend bool operator<(const VersionNumber &a, const VersionNumber &b) noexcept { return compare(a, b) < 0; }
    friend bool operator>(const VersionNumber &a, const VersionNumber &b) noexcept { return compare(a, b) > 0; }
    friend bool operator<=(const VersionNumber &a, const VersionNumber &b) noexcept { return compare(a, b) <= 0; }
    friend bool operator>=(const VersionNumber &a, const VersionNumber &b) noexcept { return compare(a, b) >= 0; }
private:
    std::vector<uint32_t> segments_;
};
using Dispatch = std::shared_ptr<JuiDispatch>;

// The current thread's message-only dispatcher. Keep a reference alive
// across any worker delivery. deliver can wait for space off the UI thread.
Dispatch uiDispatch();
bool post(const Dispatch &, Task) noexcept;
void deliver(JuiDispatch *, const std::atomic_bool &cancelled, Task) noexcept;

// Owner-thread timer on the thread's shared dispatch window. It is idle
// until started and holds no window or OS timer while stopped. A repeating
// timer rearms before its callback runs, so the callback may stop it or
// destroy its owner. Restarting replaces the pending deadline. Destruction
// cancels. Use only on the thread that started it.
class Timer final {
public:
    Timer() noexcept = default;
    explicit Timer(Task callback, uint32_t interval_ms = 0, bool repeating = false) noexcept;
    ~Timer();
    Timer(const Timer &) = delete;
    Timer &operator=(const Timer &) = delete;
    void setCallback(Task callback) noexcept { callback_ = std::move(callback); }
    void setInterval(uint32_t interval_ms) noexcept { interval_ = interval_ms; }
    void setRepeating(bool repeating) noexcept { repeating_ = repeating; }
    uint32_t interval() const noexcept { return interval_; }
    bool repeating() const noexcept { return repeating_; }
    bool start() noexcept;
    bool start(uint32_t interval_ms) noexcept { interval_ = interval_ms; return start(); }
    void stop() noexcept;
    bool active() const noexcept;
private:
    static void fire(void *) noexcept;
    Dispatch dispatch_;
    JuiTimer *timer_ = nullptr;
    Task callback_;
    uint32_t interval_ = 0;
    bool repeating_ = false;
};

// Owner-scoped deferred calls. post queues a task on the owner thread's
// dispatch window. Tasks run in order after pending messages and are
// dropped once the Deferred is destroyed, so `this` captures stay valid.
// sender() hands workers a copyable handle that queues owner-thread tasks
// with the same guarantee, so worker results and deferred calls share one
// ordered queue. A sender retries while the dispatch queue is full, for at
// most two seconds and only while the owner lives. Create the Deferred and
// call post and sender only on the owner thread.
class Deferred final {
    struct Token { std::atomic_bool closed{false}; };
public:
    class Sender final {
    public:
        Sender() noexcept = default;
        bool post(Task) const noexcept;
    private:
        friend class Deferred;
        std::weak_ptr<Token> owner_;
        Dispatch dispatch_;
    };
    Deferred() noexcept = default;
    ~Deferred();
    Deferred(const Deferred &) = delete;
    Deferred &operator=(const Deferred &) = delete;
    bool post(Task) noexcept;
    Sender sender() noexcept;
private:
    bool prepare() noexcept;
    std::shared_ptr<Token> alive_;
    Dispatch dispatch_;
};

// Owner-thread notification list: the JUI replacement for Qt signals.
// connect returns a Connection that disconnects when destroyed, so a
// subscriber's lifetime bounds its slot; release() keeps the slot for the
// signal's lifetime. notify calls a snapshot of the slots, so a slot may
// connect or disconnect (itself included) while it runs; a slot disconnected
// during notify is skipped. The name is notify because Qt defines `emit`.
class Connection final {
public:
    Connection() noexcept = default;
    explicit Connection(std::function<void()> disconnect) noexcept : disconnect_(std::move(disconnect)) {}
    Connection(Connection &&other) noexcept : disconnect_(std::exchange(other.disconnect_, nullptr)) {}
    Connection &operator=(Connection &&other) noexcept {
        if (this != &other) { disconnect(); disconnect_ = std::exchange(other.disconnect_, nullptr); }
        return *this;
    }
    Connection(const Connection &) = delete;
    Connection &operator=(const Connection &) = delete;
    ~Connection() { disconnect(); }
    void disconnect() noexcept { if (auto done = std::exchange(disconnect_, nullptr)) done(); }
    // Leave the slot connected for the lifetime of its signal.
    void release() noexcept { disconnect_ = nullptr; }
    bool connected() const noexcept { return bool(disconnect_); }
private:
    std::function<void()> disconnect_;
};

template<class... Args>
class Signal final {
    struct Slot {
        std::function<void(Args...)> call;
        bool connected = true;
    };
    using Slots = std::vector<std::shared_ptr<Slot>>;
public:
    Signal() = default;
    Signal(const Signal &) = delete;
    Signal &operator=(const Signal &) = delete;
    ~Signal() { for (auto &slot : *slots_) slot->connected = false; }
    [[nodiscard]] Connection connect(std::function<void(Args...)> call) {
        auto slot = std::make_shared<Slot>(Slot{std::move(call)});
        slots_->push_back(slot);
        return Connection([list = std::weak_ptr<Slots>(slots_), weak = std::weak_ptr<Slot>(slot)] {
            auto entry = weak.lock();
            if (!entry) return;
            entry->connected = false;
            if (auto entries = list.lock())
                entries->erase(std::remove(entries->begin(), entries->end(), entry), entries->end());
        });
    }
    void notify(Args... args) const {
        const auto snapshot = *slots_;
        for (const auto &slot : snapshot)
            if (slot->connected) slot->call(args...);
    }
    bool empty() const noexcept { return slots_->empty(); }
private:
    std::shared_ptr<Slots> slots_ = std::make_shared<Slots>();
};

// Lazy serial worker lane. The owner submits work and waits for it. Capacity
// counts executing and pending jobs. Preferred jobs pass work still queued.
// A background lane runs each job in Windows background mode, which lowers
// its CPU, disk and memory priority below interactive work.
enum class WorkPriority : unsigned char { normal, background };
class WorkQueue final {
public:
    explicit WorkQueue(std::size_t capacity, WorkPriority = WorkPriority::normal) noexcept;
    ~WorkQueue();
    WorkQueue(const WorkQueue &) = delete;
    WorkQueue &operator=(const WorkQueue &) = delete;
    bool submit(Task, bool preferred = false) noexcept;
    void wait() noexcept;
    // Drop jobs that have yet to start. A running job finishes normally.
    void clear() noexcept;
    // Running plus queued jobs. A snapshot for diagnostics, not admission.
    std::size_t outstanding() const noexcept;
private:
    struct State;
    const std::size_t capacity_;
    const WorkPriority priority_;
    std::unique_ptr<State> state_;
};

// Text of a Windows error code (GetLastError, HRESULT_CODE) in UTF-8,
// without the trailing line break; "Windows error N" when none exists.
std::string systemMessage(uint32_t code);

// A UTC instant in milliseconds since 1970. Local conversions and display
// use the current Windows time zone and locale.
class Time final {
public:
    enum class Zone { utc, local };
    struct Calendar {
        unsigned year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0, millisecond = 0;
        unsigned weekday = 0; // Sunday = 0.
        int offsetMinutes = 0; // Local time minus UTC.
    };
    constexpr explicit Time(int64_t milliseconds = 0) noexcept : milliseconds_(milliseconds) {}
    static Time now() noexcept;
    constexpr int64_t milliseconds() const noexcept { return milliseconds_; }
    std::optional<Calendar> calendar(Zone = Zone::utc) const noexcept;
    static std::optional<Time> fromCalendar(const Calendar &, Zone = Zone::utc) noexcept;
    // Offset-bearing ISO 8601 timestamps, with optional fractional seconds.
    static std::optional<Time> parseIso8601(std::string_view) noexcept;
    std::string iso8601(Zone = Zone::utc, bool milliseconds = false) const;
    // Omit formats for the user's short date and time. Explicit formats use
    // the Windows date and time pattern syntax.
    std::string localDate(std::wstring_view format = {}) const;
    std::string localClock(std::wstring_view format = {}) const;
    std::string localText() const;
private:
    int64_t milliseconds_;
};

// A parsed URI or relative reference. Component getters retain normalized
// percent escapes; query and fragment distinguish absent from empty.
class Url final {
public:
    static std::optional<Url> parse(std::string_view);
    // Build a URL with an authority. The host omits IPv6 brackets and the
    // path is decoded UTF-8.
    static std::optional<Url> build(std::string_view scheme, std::string_view host,
                                    std::optional<uint16_t> port = {}, std::string_view path = {});
    std::optional<Url> resolved(std::string_view reference) const;
    std::string encoded() const;
    bool hasAuthority() const noexcept { return authority_; }
    const std::string &scheme() const noexcept { return scheme_; }
    const std::string &host() const noexcept { return host_; }
    std::optional<uint16_t> port() const noexcept { return port_; }
    const std::string &path() const noexcept { return path_; }
    const std::optional<std::string> &query() const noexcept { return query_; }
    const std::optional<std::string> &fragment() const noexcept { return fragment_; }
    // Percent encoding for one decoded component. Only unreserved bytes
    // stay literal. Decoding checks each escape and preserves '+'.
    static std::string percentEncode(std::string_view);
    static std::optional<std::string> percentDecode(std::string_view);
    // Address-bar text: an absolute URL, or a host and path that gets http://.
    static std::optional<Url> fromUserInput(std::string_view);
    // Query items are name=value pairs separated by '&'. The value is the
    // decoded text of the first item with the name.
    std::optional<std::string> queryItem(std::string_view name) const;
    void removeQueryItems(std::string_view name);
    void addQueryItem(std::string_view name, std::string_view value);
    void setPath(std::string_view decoded);
    void setQuery(std::optional<std::string> encoded) { query_ = std::move(encoded); }
    void setFragment(std::optional<std::string> encoded) { fragment_ = std::move(encoded); }
    // The address with percent escapes decoded where the result stays valid
    // UTF-8, for display only.
    std::string display() const;
    bool operator==(const Url &other) const { return encoded() == other.encoded(); }
    bool operator!=(const Url &other) const { return !(*this == other); }
private:
    std::string scheme_, host_, path_;
    std::optional<uint16_t> port_;
    std::optional<std::string> query_, fragment_;
    bool authority_ = false;
};

// Win32 dynamic library opened by UTF-8 path. Symbols borrow the loaded
// module and are valid until close. error() returns a Windows error code.
class Library final {
public:
    using Symbol = void (*)();
    Library() = default;
    ~Library() { close(); }
    Library(const Library &) = delete;
    Library &operator=(const Library &) = delete;
    bool open(std::string_view path);
    void close() noexcept;
    Symbol symbol(const char *name) noexcept;
    bool isOpen() const noexcept { return module_ != nullptr; }
    uint32_t error() const noexcept { return error_; }
private:
    void *module_ = nullptr;
    uint32_t error_ = 0;
};

// UTF-8 text operations that replace QString's: whitespace is ASCII space,
// tab, CR, LF, VT and FF. fold() is Unicode lowercase folding (the invariant
// locale, as QString::toCaseFolded), for case-insensitive comparison and
// search keys.
namespace text {
bool startsWith(std::string_view text, std::string_view prefix) noexcept;
bool endsWith(std::string_view text, std::string_view suffix) noexcept;
// ASCII letters or underscore followed by ASCII letters, digits or underscore.
bool isIdentifier(std::string_view text) noexcept;
// Checks for a well-formed sequence of UTF-8 bytes, including empty text.
bool isUtf8(std::string_view text) noexcept;
// Convert Windows text without changing separators or other characters.
std::string fromWide(std::wstring_view text);
std::string fromLocalBytes(std::string_view text);
std::string_view trimmed(std::string_view text) noexcept;
// Trimmed, with each internal whitespace run replaced by one space.
std::string simplified(std::string_view text);
// Parts between separators; skipEmpty drops empty parts.
std::vector<std::string_view> split(std::string_view text, char separator, bool skipEmpty = false);
std::string joined(const std::vector<std::string> &parts, std::string_view separator);
std::string replaced(std::string_view text, std::string_view from, std::string_view to);
std::string fold(std::string_view text);
// True when needle occurs in text, ignoring case.
bool containsFolded(std::string_view text, std::string_view needle);
// At most maxBytes of text, cut on a UTF-8 character boundary, followed by
// the ellipsis when anything was removed.
std::string clipped(std::string_view text, size_t maxBytes, std::string_view ellipsis = "\xE2\x80\xA6");
// Numbers for display in the user's locale (digit grouping, decimal and
// negative sign through GetNumberFormatEx), like QLocale().toString(qint64).
std::string localInteger(int64_t value);
// A byte count in IEC units with two decimals, like
// QLocale().formattedDataSize(bytes, 2): "1.50 KiB", "3.00 GiB"; below
// 1024 it is "N bytes" ("1 byte").
std::string dataSize(int64_t bytes);
}

// The system chooser (jui_file_dialog) for C++ callers. owner is a native
// window on this thread or nullptr; the result is a UTF-8 path with '/'
// separators, or nullopt when the user cancels or the dialog fails.
std::optional<std::string> chooseFile(void *owner, JuiFileDialogMode mode, std::string_view title,
                                      std::string_view initial = {},
                                      std::initializer_list<JuiFileFilter> filters = {},
                                      const char *defaultExtension = nullptr);

// One environment variable of this process in UTF-8; nullopt when unset.
// ProcessEnvironment::current() copies the whole block for child processes.
std::optional<std::string> environmentVariable(std::string_view name);

// A full-size image for viewers (thumbnails use jui_raster_thumbnail).
struct DecodedImage {
    uint32_t width = 0, height = 0;           // Logical size after EXIF orientation.
    uint32_t pixelWidth = 0, pixelHeight = 0; // Extent of bgra; smaller when fitted.
    const char *format = "";                  // "PNG", "JPEG", "SVG", ... (static text)
    const char *error = nullptr;              // Static reason when decoding failed.
    std::vector<uint8_t> bgra;                // Premultiplied, tightly packed rows.
};
// Decodes the first frame of the image file at a UTF-8 path on the calling
// thread: rasters through any installed Windows codec with EXIF orientation,
// `.svg` files (at most 4 MiB, <style> sheets applied) through the system
// SVG renderer at their intrinsic size. Pixels are fitted into 4 Mi pixels
// and 8192 per edge; width and height still report the full size. On
// failure bgra is empty and error is set; on cancellation both are empty.
// Initializes COM for the call when the thread has not.
// A smaller edge limit lets inline previews use a bounded raster cache.
DecodedImage decodeImage(std::string_view path, const std::atomic<bool> *cancelled = nullptr,
                         uint32_t maxEdge = 8192);
// Decode bytes read from an admitted file handle.
DecodedImage decodeImageBytes(std::string_view bytes,bool svg,const std::atomic<bool> *cancelled,
                              uint32_t maxEdge);

namespace filesystem {
enum class UserFolder { localData, documents };
std::wstring userFolder(UserFolder);
// The running executable's containing directory, in UTF-8.
std::string applicationDirectory();
// Look up Windows binaries and command scripts in PATH order. Absolute
// paths are checked directly. An empty result means no matching file.
std::wstring findExecutable(std::wstring_view name);

struct DirectoryItem {
    std::string path, name;
    bool directory = false;
    int64_t bytes = -1, modified = 0;
};
struct DirectoryPage {
    std::vector<DirectoryItem> items;
    uint64_t offset = 0, total = 0;
    bool found = false;
    std::string error;
};
// Enumerate bounded pages of counted UTF-8 paths. An empty root lists
// drives. findName locates the page containing a particular child name.
DirectoryPage listDirectory(std::string_view root, uint64_t skip, size_t limit,
                            const std::atomic_bool *cancelled = nullptr, std::string_view findName = {});
std::string pathIdentity(std::string_view path);
std::string parentPath(std::string_view path);

// Path text. Inputs may use '/' or ''; results use '/' and UTF-8, like the
// rest of this namespace. Comparisons follow Windows: case-insensitive.
// cleanPath resolves "." and "..", merges separators and drops a trailing
// separator except at a root ("C:/", "/", "//server/share").
std::string cleanPath(std::string_view path);
// base/child, unless child is absolute or base is empty. Only base is cleaned.
std::string joinPath(std::string_view base, std::string_view child);
// Absolute and clean, resolved against the current directory.
std::string absolutePath(std::string_view path);
// path relative to the directory base ("../x"). Paths on different roots
// return the absolute path.
std::string relativePath(std::string_view base, std::string_view path);
bool isAbsolutePath(std::string_view path) noexcept;
bool samePath(std::string_view a, std::string_view b);
// Name parts of "dir/archive.tar.gz": fileName "archive.tar.gz", suffix
// "gz", completeSuffix "tar.gz", baseName "archive", completeBaseName
// "archive.tar".
std::string fileName(std::string_view path);
std::string suffix(std::string_view path);
std::string completeSuffix(std::string_view path);
std::string baseName(std::string_view path);
std::string completeBaseName(std::string_view path);
std::string nativePath(std::string_view path);   // '' separators
// Wildcard match of one name or relative path: '*' matches any run and '?'
// one character, neither crossing '/'; "[abc]", "[a-z]" and "[!x]" match one
// character from a set. ASCII letters compare without case, as on Windows.
bool matchName(std::string_view pattern, std::string_view name) noexcept;
// True when path is base or lies inside it (case-insensitive, lexical).
bool isWithin(std::string_view base, std::string_view path);
// The absolute path in the form Win32 file calls take: native separators and
// the \\?\ (or \\?\UNC\) prefix, which lifts the MAX_PATH limit.
std::wstring systemPath(std::string_view path);
// file: URLs in the form editors and language servers exchange:
// "C:/a b/x#1.cpp" -> "file:///C:/a b/x%231.cpp", "//host/share/x" ->
// "file://host/share/x". Only '%', '#' and '?' are escaped, matching Qt's
// QUrl::fromLocalFile(path).toString(). localFile reverses it (decoding every
// %XX) and returns empty for a URL that is not a file URL.
std::string fileUrl(std::string_view path);
std::string localFile(std::string_view url);
std::wstring widePath(std::string_view path);    // UTF-16 for Win32 calls
std::string utf8Path(std::wstring_view path);    // UTF-8, '/' separators

// File access. status does not follow a final reparse point; `link` marks
// symbolic links and junctions. modified and created (birth time) are
// milliseconds since 1970 UTC.
struct FileStatus {
    bool exists = false, directory = false, file = false, link = false;
    int64_t bytes = -1, modified = 0, created = 0;
};
FileStatus status(std::string_view path) noexcept;
bool exists(std::string_view path) noexcept;
bool isFile(std::string_view path) noexcept;
bool isDirectory(std::string_view path) noexcept;
// Final path with links resolved; empty when the path does not exist.
std::string canonicalPath(std::string_view path);
// createDirectory fails if the path exists; createDirectories succeeds when
// the directory already exists.
std::error_code createDirectory(std::string_view path);
std::error_code createDirectories(std::string_view path);
std::error_code removeFile(std::string_view path);
// Removes a directory tree. Links inside it are removed, never followed.
std::error_code removeTree(std::string_view path);
// Neither operation replaces an existing destination.
std::error_code renamePath(std::string_view from, std::string_view to);
std::error_code copyFile(std::string_view from, std::string_view to);
// Whole file, or nothing if it cannot be read or exceeds `limit` bytes.
std::optional<std::string> readFile(std::string_view path, size_t limit);
// Bytes this user may still write on the volume holding an existing path
// (quota-aware, like QStorageInfo::bytesAvailable); nullopt on failure.
std::optional<uint64_t> availableSpace(std::string_view path);
// Windows Content Type for the final extension, or application/octet-stream.
std::string mimeType(std::string_view path);

// An exclusive byte-range lock. A timeout of zero makes one attempt. The
// lock file may remain on disk so every contender opens the same file.
class FileLock final {
public:
    explicit FileLock(std::string_view path) : path_(path) {}
    ~FileLock() { unlock(); }
    FileLock(const FileLock &) = delete;
    FileLock &operator=(const FileLock &) = delete;
    bool tryLock(uint32_t timeoutMilliseconds = 0);
    bool isLocked() const noexcept { return handle_ != nullptr; }
    void unlock() noexcept;
    std::error_code error() const noexcept { return error_; }
private:
    std::string path_;
    void *handle_ = nullptr;
    std::error_code error_;
};

// A new empty folder under the user's temporary directory, removed with its
// contents when the object is destroyed. path() is empty if creation failed.
// An open file (QFile replacement). Readers share read, write and delete
// access; create makes a new file and fails if the name exists. Reads return
// the byte count, 0 at the end and -1 on failure.
class File final {
public:
    enum class Mode { read, create };
    File() = default;
    File(std::string_view path, Mode mode) { open(path, mode); }
    ~File() { close(); }
    File(File &&other) noexcept : handle_(std::exchange(other.handle_, nullptr)), error_(other.error_) {}
    File &operator=(File &&other) noexcept {
        if (this != &other) { close(); handle_ = std::exchange(other.handle_, nullptr); error_ = other.error_; }
        return *this;
    }
    File(const File &) = delete;
    File &operator=(const File &) = delete;
    bool open(std::string_view path, Mode);
    bool isOpen() const noexcept { return handle_ != nullptr; }
    // The Windows error of the last failed call.
    std::error_code error() const noexcept { return error_; }
    void close() noexcept;
    int64_t read(char *out, size_t size) noexcept;
    bool readExact(char *out, size_t size) noexcept;
    // The rest of the file; nullopt on a read error or more than limit bytes.
    std::optional<std::string> readAll(size_t limit);
    bool write(std::string_view bytes) noexcept;
    bool rewind() noexcept;
    // Flush to the device (FlushFileBuffers) before publishing the file.
    bool flush() noexcept;
    int64_t size() const noexcept;
    std::string finalPath() const;
private:
    void *handle_ = nullptr;
    std::error_code error_;
};

class TemporaryDirectory final {
public:
    TemporaryDirectory();
    ~TemporaryDirectory();
    TemporaryDirectory(const TemporaryDirectory &) = delete;
    TemporaryDirectory &operator=(const TemporaryDirectory &) = delete;
    bool valid() const noexcept { return !path_.empty(); }
    const std::string &path() const noexcept { return path_; }
    std::string filePath(std::string_view relative) const { return joinPath(path_, relative); }
private:
    std::string path_;
};

// A same-directory transaction for replacing one file. Destruction discards
// an uncommitted stage. commit closes the stage and returns the publish error.
class AtomicFile final {
public:
    enum class Replace { overwrite, existing, create };
    static std::unique_ptr<AtomicFile> open(std::wstring_view path, std::error_code &, bool createParents = false);
    ~AtomicFile();
    AtomicFile(const AtomicFile &) = delete;
    AtomicFile &operator=(const AtomicFile &) = delete;
    std::error_code append(std::string_view) noexcept;
    std::error_code flush() noexcept;
    std::error_code rewind() noexcept;
    std::optional<size_t> read(char *, size_t) noexcept;
    std::error_code commit(Replace = Replace::overwrite) noexcept;
private:
    struct State;
    explicit AtomicFile(std::unique_ptr<State>);
    std::unique_ptr<State> state_;
};

std::error_code writeFileAtomic(std::wstring_view path, std::string_view bytes, bool createParents = false);
}

struct ProcessVariable {
    std::wstring name;
    std::optional<std::wstring> value; // No value removes the inherited variable.
};

struct ProcessEnvironment {
    std::vector<std::pair<std::wstring, std::wstring>> entries;
    static ProcessEnvironment current();
    std::wstring_view value(std::wstring_view name) const;
};

struct ProcessOptions {
    std::wstring executable, directory;
    std::vector<std::wstring> arguments;
    std::vector<ProcessVariable> environment;
    std::string input;
    size_t output_limit = 2 * 1024 * 1024;
    size_t error_limit = 64 * 1024;
    uint32_t timeout_ms = 30000; // Zero waits until exit or explicit cancellation.
    bool terminate_on_limit = true;
    bool observe_error = false;
    // Use a native argument tail only for executables with their own parser.
    // It is mutually exclusive with arguments. The executable is still explicit.
    std::wstring native_arguments;
    size_t process_memory_limit = 0; // Private commit limit per process in the job, in bytes.
    bool capture_tail = false;
};

enum class ProcessStatus { exited, invalid_argument, launch_failed, io_failed, timed_out, cancelled, output_limit };
struct ProcessResult {
    ProcessStatus status = ProcessStatus::launch_failed;
    uint32_t exit_code = 0, system_error = 0;
    std::string output, error;
    bool output_truncated = false, error_truncated = false;
    bool ok() const { return status == ProcessStatus::exited && exit_code == 0; }
};

// Run a noninteractive executable by absolute path. The runner closes stdin
// after the supplied bytes and captures stdout and stderr with separate limits.
class Process final {
public:
    using Completion = std::function<void(ProcessResult)>;
    // Blocking runs belong on a worker or in a command-line application.
    static ProcessResult run(ProcessOptions);
    // Start and destroy the handle on the dispatch owner's thread. Completion
    // runs there after cleanup. Destruction cancels silently; cancel reports
    // a cancelled result if the process has not already completed.
    static std::unique_ptr<Process> start(ProcessOptions, JuiDispatch *, Completion);
    ~Process();
    Process(const Process &) = delete;
    Process &operator=(const Process &) = delete;
    void cancel();
    bool waitForExit(uint32_t timeout_ms) const; // Waits for cleanup, independently of UI delivery.
    std::string errorOutput() const; // Published prefix when observe_error is set.
private:
    struct State;
    explicit Process(std::shared_ptr<State>);
    std::shared_ptr<State> state_;
};

struct PromptButton {
    std::string label;
    bool destructive = false;
};

struct PromptOptions {
    std::string title, message, field;
    std::optional<std::string> input;
    size_t inputCapacity = 4096;
    std::vector<std::string> choices;
    std::vector<PromptButton> buttons;
    uint32_t selected = 0;
    bool cancel = true;
    bool primaryFocus = false;
    bool modal = true;

    struct WorkspaceContext { std::string path, detail; };
    std::optional<WorkspaceContext> workspace;
    // A modal decision above the owner's client. The path and consequence
    // are rendered separately from the message. Cancel receives focus.
    static PromptOptions workspaceConfirmation(std::string title, std::string message,
                                               std::string path, std::string detail, std::string accept);

    // The common forms. A notice has one OK button and no Cancel; the others
    // put their accept button beside Cancel. choose and ask show the label
    // above the list or field; the result carries choice or text.
    static PromptOptions notice(std::string title, std::string message) {
        PromptOptions options;
        options.title = std::move(title);
        options.message = std::move(message);
        options.cancel = false;
        options.buttons.push_back({"OK"});
        return options;
    }
    static PromptOptions confirm(std::string title, std::string message, std::string accept,
                                 bool destructive = false) {
        PromptOptions options;
        options.title = std::move(title);
        options.message = std::move(message);
        options.buttons.push_back({std::move(accept), destructive});
        return options;
    }
    static PromptOptions choose(std::string title, std::string label, std::vector<std::string> choices,
                                std::string accept, uint32_t selected = 0) {
        PromptOptions options;
        options.title = std::move(title);
        options.message = options.field = std::move(label);
        options.selected = choices.empty() ? 0 : std::min<uint32_t>(selected, uint32_t(choices.size() - 1));
        options.choices = std::move(choices);
        options.buttons.push_back({std::move(accept)});
        return options;
    }
    static PromptOptions ask(std::string title, std::string label, std::string initial, std::string accept) {
        PromptOptions options;
        options.title = std::move(title);
        options.message = options.field = std::move(label);
        options.input = std::move(initial);
        options.buttons.push_back({std::move(accept)});
        return options;
    }
};

struct PromptResult {
    size_t button;
    std::string text;
    uint32_t choice;
};

// A bounded form for owned messages, text entry and choices. The caller keeps
// an asynchronous prompt alive and supplies its owner-thread dispatch queue.
class Prompt final {
public:
    using Finish = std::function<void(std::optional<PromptResult>)>;
    static std::unique_ptr<Prompt> open(void *owner, PromptOptions, Finish, JuiDispatch *);
    static std::optional<PromptResult> run(void *owner, PromptOptions);
    ~Prompt();
    Prompt(const Prompt &) = delete;
    Prompt &operator=(const Prompt &) = delete;
    bool isOpen() const;
private:
    Prompt() = default;
    std::optional<PromptResult> result() const;
    static Prompt &self();
    static void view();
    static void workspaceView();
    static void workspaceCard();
    static void workspaceBody();
    static void content();
    static void actions();
    static void accept();
    static void submit();
    static int lifecycle(void *, uint32_t);

    PromptOptions options_;
    std::vector<std::string> messageRows_;
    std::vector<const char *> choiceLabels_;
    std::vector<char> input_;
    Finish finish_;
    JuiWindow *window_ = nullptr;
    JuiDispatch *dispatch_ = nullptr;
    std::optional<size_t> accepted_;
    float bodyScroll_ = 0, choiceScroll_ = 0;
    float messageScroll_ = 0, messageX_ = 0, messageWidth_ = 0;
    uint32_t messageSelection_ = JUI_NO_SELECTION;
    bool virtualMessage_ = false;
};

// Accepts the latest layout from a view that supplies the pane rectangles.
// The controller owns capture, tooltips, cursor feedback and drag coalescing.
class SplitInput final {
public:
    struct View {
        JuiSplitItem *items;
        size_t count;
        int width, height;
        double scale;
        bool horizontal;
    };
    struct Host {
        void *state;
        View (*view)(void *);
        bool (*enabled)(void *, size_t);
        const char *(*hint)(void *, size_t);
        void (*moved)(void *);
        void (*dragging)(void *, bool);
        void (*activated)(void *, size_t);
        void (*redraw)(void *);
    };
    struct Grip {
        double x, y, width, height;
        bool highlighted;
    };
    explicit SplitInput(Host host) : host_(host) {}
    ~SplitInput();
    SplitInput(const SplitInput &) = delete;
    SplitInput &operator=(const SplitInput &) = delete;
    bool attach(void *window);
    void detach();
    void cancel();
    bool grip(size_t divider, Grip &bounds) const;
    // Also used by hosts that provide keyboard or accessibility actions.
    bool resizeDivider(size_t divider, int32_t delta);
private:
    bool enabled(size_t) const;
    bool input(JuiInputPort *, const JuiInputEvent &);
    void move(int32_t position, bool aligned);
    void finish();
    void redraw() const;
    Host host_;
    void *window_ = nullptr;
    JuiInputPort *input_ = nullptr;
    JuiTooltip *tip_ = nullptr;
    size_t dragging_ = 0, hovered_ = 0, hinted_ = 0;
    int32_t grab_ = 0;
};

// One modeless command popup. Flyouts share its HWND and focus lifetime.
// Dispatch queues completion on the owner thread, after the popup call unwinds.
class CommandMenu final {
public:
    using Action = std::function<void()>;
    using Dispatch = std::function<void(Action)>;
    enum class Check : uint8_t { none, unchecked, checked };
    struct Item {
        std::string label;
        Action run;
        std::vector<Item> children;
        bool enabled = true;
        Check check = Check::none;
        const JuiEmbeddedFile *icon = nullptr;
        bool current = false;
        std::string tooltip;
        bool separator = false;
    };
    // Anchor coordinates are client DIPs. Use openAtScreen for screen pixels.
    static std::shared_ptr<CommandMenu> open(void *anchor, drawing::Point local, const char *title,
        std::vector<Item>, Dispatch, Action closed = {}, uint32_t width = 304);
    static std::shared_ptr<CommandMenu> openAtScreen(void *anchor, drawing::Point screen, const char *title,
        std::vector<Item>, Dispatch, Action closed = {}, uint32_t width = 304);
    enum class ControlEdge { below, above };
    // Align the menu's right edge to a visible named control in this view.
    static std::shared_ptr<CommandMenu> openForControl(JuiWindow *, const char *id, ControlEdge, const char *title,
        std::vector<Item>, Dispatch, Action closed = {}, uint32_t width = 304);
    ~CommandMenu();
    CommandMenu(const CommandMenu &) = delete;
    CommandMenu &operator=(const CommandMenu &) = delete;
    void close();
    void dismiss();
    // Programmatic activation (automation, accessibility clients, tests):
    // the rows of the current level and choosing one as a click would.
    size_t count() const;
    const Item *item(uint32_t row) const;
    void choose(uint32_t row);
private:
    CommandMenu(std::vector<Item>, Dispatch, Action);
    bool show(void *, drawing::Point, const char *, uint32_t);
    void finish();
    void back();
    void queueFlyout(uint32_t parent, bool focus, uint32_t delay);
    void showFlyout(uint32_t parent, bool focus);
    bool hover(const JuiInputEvent &);
    void rootList();
    void flyoutList();
    static void view();
    static int row(void *, uint32_t, JuiListRow *);
    static void action(void *, uint32_t, uint32_t);
    static int flyoutRow(void *, uint32_t, JuiListRow *);
    static void flyoutAction(void *, uint32_t, uint32_t);
    static int event(void *, uint32_t);
    static bool key(void *, JuiInputPort *, const JuiInputEvent *);
    struct Page { const std::vector<Item> *items; uint32_t parentRow; };
    std::vector<Item> root_;
    std::vector<Page> pages_;
    Dispatch afterClose_;
    Action command_, closed_;
    uint32_t selected_ = 0;
    float scroll_ = 0, flyoutScroll_ = 0;
    uint32_t flyoutParent_ = JUI_NO_SELECTION, flyoutSelected_ = 0;
    uint32_t requestedParent_ = JUI_NO_SELECTION, width_ = 0;
    bool flyoutLeft_ = false, flyoutFocused_ = false, focusRequest_ = false;
    int rootX_ = 0, rootY_ = 0, rootWidth_ = 0, rootHeight_ = 0;
    JuiTimer *flyoutTimer_ = nullptr;
    uint64_t revision_ = 1;
    JuiWindow *window_ = nullptr;
    JuiInputPort *input_ = nullptr;
};
// A searchable command palette (Ctrl+K style): a text field over a list of
// commands that narrows as you type. Matching is case-insensitive and fuzzy
// (the typed letters in order; consecutive letters and word starts rank
// higher, then the caller's order). Up/Down move, Enter runs, Escape closes.
// The popup sits centred near the top of the anchor's top-level window.
// Commands run through Dispatch after the popup has closed and focus is back,
// like jui::CommandMenu.
class CommandPalette final {
public:
    using Action = std::function<void()>;
    using Dispatch = std::function<void(Action)>;
    struct Item {
        std::string label;  // what is searched and shown
        std::string detail; // shown dimmed after the label: a shortcut or group
        Action run;
        bool enabled = true;
    };
    static std::shared_ptr<CommandPalette> open(void *anchor, const char *title, std::vector<Item>, Dispatch,
                                                Action closed = {}, uint32_t width = 560);
    ~CommandPalette();
    CommandPalette(const CommandPalette &) = delete;
    CommandPalette &operator=(const CommandPalette &) = delete;
    void close();
    void dismiss();
    // The visible (filtered) rows, for automation and tests.
    size_t count() const { return matches_.size(); }
    const Item *item(uint32_t row) const;
    void filter(std::string_view query);
    void choose(uint32_t row);
    // Fuzzy score of query against text; negative when it does not match.
    static int score(std::string_view query, std::string_view text);
private:
    CommandPalette(std::vector<Item>, Dispatch, Action);
    bool show(void *anchor, const char *title, uint32_t width);
    void finish();
    static void view();
    static int row(void *, uint32_t, JuiListRow *);
    static void action(void *, uint32_t, uint32_t);
    static bool key(void *, JuiInputPort *, const JuiInputEvent *);
    static int event(void *, uint32_t);
    std::vector<Item> items_;
    std::vector<uint32_t> matches_;
    std::string rowText_;
    Dispatch afterClose_;
    Action command_, closed_;
    char query_[256]{};
    uint32_t selected_ = 0;
    float scroll_ = 0;
    uint64_t revision_ = 0;
    JuiWindow *window_ = nullptr;
    JuiInputPort *input_ = nullptr;
};

inline void tabs(const char *label, const JuiTabItem *items, uint32_t count,
                 uint32_t &selected, const JuiTabsOptions *options = nullptr) {
    jui_tabs(label, items, count, &selected, options);
}
// Owns the native registration. Reset it before releasing callback state.
class DropTarget {
public:
    DropTarget() = default;
    ~DropTarget() { reset(); }
    DropTarget(const DropTarget &) = delete;
    DropTarget &operator=(const DropTarget &) = delete;
    JgeStatus bind(void *window, JuiDropCallback callback, void *state) {
        reset();
        return jui_win32_drop_target(window, callback, state, &target_);
    }
    void reset() { jui_drop_target_destroy(std::exchange(target_, nullptr)); }
    void *window() const { return jui_drop_target_window(target_); }
private:
    JuiDropTarget *target_ = nullptr;
};

// Writable storage keeps distinct type addresses under identical COMDAT folding.
template<class T> inline unsigned char dragType;

class DragData {
public:
    explicit DragData(const JuiDragData *data) : data_(data) {}
    bool has(const char *format) const { return jui_drag_has(data_, format); }
    const char *const *paths(size_t &count) const { return jui_drag_paths(data_, &count); }
    std::string_view text() const {
        size_t bytes = 0;
        const auto *text = jui_drag_text(data_, &bytes);
        return text ? std::string_view{text, bytes} : std::string_view{};
    }
    std::string_view bytes(const char *format) const {
        size_t bytes = 0;
        const auto *data = jui_drag_bytes(data_, format, &bytes);
        return data ? std::string_view{static_cast<const char *>(data), bytes} : std::string_view{};
    }
    uint32_t preferred() const { return jui_drag_preferred(data_); }
    template<class T> const T *local() const {
        return static_cast<const T *>(jui_drag_local_context(data_, &dragType<T>));
    }
private:
    const JuiDragData *data_;
};

inline uint32_t drag(const JuiDragSource &source) { return jui_win32_drag(&source); }
template<class T> uint32_t drag(JuiDragSource source, const T &local) {
    source.local_context = &local;
    source.local_type = &dragType<T>;
    return drag(source);
}

// Owning C++ view of JuiSettings. Lists are text values joined by U+001F.
class Settings {
public:
    Settings() = default;
    explicit Settings(const std::string &utf8Path) { jui_settings_open(utf8Path.c_str(), &store_); }
    ~Settings() { jui_settings_close(store_); }
    Settings(const Settings &) = delete;
    Settings &operator=(const Settings &) = delete;
    Settings(Settings &&other) noexcept : store_(std::exchange(other.store_, nullptr)) {}
    Settings &operator=(Settings &&other) noexcept {
        if (this != &other) { jui_settings_close(store_); store_ = std::exchange(other.store_, nullptr); }
        return *this;
    }
    explicit operator bool() const { return store_ != nullptr; }
    JuiSettings *get() const { return store_; }

    bool contains(std::string_view key) const { return jui_settings_kind(store_, key.data(), key.size()) != JUI_SETTING_NONE; }
    bool flag(std::string_view key, bool fallback = false) const { return jui_settings_flag(store_, key.data(), key.size(), fallback); }
    int64_t number(std::string_view key, int64_t fallback = 0) const { return jui_settings_number(store_, key.data(), key.size(), fallback); }
    std::string text(std::string_view key, std::string_view fallback = {}) const {
        if (jui_settings_kind(store_, key.data(), key.size()) == JUI_SETTING_NONE) return std::string(fallback);
        return read<std::string>(key);
    }
    std::vector<uint8_t> bytes(std::string_view key) const { return read<std::vector<uint8_t>>(key); }
    std::vector<std::string> list(std::string_view key) const {
        const auto joined = text(key);
        std::vector<std::string> out;
        if (joined.empty()) return out;
        size_t start = 0;
        for (size_t at; (at = joined.find('\x1f', start)) != std::string::npos; start = at + 1)
            out.push_back(joined.substr(start, at - start));
        out.push_back(joined.substr(start));
        return out;
    }
    void setFlag(std::string_view key, bool value) { jui_settings_set_flag(store_, key.data(), key.size(), value); }
    void setNumber(std::string_view key, int64_t value) { jui_settings_set_number(store_, key.data(), key.size(), value); }
    void setText(std::string_view key, std::string_view value) { jui_settings_set_text(store_, key.data(), key.size(), value.data(), value.size()); }
    void setBytes(std::string_view key, const void *data, size_t size) { jui_settings_set_bytes(store_, key.data(), key.size(), data, size); }
    void setList(std::string_view key, const std::vector<std::string> &values) {
        std::string joined;
        for (size_t i = 0; i < values.size(); ++i) { if (i) joined += '\x1f'; joined += values[i]; }
        setText(key, joined);
    }
    void remove(std::string_view key) { jui_settings_remove(store_, key.data(), key.size()); }
    void removeGroup(std::string_view prefix) { jui_settings_remove_group(store_, prefix.data(), prefix.size()); }
    bool flush() { return jui_settings_flush(store_); }
private:
    template <class T> T read(std::string_view key) const {
        T out(jui_settings_read(store_, key.data(), key.size(), nullptr, 0), typename T::value_type{});
        if (!out.empty()) out.resize(jui_settings_read(store_, key.data(), key.size(), out.data(), out.size()));
        return out;
    }
    JuiSettings *store_ = nullptr;
};

// RFC 4648 base64, standard alphabet with padding. Decoding skips bytes
// outside the alphabet and stops at the first '='.
std::string base64Encode(std::string_view bytes);
std::string base64Decode(std::string_view text);

// RFC 1950 zlib streams (RFC 1951 deflate inside). Level 0 stores; 1..9 trade
// LZ77 search depth for ratio. Each block is stored, fixed or dynamic Huffman,
// whichever is smallest. Decompression returns nullopt for a malformed stream,
// a failed Adler-32 check or output larger than limit.
std::string zlibCompress(std::string_view bytes, int level = 6);
std::optional<std::string> zlibDecompress(std::string_view stream, size_t limit);
// A zlib stream behind a 4-byte big-endian length: the block layout Qt's
// qCompress writes (empty input is four zero bytes), so stored blocks keep
// decoding. unpackBlock rejects lengths above maximum.
std::string packBlock(std::string_view bytes, int level = 6);
std::optional<std::string> unpackBlock(std::string_view block, uint32_t maximum);

// The reader and its iterators borrow the caller's UTF-8 input.
class JsonIterator;
class JsonReader;
class JsonValue {
public:
    JuiJsonKind kind() const { return value_.kind; }
    explicit operator bool() const { return kind() != JUI_JSON_MISSING; }
    std::string_view raw() const {
        return value_.utf8 ? std::string_view(value_.utf8, value_.bytes) : std::string_view{};
    }
    JsonValue get(std::string_view name) const {
        JsonValue result;
        jui_json_find(value_, name.data(), name.size(), &result.value_);
        return result;
    }
    JsonIterator items() const;
    bool readString(std::string &out, size_t limit) const {
        size_t bytes = 0;
        if (!jui_json_string(value_, nullptr, 0, &bytes) || bytes > limit) return false;
        std::string decoded(bytes, '\0');
        if (bytes && !jui_json_string(value_, decoded.data(), bytes, &bytes)) return false;
        out = std::move(decoded);
        return true;
    }
    std::string string(size_t limit = 1024u * 1024u) const {
        std::string result;
        readString(result, limit);
        return result;
    }
    bool readBool(bool &out) const { return jui_json_bool(value_, &out); }
    bool readInteger(int64_t &out) const { return jui_json_i64(value_, &out); }
    bool readNatural(uint64_t &out) const { return jui_json_u64(value_, &out); }
    bool readNumber(double &out) const { return jui_json_f64(value_, &out); }
    bool flag(bool fallback = false) const { readBool(fallback); return fallback; }
    int64_t integer(int64_t fallback = 0) const { readInteger(fallback); return fallback; }
    double number(double fallback = 0) const { readNumber(fallback); return fallback; }
private:
    JuiJsonValue value_{};
    friend class JsonIterator;
    friend class JsonReader;
};

class JsonIterator {
public:
    bool next(JsonValue &value) { return jui_json_next(&iterator_, nullptr, &value.value_); }
    bool next(JsonValue &key, JsonValue &value) {
        return jui_json_next(&iterator_, &key.value_, &value.value_);
    }
private:
    JuiJsonIterator iterator_{};
    friend class JsonValue;
};

inline JsonIterator JsonValue::items() const {
    JsonIterator result;
    jui_json_iterate(value_, &result.iterator_);
    return result;
}

class JsonReader {
public:
    explicit JsonReader(std::string_view input, JuiJsonLimits limits = {}) {
        status_ = jui_json_read(input.data(), input.size(), limits, &root_.value_, &offset_);
    }
    explicit operator bool() const { return status_ == JUI_JSON_OK; }
    JsonValue root() const { return root_; }
    JuiJsonStatus status() const { return status_; }
    size_t errorOffset() const { return offset_; }
private:
    JsonValue root_;
    size_t offset_ = 0;
    JuiJsonStatus status_;
};

class JsonWriter {
public:
    explicit JsonWriter(size_t limit, uint32_t depth = 0) {
        jui_json_writer_init(&writer_, append, this, {limit, depth, 0});
    }
    JsonWriter(const JsonWriter &) = delete;
    JsonWriter &operator=(const JsonWriter &) = delete;
    bool beginObject() { return jui_json_begin(&writer_, JUI_JSON_OBJECT); }
    bool beginArray() { return jui_json_begin(&writer_, JUI_JSON_ARRAY); }
    bool end() { return jui_json_end(&writer_); }
    bool key(std::string_view name) { return jui_json_key(&writer_, name.data(), name.size()); }
    bool string(std::string_view value) { return jui_json_write_string(&writer_, value.data(), value.size()); }
    bool flag(bool value) { return jui_json_write_bool(&writer_, value); }
    bool integer(int64_t value) { return jui_json_write_i64(&writer_, value); }
    bool natural(uint64_t value) { return jui_json_write_u64(&writer_, value); }
    bool number(double value) { return jui_json_write_f64(&writer_, value); }
    bool null() { return jui_json_write_null(&writer_); }
    JuiJsonStatus status() const { return writer_.status; }
    bool finish(std::string &out) {
        if (writer_.finished || jui_json_finish(&writer_) != JUI_JSON_OK) return false;
        out = std::move(bytes_);
        return true;
    }
private:
    static bool append(void *context, const char *bytes, size_t length) noexcept {
        try {
            static_cast<JsonWriter *>(context)->bytes_.append(bytes, length);
            return true;
        } catch (...) { return false; }
    }
    JuiJsonWriter writer_{};
    std::string bytes_;
};

// Little-endian records for an application's own persisted state. Writers
// append fixed-width integers, binary64 doubles and length-prefixed bytes.
// Readers check each
// length against the remaining input and the caller's limit and latch
// failure instead of throwing. Formats carry their own magic and version.
class RecordWriter {
public:
    void u8(uint8_t v) { out_.push_back(char(v)); }
    void flag(bool v) { u8(v ? 1 : 0); }
    void u32(uint32_t v) { raw(&v, 4); }
    void i32(int32_t v) { raw(&v, 4); }
    void i64(int64_t v) { raw(&v, 8); }
    void f64(double v) { raw(&v, 8); }
    void text(std::string_view v) { u32(uint32_t(v.size())); out_.append(v.data(), v.size()); }
    void magic(const char (&tag)[5], uint32_t version) { out_.append(tag, 4); u32(version); }
    const std::string &bytes() const { return out_; }
    std::string take() { return std::move(out_); }
private:
    void raw(const void *p, size_t n) { out_.append(static_cast<const char *>(p), n); }
    std::string out_;
};
class RecordReader {
public:
    explicit RecordReader(std::string_view in) : in_(in) {}
    bool ok() const { return ok_; }
    bool done() const { return ok_ && at_ == in_.size(); }
    uint8_t u8() { uint8_t v = 0; raw(&v, 1); return v; }
    bool flag() { return u8() != 0; }
    uint32_t u32() { uint32_t v = 0; raw(&v, 4); return v; }
    int32_t i32() { int32_t v = 0; raw(&v, 4); return v; }
    int64_t i64() { int64_t v = 0; raw(&v, 8); return v; }
    double f64() { double v = 0; raw(&v, 8); return v; }
    std::string text(size_t limit) {
        const auto n = u32();
        if (!ok_ || n > limit || in_.size() - at_ < n) { ok_ = false; return {}; }
        std::string v(in_.data() + at_, n);
        at_ += n;
        return v;
    }
    // Element count for a following list, rejected above the caller's limit.
    uint32_t count(uint32_t limit) { const auto n = u32(); if (n > limit) ok_ = false; return ok_ ? n : 0; }
    bool magic(const char (&tag)[5], uint32_t version) {
        if (!ok_ || in_.size() - at_ < 4 || std::memcmp(in_.data() + at_, tag, 4) != 0) { ok_ = false; return false; }
        at_ += 4;
        return u32() == version && ok_;
    }
    void fail() { ok_ = false; }
private:
    void raw(void *p, size_t n) {
        if (!ok_ || in_.size() - at_ < n) { ok_ = false; std::memset(p, 0, n); return; }
        std::memcpy(p, in_.data() + at_, n);
        at_ += n;
    }
    std::string_view in_;
    size_t at_ = 0;
    bool ok_ = true;
};

// Installed font families with their real faces (weight, italic, style name
// and file). The first use scans on a background lane; snapshots are
// immutable and shared. Subscribers on the owner thread are told whenever a
// scan lands, including after Windows installs or removes fonts (DirectWrite
// collection expiration), so callers never need a restart to see new fonts.
namespace fonts {
struct Face {
    uint16_t weight = 400;
    bool italic = false;
    std::string style; // localized face name, e.g. "Semibold Italic"
    std::string file;  // local file path when the face is file-backed
};
struct Family {
    std::string name;
    std::vector<Face> faces; // sorted by weight, upright before italic
};
using Snapshot = std::shared_ptr<const std::vector<Family>>; // sorted by name
class Catalog final {
public:
    // Owner (UI) thread only.
    static Catalog &installed();
    Snapshot snapshot() const;    // may be empty until the first scan lands
    uint64_t revision() const;    // increments per landed scan
    uint64_t subscribe(Task);     // 0 on failure
    void unsubscribe(uint64_t);
    const Family *find(std::string_view name) const; // case-insensitive, in the current snapshot
    Catalog(const Catalog &) = delete;
    Catalog &operator=(const Catalog &) = delete;
private:
    Catalog();
    ~Catalog();
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace fonts
} // namespace jui
#endif

/* ---- Shorthands ---------------------------------------------------------------
   Macros and overloads that keep everyday code short. They compile to the
   calls above and cost nothing at run time. Define JUI_NO_SHORTHANDS before
   including jui.h to keep only the plain functions. */
#ifndef JUI_NO_SHORTHANDS
#define JUI__JOIN2(a, b) a##b
#define JUI__JOIN(a, b) JUI__JOIN2(a, b)
#define JUI__GROUP JUI__JOIN(jui__group_, __LINE__)
static inline int jui__close(void) { jui_end(); return 0; }
static inline int jui__draw_close(void) { jui_draw_end(); return 0; }

#ifdef __cplusplus
/* C++: optional classes come from default arguments; the callback forms used
   by existing code stay available as overloads. */
#include <cstddef>
inline void jui_button(const char *label, JuiClick on_click) { jui_button_callback(label, on_click); }
inline void jui_button(const char *label, std::nullptr_t) { jui_button_callback(label, nullptr); }
template <size_t N> inline bool jui_input(const char *placeholder, char (&text)[N], const char *classes = nullptr) {
    return jui_input(placeholder, text, N, classes);
}
template <size_t N> inline bool jui_password(const char *placeholder, char (&text)[N], const char *classes = nullptr) {
    return jui_password(placeholder, text, N, classes);
}
template <size_t N> inline bool jui_text_area(const char *label, char (&text)[N], const char *classes = nullptr) {
    return jui_text_area(label, text, N, classes);
}
template <size_t N> inline bool jui_choice(const char *label, const char *const (&options)[N], uint32_t *selected,
                                           const char *classes = nullptr) {
    return jui_choice(label, options, uint32_t(N), selected, classes);
}
inline int jui__row(const char *classes = nullptr) { jui_row_begin(classes); return 1; }
inline int jui__row(JuiView contents) { jui_row(contents); return 0; }
inline int jui__column(const char *classes = nullptr) { jui_column_begin(classes); return 1; }
inline int jui__column(JuiView contents) { jui_column(contents); return 0; }
inline int jui__grid(uint32_t columns, const char *classes = nullptr) { jui_grid_begin(columns, classes); return 1; }
inline int jui__grid(uint32_t columns, JuiView contents) { jui_grid(columns, contents); return 0; }
inline int jui__stack(const char *classes = nullptr) { jui_stack_begin(classes); return 1; }
inline int jui__scroll(const char *classes = nullptr) { jui_scroll_begin(classes); return 1; }
inline int jui__scroll(JuiView contents) { jui_scroll(contents); return 0; }
inline int jui__section(const char *title, const char *classes = nullptr) { jui_section_begin(title, classes); return 1; }
inline int jui__section(const char *title, JuiView contents) { jui_section(title, contents); return 0; }
inline int jui__draw(float width, float height, const char *classes = nullptr) { jui_draw_begin(width, height, classes); return 1; }
#ifndef JUI_BUILDING /* The library defines the functions these macros share names with. */
/* A callback argument runs the old callback group and skips the braces. */
#define jui_row(...) for (int JUI__GROUP = jui__row(__VA_ARGS__); JUI__GROUP; JUI__GROUP = jui__close())
#define jui_column(...) for (int JUI__GROUP = jui__column(__VA_ARGS__); JUI__GROUP; JUI__GROUP = jui__close())
#define jui_grid(...) for (int JUI__GROUP = jui__grid(__VA_ARGS__); JUI__GROUP; JUI__GROUP = jui__close())
#define jui_stack(...) for (int JUI__GROUP = jui__stack(__VA_ARGS__); JUI__GROUP; JUI__GROUP = jui__close())
#define jui_scroll(...) for (int JUI__GROUP = jui__scroll(__VA_ARGS__); JUI__GROUP; JUI__GROUP = jui__close())
#define jui_section(...) for (int JUI__GROUP = jui__section(__VA_ARGS__); JUI__GROUP; JUI__GROUP = jui__close())
#define jui_draw(...) for (int JUI__GROUP = jui__draw(__VA_ARGS__); JUI__GROUP; JUI__GROUP = jui__draw_close())
#endif
#elif !defined(JUI_BUILDING)
/* C: macros supply the optional class list and the size of char arrays.
   Needs C11 or newer (MSVC: /std:c11). */
#if defined(_MSC_VER) && !defined(__clang__) && (!defined(_MSVC_TRADITIONAL) || _MSVC_TRADITIONAL)
#error "JUI: compile C with /std:c11 (or newer) so jui.h can use C11 and __VA_OPT__. In CMake: set C_STANDARD 11."
#endif
#define JUI__FIRST(a, ...) a
#define JUI__OPT(...) JUI__FIRST(__VA_ARGS__ __VA_OPT__(,) NULL, ~)
#define JUI__CLASSES(...) JUI__FIRST(__VA_ARGS__ __VA_OPT__(,) (const char *)0, ~)
/* The callback style also compiles in C: jui_button("Save", save) and
   jui_row(contents) pick the older functions when given a function. */
static inline bool jui__button_click(const char *label, JuiClick click) { jui_button_callback(label, click); return false; }
static inline bool jui__button_off(const char *label, const void *none) { (void)none; jui_button_callback(label, (JuiClick)0); return false; }
static inline bool jui__button_classes(const char *label, const char *classes) { return (jui_button)(label, classes); }
#define JUI__BUTTON(label, arg) \
    _Generic((arg), JuiClick: jui__button_click, void *: jui__button_off, default: jui__button_classes)(label, arg)
static inline int jui__row_fn(JuiView contents) { (jui_row)(contents); return 0; }
static inline int jui__row_open(const char *classes) { jui_row_begin(classes); return 1; }
static inline int jui__column_fn(JuiView contents) { (jui_column)(contents); return 0; }
static inline int jui__column_open(const char *classes) { jui_column_begin(classes); return 1; }
static inline int jui__scroll_fn(JuiView contents) { (jui_scroll)(contents); return 0; }
static inline int jui__scroll_open(const char *classes) { jui_scroll_begin(classes); return 1; }
#define JUI__OPEN(name, arg) _Generic((arg), JuiView: jui__##name##_fn, default: jui__##name##_open)(arg)
static inline int jui__grid_fn(uint32_t columns, JuiView contents) { (jui_grid)(columns, contents); return 0; }
static inline int jui__grid_open(uint32_t columns, const char *classes) { jui_grid_begin(columns, classes); return 1; }
static inline int jui__section_fn(const char *title, JuiView contents) { (jui_section)(title, contents); return 0; }
static inline int jui__section_open(const char *title, const char *classes) { jui_section_begin(title, classes); return 1; }
#define JUI__OPEN2(name, first, arg) _Generic((arg), JuiView: jui__##name##_fn, default: jui__##name##_open)(first, arg)
#define jui_title(text, ...) jui_title(text, JUI__OPT(__VA_ARGS__))
#define jui_text(text, ...) jui_text(text, JUI__OPT(__VA_ARGS__))
#define jui_code(text, ...) jui_code(text, JUI__OPT(__VA_ARGS__))
#define jui_value(text, ...) jui_value(text, JUI__OPT(__VA_ARGS__))
#define jui_button(label, ...) JUI__BUTTON(label, JUI__CLASSES(__VA_ARGS__))
#define jui_checkbox(label, checked, ...) jui_checkbox(label, checked, JUI__OPT(__VA_ARGS__))
/* text must be a char array; use jui_input_n for a pointer and a capacity. */
#define jui_input(placeholder, text, ...) jui_input(placeholder, text, sizeof(text), JUI__OPT(__VA_ARGS__))
#define jui_input_n(placeholder, text, capacity, ...) (jui_input)(placeholder, text, capacity, JUI__OPT(__VA_ARGS__))
#define jui_password(placeholder, text, ...) jui_password(placeholder, text, sizeof(text), JUI__OPT(__VA_ARGS__))
#define jui_text_area(label, text, ...) jui_text_area(label, text, sizeof(text), JUI__OPT(__VA_ARGS__))
/* options must be an array of strings; use jui_choice_n for a pointer and a count. */
#define jui_choice(label, options, selected, ...) \
    jui_choice(label, options, (uint32_t)(sizeof(options) / sizeof((options)[0])), selected, JUI__OPT(__VA_ARGS__))
#define jui_choice_n(label, options, count, selected, ...) (jui_choice)(label, options, count, selected, JUI__OPT(__VA_ARGS__))
#define jui_tabs(label, items, count, selected, ...) jui_tabs(label, items, count, selected, JUI__OPT(__VA_ARGS__))
#define jui_row(...) for (int JUI__GROUP = JUI__OPEN(row, JUI__CLASSES(__VA_ARGS__)); JUI__GROUP; JUI__GROUP = jui__close())
#define jui_column(...) for (int JUI__GROUP = JUI__OPEN(column, JUI__CLASSES(__VA_ARGS__)); JUI__GROUP; JUI__GROUP = jui__close())
#define jui_grid(columns, ...) for (int JUI__GROUP = JUI__OPEN2(grid, columns, JUI__CLASSES(__VA_ARGS__)); JUI__GROUP; JUI__GROUP = jui__close())
#define jui_stack(...) for (int JUI__GROUP = (jui_stack_begin(JUI__OPT(__VA_ARGS__)), 1); JUI__GROUP; JUI__GROUP = jui__close())
#define jui_scroll(...) for (int JUI__GROUP = JUI__OPEN(scroll, JUI__CLASSES(__VA_ARGS__)); JUI__GROUP; JUI__GROUP = jui__close())
#define jui_section(title, ...) for (int JUI__GROUP = JUI__OPEN2(section, title, JUI__CLASSES(__VA_ARGS__)); JUI__GROUP; JUI__GROUP = jui__close())
#define jui_draw(width, height, ...) \
    for (int JUI__GROUP = (jui_draw_begin(width, height, JUI__OPT(__VA_ARGS__)), 1); JUI__GROUP; JUI__GROUP = jui__draw_close())
#endif
#endif /* JUI_NO_SHORTHANDS */
#endif /* JUI_SHADER */
#endif /* JUI_H */
