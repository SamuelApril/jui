#include "Stylesheet.h"
#include <cmath>
#include <cstring>
#include <string>

// The application theme: one retained stylesheet whose resolved tokens any
// drawing code can read by name. Set and read it on the UI thread; the
// generation lets cached readers (jui::drawing::Theme) refresh cheaply.
namespace {
JuiStylesheet *active = nullptr;
uint32_t generation = 1;
}

void jui_theme_set(JuiStylesheet *sheet) {
    jui::retain(sheet);
    jui_stylesheet_release(active);
    active = sheet;
    ++generation;
}
JuiStylesheet *jui_theme_get(void) { return active; }
uint32_t jui_theme_generation(void) { return generation; }
const char *jui_theme_token(const char *name) { return name ? jui::token(active, name) : nullptr; }
bool jui_theme_color(const char *name, uint32_t *rgba) {
    const auto *value = jui_theme_token(name);
    if (!value || !rgba) return false;
    if (std::strcmp(value, "transparent") == 0) { *rgba = 0; return true; }
    return jui_parse_color(value, rgba);
}
bool jui_parse_color(const char *literal, uint32_t *rgba) {
    // Share the grammar and channel order used by JSS declarations.
    return rgba && jui::parseColor(literal, *rgba);
}
bool jui_theme_length(const char *name, float *dp) {
    const auto *value = jui_theme_token(name);
    if (!value || !dp) return false;
    char *end = nullptr;
    const float parsed = std::strtof(value, &end);
    if (end == value || !std::isfinite(parsed) || (std::strcmp(end, "dp") != 0 && !(parsed == 0 && !*end))) return false;
    *dp = parsed;
    return true;
}
