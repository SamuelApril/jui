/* A to-do list: type a task, press Enter or Add, tick tasks off. */
#include <jui.h>
#include <string.h>

#define MAX_TASKS 100

int main(void)
{
    char tasks[MAX_TASKS][100] = {"Read the JUI README", "Build the examples"};
    bool done[MAX_TASKS] = {false};
    int count = 2;
    char task[100] = "";

    while (jui_window("To do")) {
        jui_title("To do");

        jui_row() {
            jui_input("What needs doing?", task, "grow");
            bool enter = jui_submitted();
            if ((jui_button("Add") || enter) && task[0] && count < MAX_TASKS) {
                strcpy(tasks[count], task);
                done[count++] = false;
                task[0] = 0;
            }
        }

        int finished = 0;
        for (int i = 0; i < count; i++) {
            jui_checkbox(tasks[i], &done[i]);
            if (done[i]) finished++;
        }

        jui_row() {
            jui_textf("%d of %d done", finished, count);
            if (jui_button("Clear done", finished ? NULL : "disabled")) {
                int kept = 0;
                for (int i = 0; i < count; i++)
                    if (!done[i]) { strcpy(tasks[kept], tasks[i]); done[kept++] = false; }
                count = kept;
            }
        }
    }
    return 0;
}
