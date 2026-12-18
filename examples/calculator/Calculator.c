#include "Calculator.h"
#include "jui_calculator_jss.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void jui_calculator_init(JuiCalculator *calc)
{
    const JuiCalculator empty = {"0", 0, 0, 1, 0};
    *calc = empty;
}

static JuiCalculator *calculator(void) { return jui_state(); }
static void clear(void) { jui_calculator_init(calculator()); }

static void enter(char digit)
{
    JuiCalculator *calc = calculator();
    if (calc->failed)
        clear();
    if (calc->replace) {
        strcpy(calc->display, "0");
        calc->replace = 0;
    }
    if (digit == '.' && strchr(calc->display, '.'))
        return;
    size_t at = strlen(calc->display);
    if (digit != '.' && at == 1 && calc->display[0] == '0')
        at = 0;
    if (at < 15) {
        calc->display[at] = digit;
        calc->display[at + 1] = '\0';
    }
}

static void sign(void)
{
    JuiCalculator *calc = calculator();
    if (calc->failed || strcmp(calc->display, "0") == 0)
        return;
    const size_t length = strlen(calc->display);
    if (calc->display[0] == '-')
        memmove(calc->display, calc->display + 1, length);
    else if (length + 1 < sizeof(calc->display)) {
        memmove(calc->display + 1, calc->display, length + 1);
        calc->display[0] = '-';
    }
}

static void backspace(void)
{
    JuiCalculator *calc = calculator();
    if (calc->failed) {
        clear();
        return;
    }
    if (calc->replace)
        return;
    const size_t length = strlen(calc->display);
    if (length <= (size_t)(1 + (calc->display[0] == '-')))
        strcpy(calc->display, "0");
    else
        calc->display[length - 1] = '\0';
}

static void result(JuiCalculator *calc, double value)
{
    if (!isfinite(value)) {
        strcpy(calc->display, "Error");
        calc->failed = 1;
    } else {
        // Give the display a fixed useful precision, including small results.
        snprintf(calc->display, sizeof(calc->display), "%.12g", value == 0 ? 0.0 : value);
    }
}

static void operate(char requested)
{
    JuiCalculator *calc = calculator();
    if (calc->failed)
        return;
    double value = strtod(calc->display, NULL);
    if (calc->operation && (!calc->replace || requested == 0)) {
        if (calc->operation == '/' && value == 0) {
            strcpy(calc->display, "Error");
            calc->failed = 1;
            calc->operation = 0;
            calc->replace = 1;
            return;
        }
        switch (calc->operation) {
        case '+': value = calc->left + value; break;
        case '-': value = calc->left - value; break;
        case '*': value = calc->left * value; break;
        case '/': value = calc->left / value; break;
        }
        result(calc, value);
    }
    calc->left = value;
    calc->operation = requested;
    calc->replace = 1;
}

static void zero(void) { enter('0'); }
static void one(void) { enter('1'); }
static void two(void) { enter('2'); }
static void three(void) { enter('3'); }
static void four(void) { enter('4'); }
static void five(void) { enter('5'); }
static void six(void) { enter('6'); }
static void seven(void) { enter('7'); }
static void eight(void) { enter('8'); }
static void nine(void) { enter('9'); }
static void decimal(void) { enter('.'); }
static void divide(void) { operate('/'); }
static void multiply(void) { operate('*'); }
static void subtract(void) { operate('-'); }
static void add(void) { operate('+'); }
static void equals(void) { operate(0); }

static void keys(void)
{
    jui_button_callback("C", clear);
    jui_button_callback("±", sign);
    jui_button_callback("←", backspace);
    jui_button_callback("÷", divide);
    jui_button_callback("7", seven);
    jui_button_callback("8", eight);
    jui_button_callback("9", nine);
    jui_button_callback("×", multiply);
    jui_button_callback("4", four);
    jui_button_callback("5", five);
    jui_button_callback("6", six);
    jui_button_callback("−", subtract);
    jui_button_callback("1", one);
    jui_button_callback("2", two);
    jui_button_callback("3", three);
    jui_button_callback("+", add);
    jui_button_callback("0", zero);
    jui_class("double-key");
    jui_button_callback(".", decimal);
    jui_button_callback("=", equals);
    jui_class("equals");
}

void jui_calculator_screen(void)
{
    const JuiCalculator *calc = calculator();
    jui_window_size(JUI_CALCULATOR_WIDTH, JUI_CALCULATOR_HEIGHT);
    jui_value(calc->display);
    jui_container("calculator-keys");
    keys();
    jui_end();
}

int jui_calculator_stylesheet(JuiStylesheet **sheet)
{
    /* The standalone host and its embedded fixture share the same layout. */
    return jui_stylesheet_parse(jui_calculator_jss, sizeof(jui_calculator_jss) - 1, sheet, NULL);
}
