#include <jui.h>
#include <stdio.h>

int main(void)
{
    char name[64] = "";
    char greeting[96] = "";

    while (jui_window("My app")) {
        jui_stylesheet("app.jss"); /* Copied next to the program by CMakeLists.txt. */

        jui_title("My app");
        jui_input("Your name", name);
        bool enter = jui_submitted();
        if (jui_button("Greet", "primary") || enter)
            snprintf(greeting, sizeof greeting, "Hello, %s!", name[0] ? name : "world");
        if (greeting[0]) jui_text(greeting, "greeting");
    }
    return 0;
}
