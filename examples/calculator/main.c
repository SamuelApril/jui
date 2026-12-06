#include "Calculator.h"
#include <stdio.h>

int main(void)
{
    JuiCalculator calc;
    jui_calculator_init(&calc);
    JuiStylesheet *sheet = NULL;
    int status = jui_calculator_stylesheet(&sheet);
    if (status == JUI_OK)
        status = jui_run_with_stylesheet("Calculator", jui_calculator_screen, &calc, sheet);
    jui_stylesheet_release(sheet);
    if (status == JUI_GPU_UNAVAILABLE)
        fputs("Calculator requires a supported hardware GPU.\n", stderr);
    else if (status != JUI_OK)
        fprintf(stderr, "Calculator could not open (JUI status %d).\n", status);
    return status;
}
