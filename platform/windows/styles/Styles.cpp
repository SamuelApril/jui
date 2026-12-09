#include "host/Window.h"
#include "Styles.h"
#include <algorithm>
#include <cstdio>

namespace {
jui::StyleInteraction styleInput(const JuiWindow &window) noexcept {
    return {window.hovered, window.mouseDown != jui::none ? window.mouseDown : window.keyDown,
            window.keyboardFocus ? window.focused : jui::none, window.visibleFocus() != jui::none};
}
void record(jui::WindowStyles &styles, const jui::StyleChanges &changes, const jui::Tree &tree) noexcept {
    styles.info.examined_nodes = changes.examined;
    styles.info.restyled_nodes = changes.restyled;
    styles.info.paint_nodes = changes.paint;
    styles.info.layout_nodes = changes.layout;
    styles.info.retained_bytes = jui::styleBytes(styles.sheet) + tree.styleBase.capacity() * sizeof(jui::StyleValues);
}
bool geometryDiff(const JuiStylesheet *a, const JuiStylesheet *b) noexcept {
    const auto na = a ? a->rules.size() : 0, nb = b ? b->rules.size() : 0;
    constexpr auto geometry = jui::layoutProperties;
    for (size_t i = 0; i < std::max(na, nb); ++i) {
        if (i < na && i < nb && a->rules[i].selector == b->rules[i].selector) {
            const auto &old = a->rules[i].values, &next = b->rules[i].values;
            if ((old.mask & geometry) == (next.mask & geometry) && jui::sameLayout(old, next)) continue;
        }
        if ((i < na && (a->rules[i].values.mask & geometry)) ||
            (i < nb && (b->rules[i].values.mask & geometry))) return true;
    }
    return false;
}
}

void JuiWindow::prepareStyles(jui::Tree &tree) {
    if (!styles || !styles->sheet) return;
    jui::styleRefresh(tree, view, styles->sheet, styles->interaction, styleInput(*this));
}

int JuiWindow::publishStyles(JuiStylesheet *sheet) noexcept {
    if (inCallback || !handle || status != JUI_OK) return JUI_INVALID_VIEW;
    try {
        if (!styles) styles = std::make_unique<jui::WindowStyles>();
        if (view.styleBase.empty()) jui::styleCapture(view);
        const bool geometry = geometryDiff(sheet, styles->sheet);
        // Layout dependencies currently span the view. Build that candidate
        // separately; color-only edits touch the existing tree in place.
        if (geometry) next = view;
        auto &target = geometry ? next : view;
        const auto changes = jui::styleApply(target, sheet, styles->sheet, styleInput(*this), false);
        if (changes.layout) {
            auto size = preferred;
            if (scene->layout(target, size, {float(width) / scale, float(height) / scale}, scale, true) != JGE_OK)
                return JUI_INVALID_VIEW;
            preferred = size;
        }
        if (geometry) view.swap(next);
        // Palette role tokens theme JUI's own controls; a change repaints all.
        const bool palette = (sheet ? sheet->paletteMask : 0) != (styles->sheet ? styles->sheet->paletteMask : 0) ||
            (sheet && styles->sheet && !(sheet->palette == styles->sheet->palette));
        jui::retain(sheet);
        jui_stylesheet_release(styles->sheet);
        styles->sheet = sheet;
        scene->theme(sheet);
        applyBackdrop();
        applyRootFill();
        styles->interaction = styleInput(*this);
        styles->info.diagnostic = {};
        ++styles->info.generation;
        record(*styles, changes, view);
        if (!changes.nodes.empty() || palette) {
            if (changes.layout || palette || !scene->repaint(view, changes.nodes.data(), changes.nodes.size())) {
                if (scene->arrange(view, width, height, scale, editState()) != JGE_OK) return JUI_PLATFORM_ERROR;
            }
            scene->interact({hovered, mouseDown != jui::none ? mouseDown : keyDown, visibleFocus()});
            invalidate();
        }
        return JUI_OK;
    } catch (...) { return JUI_PLATFORM_ERROR; }
}

void JuiWindow::syncStyles() noexcept {
    if (!handle) return;
    if (view.stylesheet.empty()) {
        if (styles && !styles->path.empty()) {
            styles->watch.reset();
            styles->path.clear();
            publishStyles(nullptr);
        }
        return;
    }
    try {
        if (!styles) styles = std::make_unique<jui::WindowStyles>();
        if (styles->path == view.stylesheet) {
            receiveStyles(); // Also drain updates deferred by a nested callback loop.
            return;
        }
        styles->watch.reset();
        styles->path = view.stylesheet;
        styles->watch = std::make_unique<jui::StyleWatch>();
        if (!styles->watch->open(handle, styles->path)) {
            styles->watch.reset();
            std::snprintf(styles->info.diagnostic.message, sizeof(styles->info.diagnostic.message), "Cannot start JSS file watcher");
        }
    } catch (...) {
        if (styles) std::snprintf(styles->info.diagnostic.message, sizeof(styles->info.diagnostic.message), "JSS watcher allocation failed");
    }
}

void JuiWindow::receiveStyles() noexcept {
    if (inCallback || !styles || !styles->watch) return;
    JuiStylesheet *sheet = nullptr;
    JuiStyleDiagnostic error{};
    if (!styles->watch->take(sheet, error)) return;
    if (sheet) {
        if (publishStyles(sheet) != JUI_OK)
            std::snprintf(error.message, sizeof(error.message), "Cannot publish JSS generation");
        jui_stylesheet_release(sheet);
    }
    styles->info.diagnostic = error;
}

void JuiWindow::interactStyles() noexcept {
    if (!styles || !styles->sheet) return;
    try {
        const auto current = styleInput(*this);
        const auto changes = jui::styleInteract(view, styles->sheet, styles->interaction, current);
        styles->interaction = current;
        if (!changes.nodes.empty()) {
            if (!scene->repaint(view, changes.nodes.data(), changes.nodes.size()) && scene->arrange(view, width, height, scale, editState()) != JGE_OK)
                return;
            invalidate();
        }
    } catch (...) { /* Existing input remains usable if temporary allocation fails. */ }
}

int jui_win32_set_stylesheet(JuiWindow *window, JuiStylesheet *sheet) {
    if (!window || window->owner != GetCurrentThreadId() || !window->view.stylesheet.empty()) return JUI_INVALID_VIEW;
    return window->publishStyles(sheet);
}
int jui_win32_style_info(const JuiWindow *window, JuiStyleInfo *out) {
    if (!window || window->owner != GetCurrentThreadId() || !out || out->size < sizeof(*out) || out->abi_version != JUI_ABI_VERSION)
        return JUI_INVALID_VIEW;
    *out = window->styles ? window->styles->info : JuiStyleInfo{sizeof(JuiStyleInfo), JUI_ABI_VERSION};
    return JUI_OK;
}
