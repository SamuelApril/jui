#pragma once
#include <jui.h>

#ifdef __cplusplus
extern "C" {
#endif
/* Override the empty-field hint while preserving the input's accessible label. */
void jui_placeholder(const char *text);
/* Focused control or virtual row bounds in client DIPs for modeless popovers. */
bool jui_win32_focus_bounds(JuiWindow *, JgeRect *);
#ifdef __cplusplus
}
#endif
