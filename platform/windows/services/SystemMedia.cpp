#include <jui.h>
#include <windows.h>

bool jui_system_reduced_motion(void) {
    BOOL animate = TRUE;
    return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0) && !animate;
}

JuiSystemMedia jui_system_media(void) {
    JuiSystemMedia result{};
    // AppsUseLightTheme describes the user's app preference, independently
    // of the taskbar theme. Missing values use the Windows light default.
    DWORD light = 1, size = sizeof(light);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size) == ERROR_SUCCESS)
        result.dark = light == 0;
    result.reduced_motion = jui_system_reduced_motion();
    HIGHCONTRASTW contrast{};
    contrast.cbSize = sizeof(contrast);
    result.high_contrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
                           (contrast.dwFlags & HCF_HIGHCONTRASTON);
    const int digitizer = GetSystemMetrics(SM_DIGITIZER);
    if ((digitizer & NID_READY) && (digitizer & (NID_INTEGRATED_TOUCH | NID_EXTERNAL_TOUCH))) {
        const int points = GetSystemMetrics(SM_MAXIMUMTOUCHES);
        result.touch_points = points > 0 ? static_cast<uint32_t>(points) : 1;
    }
    result.fine_pointer = GetSystemMetrics(SM_MOUSEPRESENT) != 0 ||
                          ((digitizer & NID_READY) && (digitizer & (NID_INTEGRATED_PEN | NID_EXTERNAL_PEN)));
    return result;
}
