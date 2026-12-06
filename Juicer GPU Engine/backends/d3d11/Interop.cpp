#include "Resources.h"

JgeStatus jge_d3d11_texture_interop(const JgeTexture *texture, JgeD3D11TextureInterop *out) {
    if (!jge::valid(out)) return JGE_INVALID_ARGUMENT;
    out->texture = nullptr;
    out->sample_view = nullptr;
    out->target_view = nullptr;
    const auto owner = jge::childOwner(texture);
    if (owner != JGE_OK) return owner;
    if (texture->device->info.backend != JGE_BACKEND_D3D11) return JGE_UNSUPPORTED;
    const auto available = jge::d3d11::status(*texture->device);
    if (available != JGE_OK) return available;
    // All three views refer to one accounted allocation, owned by the JGE handle.
    const auto &native = static_cast<const jge::d3d11::Texture &>(*texture);
    out->texture = native.native.Get();
    out->sample_view = native.view.Get();
    out->target_view = native.target.Get();
    return JGE_OK;
}
