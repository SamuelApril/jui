/* Drawing on the GPU: shapes inside the window, redrawn when they change. */
#include <jui.h>

int main(void)
{
    int bars[] = {40, 75, 55, 90, 65, 30};
    int count = 6;

    while (jui_window("Drawing")) {
        jui_title("Weekly activity");

        jui_draw(300, 160) {
            jui_gradient(0, 0, 300, 160, 14, jui_rgb(32, 34, 46), jui_rgb(20, 20, 26));
            for (int i = 0; i < count; i++) {
                float h = (float)bars[i];
                jui_round_rect(20 + i * 46.0f, 140 - h, 30, h, 6, jui_rgb(47, 111, 237));
            }
            jui_line(14, 140, 286, 140, 1, jui_rgba(255, 255, 255, 60));
            jui_circle(268, 26, 10, jui_rgb(74, 222, 128));
            jui_ring(268, 26, 15, 2, jui_rgba(74, 222, 128, 120));
        }

        jui_row() {
            if (jui_button("Shuffle", "primary"))
                for (int i = 0; i < count; i++) bars[i] = 20 + (bars[i] * 37 + i * 23) % 100;
            if (jui_button("Reset"))
                for (int i = 0; i < count; i++) bars[i] = 50;
        }
    }
    return 0;
}
