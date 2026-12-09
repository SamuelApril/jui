#pragma once

#include "layout/core/View.h"
#include <array>
#include <atomic>
#include <string>
#include <utility>
#include <vector>

namespace jui {
constexpr size_t maxStyleBytes = 262144; // One application theme with its surfaces.
constexpr size_t maxStyleRules = 512;
enum StyleState : uint16_t { hoverState = 1, pressedState = 2, focusState = 4,
    disabledState = 8, enabledState = 16, checkedState = 32, uncheckedState = 64,
    selectedState = 128, focusVisibleState = 256 };
constexpr uint16_t dynamicStates = hoverState | pressedState | focusState | focusVisibleState;
// Selector element for jui_text_area, past the Kind values (a multi-line input).
constexpr int textAreaElement = int(Kind::slot) + 1;

struct Selector {
    int kind = -1;
    std::array<std::string, 4> classes;
    std::string id;
    uint16_t states = 0, specificity = 0;
    uint8_t classCount = 0;
};
struct StyleRule { Selector selector; StyleValues values; };
bool operator==(const Selector &a, const Selector &b) noexcept;
bool operator==(const StyleValues &a, const StyleValues &b) noexcept;
bool operator==(const StyleRule &a, const StyleRule &b) noexcept;
bool validStyleNames(std::string_view names, bool classes) noexcept;
void retain(JuiStylesheet *sheet) noexcept;
uint64_t styleBytes(const JuiStylesheet *sheet) noexcept;
// A resolved :root token by name without its leading "--", or null.
const char *token(const JuiStylesheet *sheet, std::string_view name) noexcept;
// Collect palette role tokens at parse time; overlay them on a palette.
void themePalette(JuiStylesheet &sheet);
void themePalette(const JuiStylesheet *sheet, Palette &palette) noexcept;

struct StyleInteraction {
    Index hover = none, pressed = none, focus = none;
    bool focusVisible = false;
};
class StyleNodes {
    std::array<Index, 6> local{};
    std::vector<Index> storage;
    size_t count = 0;
public:
    // Pointer/focus transitions fit locally and never allocate on input.
    void reserve(size_t size) { if (size > local.size()) storage.resize(size); }
    Index *data() noexcept { return storage.empty() ? local.data() : storage.data(); }
    const Index *data() const noexcept { return storage.empty() ? local.data() : storage.data(); }
    void push_back(Index value) noexcept { data()[count++] = value; }
    size_t size() const noexcept { return count; }
    bool empty() const noexcept { return count == 0; }
};
struct StyleChanges {
    uint32_t examined = 0, restyled = 0, paint = 0, layout = 0;
    StyleNodes nodes;
};
// Baselines are captured only for a freshly described tree. Reloads resolve
// against them, so removed declarations restore the original C/C++ values.
void styleCapture(Tree &tree);
void styleRefresh(Tree &next, const Tree &current, const JuiStylesheet *sheet,
                  StyleInteraction before, StyleInteraction after);
StyleChanges styleApply(Tree &tree, const JuiStylesheet *sheet,
                        const JuiStylesheet *previous, StyleInteraction input, bool all);
StyleChanges styleInteract(Tree &tree, const JuiStylesheet *sheet,
                           StyleInteraction before, StyleInteraction after);
}

// Immutable after parsing; references may cross worker/owner thread boundaries.
struct JuiStylesheet {
    std::atomic<uint32_t> references{1};
    std::vector<jui::StyleRule> rules;
    // Resolved :root tokens, sorted by name (without "--"), for canvases and
    // other code that draws with theme values instead of literals.
    std::vector<std::pair<std::string, std::string>> tokens;
    jui::Palette palette{};
    uint16_t paletteMask = 0; // Palette roles the sheet defines.
    // The window rule's system material. A window chooses its transparent
    // surface when it opens, so a material added later reaches only the frame.
    jui::WindowBackdrop windowBackdrop = jui::WindowBackdrop::none;
    float windowRadius = 0;  // Corner radius of a liquid window's glass slab.
    // The window rule's background: the surface behind every item, which may
    // be translucent over a material. Separate from the --window palette role,
    // which controls also use (check marks, glass tint) and which stays opaque.
    jui::Color windowBackground = 0;
    bool hasWindowBackground = false;
    bool dynamic = false;
};
