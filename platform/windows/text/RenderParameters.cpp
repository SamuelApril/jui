#include "Text.h"
#include <array>
#include <algorithm>

namespace {
// Coefficients adapted from Microsoft Terminal. The MIT notice is in
// ../../../src/render/licenses/Microsoft-Terminal-MIT.txt.
std::array<float,4> gammaRatios(float value) {
    static constexpr float ratios[13][4] = {
        {0, 0, 0, 0},
        {.0166f, -.0807f, .2227f, -.0751f},
        {.0350f, -.1760f, .4325f, -.1370f},
        {.0543f, -.2821f, .6302f, -.1876f},
        {.0739f, -.3963f, .8167f, -.2287f},
        {.0933f, -.5161f, .9926f, -.2616f},
        {.1121f, -.6395f, 1.1588f, -.2877f},
        {.1300f, -.7649f, 1.3159f, -.3080f},
        {.1469f, -.8911f, 1.4644f, -.3234f},
        {.1627f, -1.0170f, 1.6051f, -.3347f},
        {.1773f, -1.1420f, 1.7385f, -.3426f},
        {.1908f, -1.2652f, 1.8650f, -.3476f},
        {.2031f, -1.3864f, 1.9851f, -.3501f}
    };
    const auto &r = ratios[std::clamp(int(value * 10 + .5f), 10, 22) - 10];
    constexpr float n13 = float(65536.0 / (255 * 255));
    constexpr float n24 = float(256.0 / 255);
    return {n13 * r[0], n24 * r[1], n13 * r[2], n24 * r[3]};
}
}

JgeStatus jui_win32_text_parameters(void *window, JuiTextRenderParams *out) {
    if (!window || !out) return JGE_INVALID_ARGUMENT;
    const auto monitor = MonitorFromWindow(static_cast<HWND>(window), MONITOR_DEFAULTTONEAREST);
    if (!monitor) return JGE_PLATFORM_ERROR;
    // Cache the most recently drawn monitor on the owner thread. The masks
    // themselves are independent of this compositing policy.
    static thread_local HMONITOR previous = nullptr;
    static thread_local JuiTextRenderParams retained{};
    if (monitor != previous) {
        JuiTextRenderParams next{{},1.8f,.5f,1.f,1.f,0};
        jui::text::ComPtr<IDWriteRenderingParams> params;
        auto *factory = jui::text::factory();
        if (factory && SUCCEEDED(factory->CreateMonitorRenderingParams(monitor, &params))) {
            next.gamma = params->GetGamma();
            next.contrast = params->GetEnhancedContrast();
            next.cleartype_level = params->GetClearTypeLevel();
            next.pixel_geometry = int32_t(params->GetPixelGeometry());
            jui::text::ComPtr<IDWriteRenderingParams1> extended;
            if (SUCCEEDED(params.As(&extended))) next.grayscale_contrast = extended->GetGrayscaleEnhancedContrast();
        }
        // Subpixel text is used whenever the panel can show it correctly, not
        // only when the Windows ClearType switch is on. The monitor's tuned
        // level is kept; with none recorded, use full strength.
        if (!(next.cleartype_level > 0)) next.cleartype_level = 1.f;
        // Correctness gates: subpixel coverage needs horizontal RGB or BGR
        // stripes in landscape orientation, otherwise its color fringes land
        // on the wrong subpixels. Flat or unknown geometry stays grayscale.
        if (next.pixel_geometry != DWRITE_PIXEL_GEOMETRY_RGB && next.pixel_geometry != DWRITE_PIXEL_GEOMETRY_BGR)
            next.cleartype_level = 0;
        // ClearType component alignment depends on the physical stripe axis.
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        if (!GetMonitorInfoW(monitor, &info) ||
            !EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode) ||
            mode.dmDisplayOrientation != DMDO_DEFAULT || mode.dmPelsWidth < mode.dmPelsHeight)
            next.cleartype_level = 0;
        const auto ratios = gammaRatios(next.gamma);
        std::copy(ratios.begin(),ratios.end(),next.gamma_ratios);
        retained = next;
        previous = monitor;
    }
    *out=retained;
    if (GetSystemMetrics(SM_REMOTESESSION)) out->cleartype_level = 0;
    return JGE_OK;
}
