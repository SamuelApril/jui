#include <jui.h>
#include "jui_preferences_jss.h"

namespace {
class Preferences {
    const char *stylesheet_ = nullptr;
    bool wrap_ = true;
    bool lineNumbers_ = true;
    bool defaults_ = true;
    char name_[80]{};

    static Preferences &current() { return *static_cast<Preferences *>(jui_state()); }
    static void reset() {
        auto &self = current();
        self.wrap_ = self.lineNumbers_ = self.defaults_ = true;
        self.name_[0] = 0;
    }
    static void changed() {
        auto &self = current();
        self.defaults_ = self.wrap_ && self.lineNumbers_ && !self.name_[0];
    }

    static void editor() {
        auto &self = current();
        jui_checkbox("Wrap long lines", &self.wrap_);
        jui_on_change(changed);
        jui_checkbox("Show line numbers", &self.lineNumbers_);
        jui_on_change(changed);
    }

    static void screen() {
        jui_window_size(340, 294);
        // A command-line override enables live reload of the same layout rules.
        jui_stylesheet(current().stylesheet_);
        jui_title("Preferences");
        auto &self = current();
        jui_input("Profile name", self.name_, sizeof(self.name_));
        jui_class("profile");
        jui_on_change(changed);
        jui_container("editor");
        jui_text("Editor");
        editor();
        jui_end();
        jui_text(current().defaults_ ? "Using defaults" : "Using custom settings");
        jui_button("Restore defaults", current().defaults_ ? nullptr : reset);
        jui_class("primary");
    }
public:
    explicit Preferences(const char *stylesheet) : stylesheet_(stylesheet) {}
    int run() {
        JuiStylesheet *sheet = nullptr;
        const auto parsed = jui_stylesheet_parse(jui_preferences_jss, sizeof(jui_preferences_jss) - 1, &sheet, nullptr);
        if (parsed != JUI_OK) return parsed;
        const auto status = jui_run_with_stylesheet("JUI Preferences", screen, this, sheet);
        jui_stylesheet_release(sheet);
        return status;
    }
};
}

int main(int argc, char **argv) {
    Preferences app(argc > 1 ? argv[1] : nullptr);
    return app.run();
}
