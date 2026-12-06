#include "Resources.h"

namespace {
bool admits(const JgeDevice &device, uint64_t bytes) noexcept {
    return bytes <= device.resourceLimit - device.vertexBytes - device.textureBytes;
}

uint32_t bytesPerTexel(JgeTextureFormat format) noexcept {
    switch (format) {
    case JGE_TEXTURE_R8_UNORM: return 1;
    case JGE_TEXTURE_BGRA8_UNORM:
    case JGE_TEXTURE_RGBA8_UNORM: return 4;
    case JGE_TEXTURE_RGBA32_FLOAT: return 16;
    default: return 0;
    }
}
}

JgeStatus jge_device_resource_limit(JgeDevice *device, uint64_t bytes) {
    const auto status = jge::ownerStatus(device);
    if (status != JGE_OK)
        return status;
    if (bytes < device->vertexBytes + device->textureBytes)
        return JGE_LIMIT;
    device->resourceLimit = bytes;
    return JGE_OK;
}

JgeStatus jge_device_resource_stats(const JgeDevice *device, JgeResourceStats *out) {
    if (!jge::valid(out))
        return JGE_INVALID_ARGUMENT;
    const auto status = jge::ownerStatus(device);
    if (status != JGE_OK)
        return status;
    *out = {sizeof *out, JGE_ABI_VERSION, device->resourceLimit, device->vertexBytes, device->textureBytes};
    return JGE_OK;
}

JgeStatus jge_vertex_buffer_create(JgeDevice *device, const JgeVertexBufferDesc *desc, JgeVertexBuffer **out) {
    if (!out)
        return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    if (!jge::valid(desc) || !desc->capacity_bytes)
        return JGE_INVALID_ARGUMENT;
    const auto status = jge::ownerStatus(device);
    if (status != JGE_OK)
        return status;
    const auto bytes = desc->capacity_bytes;
    if (!admits(*device, bytes))
        return JGE_LIMIT;
    const auto result = jge::createChild(device, [&] { return device->ops.createVertexBuffer(*device, bytes, out); });
    if (result == JGE_OK)
        device->vertexBytes += bytes;
    return result;
}

JgeStatus jge_vertex_buffer_write(JgeVertexBuffer *buffer, const void *data, uint32_t bytes) {
    const auto status = jge::childOwner(buffer);
    if (status != JGE_OK)
        return status;
    if (!data || !bytes || bytes > buffer->capacity)
        return JGE_INVALID_ARGUMENT;
    const auto result = buffer->device->ops.writeVertexBuffer(*buffer, data, bytes);
    if (result == JGE_OK)
        buffer->initialized = bytes;
    return result;
}

JgeStatus jge_vertex_buffer_destroy(JgeVertexBuffer *buffer) {
    return jge::destroyChild(buffer, &jge::Backend::destroyVertexBuffer,
                             [](JgeVertexBuffer &value) { value.device->vertexBytes -= value.capacity; });
}

namespace {
JgeStatus createTexture(JgeDevice *device, const JgeTextureDesc *desc, bool renderable, JgeTexture **out) {
    if (!out)
        return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    if (!jge::valid(desc) || !desc->width || !desc->height)
        return JGE_INVALID_ARGUMENT;
    const auto status = jge::ownerStatus(device);
    if (status != JGE_OK)
        return status;
    if (renderable && desc->format != JGE_TEXTURE_R8_UNORM && desc->format != JGE_TEXTURE_BGRA8_UNORM &&
        desc->format != JGE_TEXTURE_RGBA8_UNORM)
        return JGE_UNSUPPORTED;
    const auto texel = bytesPerTexel(desc->format);
    if (!texel)
        return JGE_UNSUPPORTED;
    if (!jge::fitsSurface(*device, desc->width, desc->height))
        return JGE_LIMIT;
    const auto bytes = uint64_t(desc->width) * desc->height * texel;
    if (!admits(*device, bytes))
        return JGE_LIMIT;
    const auto result = jge::createChild(device, [&] {
        return device->ops.createTexture(*device, *desc, texel, renderable, out);
    });
    if (result == JGE_OK)
        device->textureBytes += bytes;
    return result;
}
}

JgeStatus jge_texture_create(JgeDevice *device, const JgeTextureDesc *desc, JgeTexture **out) {
    return createTexture(device, desc, false, out);
}

JgeStatus jge_target_create(JgeDevice *device, const JgeTextureDesc *desc, JgeTexture **out) {
    return createTexture(device, desc, true, out);
}

JgeStatus jge_texture_info(const JgeTexture *texture, JgeTextureDesc *out) {
    if (!jge::valid(out))
        return JGE_INVALID_ARGUMENT;
    const auto status = jge::childOwner(texture);
    if (status == JGE_OK)
        *out = {sizeof *out, JGE_ABI_VERSION, texture->width, texture->height, texture->format};
    return status;
}

JgeStatus jge_texture_write(JgeTexture *texture, JgeRect region, const void *data,
                           size_t bytes, uint32_t rowBytes) {
    const auto status = jge::childOwner(texture);
    if (status != JGE_OK)
        return status;
    if (!jge::inBounds(region, texture->width, texture->height) || !data)
        return JGE_INVALID_ARGUMENT;
    // The final row needs only its pixels. Earlier rows include source padding.
    const auto row = uint64_t(region.width) * texture->bytesPerTexel;
    if (rowBytes < row || bytes < uint64_t(region.height - 1) * rowBytes + row)
        return JGE_INVALID_ARGUMENT;
    return texture->device->ops.writeTexture(*texture, region, data, rowBytes);
}

JgeStatus jge_texture_read(const JgeTexture *texture, JgeRect region, void *data,
                          size_t bytes, uint32_t rowBytes) {
    const auto status = jge::childOwner(texture);
    if (status != JGE_OK) return status;
    if (!jge::inBounds(region, texture->width, texture->height) || !data)
        return JGE_INVALID_ARGUMENT;
    const auto row = uint64_t(region.width) * texture->bytesPerTexel;
    if (rowBytes < row || bytes < uint64_t(region.height - 1) * rowBytes + row)
        return JGE_INVALID_ARGUMENT;
    return texture->device->ops.readTexture(*texture, region, data, rowBytes);
}

JgeStatus jge_texture_destroy(JgeTexture *texture) {
    return jge::destroyChild(texture, &jge::Backend::destroyTexture,
                             [](JgeTexture &value) { value.device->textureBytes -= value.bytes(); });
}
