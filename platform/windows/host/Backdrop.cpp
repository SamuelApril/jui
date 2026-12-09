#include "Window.h"
#include "style/Stylesheet.h"
#include <dwmapi.h>

// Window materials and motion preferences that come from the system.
//
// A JSS `window { backdrop: mica | acrylic | tabbed; }` rule asks DWM to draw
// a system backdrop behind the whole window (DWMWA_SYSTEMBACKDROP_TYPE,
// Windows 11 22H2 and later). For the client area to show it, the window is
// created without a redirection bitmap and JGE presents through
// DirectComposition with premultiplied alpha; `--window` (or the rule's
// `background`) may then be translucent. Choosing that surface happens when
// the window opens, so a material added by a later stylesheet reaches only
// the title bar and frame until the window is opened again.
namespace {
// Values from dwmapi.h for SDKs that predate them.
constexpr DWORD systemBackdropAttribute = 38; // DWMWA_SYSTEMBACKDROP_TYPE
constexpr int backdropTypes[] = {1 /* none */, 2 /* main window: Mica */,
                                 3 /* transient window: Acrylic */, 4 /* tabbed: Mica Alt */};
}

namespace jui {
// The window's own sheet wins; otherwise the application theme decides.
WindowBackdrop requestedBackdrop(const JuiWindow &window) noexcept {
    const JuiStylesheet *sheet = window.styles && window.styles->sheet ? window.styles->sheet : jui_theme_get();
    return sheet ? sheet->windowBackdrop : WindowBackdrop::none;
}

// The liquid window's slab radius (dp), or 0 when the sheet asks for none.
float requestedLiquidRadius(const JuiWindow &window) noexcept {
    const JuiStylesheet *sheet = window.styles && window.styles->sheet ? window.styles->sheet : jui_theme_get();
    return sheet && sheet->windowBackdrop == WindowBackdrop::liquid ? sheet->windowRadius : 0.f;
}

// Windows "Animation effects" (Accessibility > Visual effects). Off means
// JSS transitions jump straight to their end.
bool systemAnimations() noexcept {
    return !jui_system_reduced_motion();
}
}

bool jui_win32_fill_background(void *window, void *deviceContext, uint32_t rgba) {
    const auto hwnd = static_cast<HWND>(window);
    const auto dc = static_cast<HDC>(deviceContext);
    RECT area{};
    if (!hwnd || !dc || !GetClientRect(hwnd, &area)) return false;
    // Reuse the stock brush and restore the borrowed DC for the caller.
    const auto previous = SetDCBrushColor(dc, RGB(rgba >> 24, rgba >> 16, rgba >> 8));
    if (previous == CLR_INVALID) return false;
    const bool filled = FillRect(dc, &area, static_cast<HBRUSH>(GetStockObject(DC_BRUSH))) != 0;
    SetDCBrushColor(dc, previous);
    return filled;
}

void JuiWindow::applyBackdrop() noexcept {
    if (!handle || parent || popup || overlayScrim) return;
    const auto wanted = jui::requestedBackdrop(*this);
    if (wanted == material) return;
    material = wanted;
    // A liquid window draws its own glass; DWM adds no material under it.
    int type = wanted == jui::WindowBackdrop::liquid ? backdropTypes[0] : backdropTypes[size_t(wanted)];
    const bool applied = SUCCEEDED(DwmSetWindowAttribute(handle, systemBackdropAttribute, &type, sizeof(type)));
    if (transparent) {
        // The sheet of glass covers the client area so DWM draws the material
        // under it. Without a material (older Windows, or none requested) the
        // scene keeps the window color opaque, so nothing behind shows through.
        const MARGINS margins{-1, -1, -1, -1};
        DwmExtendFrameIntoClientArea(handle, &margins);
        if (scene) {
            scene->transparent(applied && wanted != jui::WindowBackdrop::none);
            scene->textPolicy(jui::monitorText(handle));
            if (surface) redraw(); // Text coverage and window alpha changed.
        }
    }
}

// Area a top-level window gains during a resize is composed before its
// content presents at the new size. Without a redirection bitmap that area
// would show whatever is behind the window; a fill in the window colour
// under the whole tree shows the theme instead. The window that fills the
// top-level window (itself, or the shell's content window) supplies it.
void JuiWindow::applyRootFill() noexcept {
    if (!handle || !surface || transparent) return;
    const auto root = GetAncestor(handle, GA_ROOT);
    if (root != handle && GetParent(handle) != root) return;
    const uint32_t colour = view.palette.window;
    if (rootFill == colour) return;
    if (jge_win32_surface_backdrop(surface, colour) == JGE_OK) rootFill = colour;
}
