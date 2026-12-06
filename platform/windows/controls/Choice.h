#pragma once
#include "host/Window.h"

namespace jui {
// One bounded popup per window. Kept until the next open so closing from its
// own callback cannot free the window while its event stack is still active.
struct ChoicePopup {
    static constexpr Index firstOption = 3; // Root, surface and scroll precede the rows.
    std::unique_ptr<JuiWindow> window;
    JuiWindow *parent = nullptr;
    Index control = none;
    std::string labels;
    std::vector<uint32_t> offsets;
    std::vector<uint32_t> indices; // Set when a popup projects enabled tabs.
    uint32_t selected = 0;
    float scroll = 0;
    JuiListModel source{};
    char query[192]{};
    std::vector<uint32_t> matches;
    uint32_t hit = JUI_NO_SELECTION;
    uint64_t revision = 1;
    void filter();
    void choose(uint32_t option);
};
}
