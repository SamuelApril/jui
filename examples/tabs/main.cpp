// Tabs and pages in C++: the same jui.h, with C++ conveniences.
#include <jui.h>

int main()
{
    uint32_t page = 0, theme = 0;
    bool dark = true, sounds = false, updates = true;
    char nickname[48] = "";
    int saves = 0;
    const char *themes[] = {"Juice", "Graphite", "Paper"};
    const JuiTabItem tabs[] = {{"General", 0}, {"Notifications", 0}, {"About", 0}};

    while (jui_window("Settings")) {
        jui_tabs("Sections", tabs, 3, &page);

        if (page == 0) {
            jui_input("Nickname", nickname);
            jui_choice("Theme", themes, &theme);
            jui_checkbox("Dark mode", &dark);
        } else if (page == 1) {
            jui_grid(2) {
                jui_checkbox("Sounds", &sounds);
                jui_checkbox("Updates", &updates);
            }
        } else {
            jui_text("Built with JUI, a native UI library for C and C++.");
            jui_code("#include <jui.h>");
        }

        if (jui_button("Save", "primary")) saves++;
        if (saves) jui_textf("Saved %d time%s", saves, saves == 1 ? "" : "s");
    }
}
