#include "Backend.h"

// The portable build keeps every symbol available for compile-time API checks.
JgeStatus jge_d3d11_interop(const JgeDevice *device, JgeD3D11Interop *out) {
    if (!jge::valid(out))
        return JGE_INVALID_ARGUMENT;
    out->device = nullptr;
    out->context = nullptr;
    out->factory = nullptr;
    return device ? JGE_UNSUPPORTED : JGE_INVALID_ARGUMENT;
}

JgeStatus jge_d3d11_texture_interop(const JgeTexture *texture, JgeD3D11TextureInterop *out) {
    if (!jge::valid(out)) return JGE_INVALID_ARGUMENT;
    out->texture = nullptr;
    out->sample_view = nullptr;
    out->target_view = nullptr;
    return texture ? JGE_UNSUPPORTED : JGE_INVALID_ARGUMENT;
}

JgeStatus jge_win32_surface_create(JgeDevice *device, const JgeWin32SurfaceDesc *desc,
                                  JgeSurface **out) {
    if (!out)
        return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    return device && jge::valid(desc) && desc->hwnd ? JGE_UNSUPPORTED : JGE_INVALID_ARGUMENT;
}
