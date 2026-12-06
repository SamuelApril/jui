#pragma once

#include "StyleWatch.h"
#include <memory>

namespace jui {
struct WindowStyles {
    JuiStylesheet *sheet = nullptr;
    std::unique_ptr<StyleWatch> watch;
    std::string path;
    StyleInteraction interaction{};
    JuiStyleInfo info{sizeof(JuiStyleInfo), JUI_ABI_VERSION};
    ~WindowStyles() { watch.reset(); jui_stylesheet_release(sheet); }
};
}
