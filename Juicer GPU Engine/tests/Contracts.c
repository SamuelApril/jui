#include <jui.h>
#include <stdio.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%d: %s\n", __LINE__, #condition); \
        return 1; \
    } \
} while (0)

int main(void) {
    JgeDevice *device = NULL;
    JgeDeviceDesc desc = {sizeof desc, JGE_ABI_VERSION, JGE_BACKEND_AUTO, JGE_ADAPTER_AUTO};
    JgeDeviceInfo info = {0};
    JgeD3D11Interop native = {sizeof native, JGE_ABI_VERSION, NULL, NULL, NULL};
    JgeSurface *surface = NULL;
    const JgeWin32SurfaceDesc window = {sizeof window, JGE_ABI_VERSION, NULL, 0, 0};

    CHECK(jge_device_create(&desc, NULL) == JGE_INVALID_ARGUMENT);
    CHECK(jge_device_create(NULL, &device) == JGE_INVALID_ARGUMENT && !device);
    desc.size--;
    CHECK(jge_device_create(&desc, &device) == JGE_INVALID_ARGUMENT && !device);
    desc.size++;
    desc.abi_version++;
    CHECK(jge_device_create(&desc, &device) == JGE_INVALID_ARGUMENT && !device);
    desc.abi_version--;
    desc.adapter = UINT32_MAX;
    CHECK(jge_device_create(&desc, &device) == JGE_INVALID_ARGUMENT && !device);
    desc.adapter = JGE_ADAPTER_AUTO;
    desc.backend = UINT32_MAX;
    CHECK(jge_device_create(&desc, &device) == JGE_UNSUPPORTED && !device);
#ifdef JGE_TEST_HEADLESS
    desc.backend = JGE_BACKEND_AUTO;
    CHECK(jge_device_create(&desc, &device) == JGE_UNSUPPORTED && !device);
    desc.backend = JGE_BACKEND_D3D11;
    CHECK(jge_device_create(&desc, &device) == JGE_UNSUPPORTED && !device);
#endif

    CHECK(jge_device_info(device, &info) == JGE_INVALID_ARGUMENT);
    CHECK(jge_device_status(device) == JGE_INVALID_ARGUMENT);
    CHECK(jge_device_retain(device) == JGE_INVALID_ARGUMENT);
    CHECK(jge_device_release(device) == JGE_OK);
    CHECK(jge_d3d11_interop(device, &native) == JGE_INVALID_ARGUMENT);
    CHECK(jge_win32_surface_create(device, &window, &surface) == JGE_INVALID_ARGUMENT && !surface);
    CHECK(jge_surface_resize(surface, 1, 1) == JGE_INVALID_ARGUMENT);
    CHECK(jge_surface_clear(surface, (JgeColor){0, 0, 0, 1}) == JGE_INVALID_ARGUMENT);
    CHECK(jge_surface_present(surface) == JGE_INVALID_ARGUMENT);
    CHECK(jge_surface_destroy(surface) == JGE_OK);
    CHECK(jge_device_resource_limit(device, 0) == JGE_INVALID_ARGUMENT);
    CHECK(jge_texture_create(device, NULL, NULL) == JGE_INVALID_ARGUMENT);
    CHECK(jge_vertex_buffer_destroy(NULL) == JGE_OK);
    CHECK(jge_texture_destroy(NULL) == JGE_OK);
    CHECK(jge_pipeline_destroy(NULL) == JGE_OK);
    CHECK(jge_surface_render(surface, NULL) == JGE_INVALID_ARGUMENT);
    CHECK(jge_surface_ready(surface, device) == JGE_INVALID_ARGUMENT);
    CHECK(jge_device_submit(device) == JGE_INVALID_ARGUMENT);
    CHECK(jge_completion_status(NULL) == JGE_INVALID_ARGUMENT);
    CHECK(jge_completion_destroy(NULL) == JGE_OK);
    return 0;
}
