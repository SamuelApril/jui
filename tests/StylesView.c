#include <jui.h>

/* Compile the public style declarations as C, alongside the C++ resolver tests. */
static void clicked(void) {}
void jui_test_style_view(void) {
    jui_button_callback("One", clicked);
    jui_class("primary large");
    jui_id("save");
    jui_button_callback("Inline", clicked);
    jui_class("primary");
    jui_background("#123");
    jui_width(77);
    jui_button_callback("Disabled", NULL);
    jui_class("primary");
    jui_text("Caption");
    jui_class("caption");
}
