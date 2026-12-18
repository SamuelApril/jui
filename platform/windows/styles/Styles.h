#pragma once

#include "StyleWatch.h"
#include <memory>

namespace jui {
struct WindowStyles {
    JuiStylesheet *sheet = nullptr;
    std::unique_ptr<StyleWatch> watch;
    std::string key, source, lastError;  // Declared sheets, their combined text, the last reported error.
    std::vector<std::wstring> files;     // Watched files, imports included.
    bool stale = false;                  // A watched file changed.
    StyleInteraction interaction{};
    JuiStyleInfo info{sizeof(JuiStyleInfo), JUI_ABI_VERSION};
    ~WindowStyles() { watch.reset(); jui_stylesheet_release(sheet); }
};
}
