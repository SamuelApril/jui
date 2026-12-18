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

void JuiWindow::syncStyles(const std::string &key) noexcept {
    try {
        if (!styles) {
            if (key.empty()) return;
            styles = std::make_unique<jui::WindowStyles>();
        }
        const bool changed = styles->key != key;
        if (!changed && !styles->stale) return;
        styles->stale = false;
        styles->key = key;
        if (key.empty()) {
            // The screen stopped declaring stylesheets: back to the default look.
            styles->watch.reset();
            styles->files.clear();
            styles->source.clear();
            styles->lastError.clear();
            styles->info.diagnostic = {};
            useStyles(nullptr);
            return;
        }
        jui::ComposedStyles composed;
        jui::composeStyles(key, composed);
        std::string error = composed.error;
        // A missing or unreadable file keeps the last good look, like a parse error.
        if (error.empty() && (composed.source != styles->source || !styles->sheet)) {
            JuiStylesheet *sheet = nullptr;
            JuiStyleDiagnostic diagnostic{};
            if (jui_stylesheet_parse(composed.source.data(), composed.source.size(), &sheet, &diagnostic) == JUI_OK) {
                useStyles(sheet);
                jui_stylesheet_release(sheet);
                styles->source = std::move(composed.source);
            } else if (error.empty()) {
                error = jui::describeStyleError(composed, diagnostic); // The last good look stays.
            }
        }
        styles->info.diagnostic = {};
        if (!error.empty()) {
            std::snprintf(styles->info.diagnostic.message, sizeof(styles->info.diagnostic.message), "%s", error.c_str());
            if (error != styles->lastError) {
                const auto line = "JUI: " + error + "\n";
                OutputDebugStringA(line.c_str());
                std::fputs(line.c_str(), stderr);
            }
        }
        styles->lastError = error;
        if (composed.files != styles->files || !styles->watch) {
            styles->files = std::move(composed.files);
            startStyleWatch();
        }
    } catch (...) { /* The current look stays if memory runs out. */ }
}

void JuiWindow::useStyles(JuiStylesheet *sheet) noexcept {
    if (handle && status == JUI_OK) {
        // publishStyles re-lays out the visible view in `next`; keep the
        // declaration the caller is about to publish.
        jui::Tree declared;
        declared.swap(next);
        publishStyles(sheet);
        next.swap(declared);
        return;
    }
    jui::retain(sheet);
    jui_stylesheet_release(styles->sheet);
    styles->sheet = sheet;
    scene->theme(sheet);
    styles->info.diagnostic = {};
    ++styles->info.generation; // The first frame's sheet is a published generation too.
}

void JuiWindow::startStyleWatch() noexcept {
    if (!styles) return;
    styles->watch.reset();
    if (!handle || styles->files.empty()) return;
    try {
        auto watch = std::make_unique<jui::StyleWatch>();
        if (watch->open(handle, styles->files)) styles->watch = std::move(watch);
    } catch (...) {}
}

void JuiWindow::receiveStyles() noexcept {
    if (!styles) return;
    styles->stale = true;
    // Restyle in place: the application's screen is not declared again. Inside
    // an application callback the change waits for the next declaration.
    if (!inCallback) syncStyles(styles->key);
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
