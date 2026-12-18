/* Hello, JUI: a window with a counter.
 *
 *   gcc main.c -I jui/include -L jui/bin -ljui -o hello.exe
 *   cl  main.c /std:c11 /I jui\include /link /LIBPATH:jui\lib jui.lib
 */
#include <jui.h>

int main(void)
{
    int count = 0;

    while (jui_window("Hello JUI")) {
        jui_title("Counter");
        jui_textf("You clicked %d times.", count);

        jui_row() {
            if (jui_button("Add one", "primary")) count++;
            if (jui_button("Reset")) count = 0;
        }
    }
    return 0;
}
