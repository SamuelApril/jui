#pragma once
#include "core/View.h"

namespace jui {
using Measure = Size (*)(void *, const char *, uint32_t, Font, float wrapWidth);
struct Layout {
    Measure measure;
    void *context;
};
constexpr float buttonHeight = 36, sectionHeader = 24, valueHeight = 52;
constexpr float checkboxSize = 15, checkboxLabelInset = 28, checkboxMinimumHeight = 24;
constexpr float inputHeight = 32, inputInset = 8, scrollGutter = 9;
// A text area opens about five lines tall; textAreaInset is its vertical text inset.
constexpr float textAreaHeight = 112, textAreaInset = 6;
constexpr float dividerThickness = 6;
Size measureTree(Tree &tree, Layout text);
void placeTree(Tree &tree, Size available, Layout text);
void clipTree(Tree &tree, Size available) noexcept;
float scrollGrip(const Node &node) noexcept;
Index hitControl(const Tree &tree, float x, float y) noexcept;
Index nextControl(const Tree &tree, Index from, bool backwards) noexcept;
}
