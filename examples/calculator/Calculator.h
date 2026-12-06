#ifndef JUI_CALCULATOR_H
#define JUI_CALCULATOR_H

#include <jui.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The native example and the desktop dialog use the same opening size. */
enum { JUI_CALCULATOR_WIDTH = 304, JUI_CALCULATOR_HEIGHT = 296 };

typedef struct JuiCalculator {
    char display[32];
    double left;
    char operation;
    unsigned replace, failed;
} JuiCalculator;

void jui_calculator_init(JuiCalculator *calc);
void jui_calculator_screen(void);
int jui_calculator_stylesheet(JuiStylesheet **sheet);

#ifdef __cplusplus
}
#endif
#endif
