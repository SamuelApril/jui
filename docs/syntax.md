# JUI syntax

This is the syntax for new JUI screens. Include `<jui.h>` and link
`JUI::NativeUI` in C or C++. JGE is part of that library.

C or C++ declares the controls, their groups, and their actions. JSS controls
how each group is arranged and styled. The screen below contains two groups.
The outer group uses the default vertical flow. The actions group gets its
horizontal layout from its stylesheet class. [HTML grouping](https://html.spec.whatwg.org/multipage/grouping-content.html#the-div-element) ·
[CSS layout direction](https://www.w3.org/TR/css-flexbox-1/#flex-direction-property).

## A screen in C

```c
#include <jui.h>

static bool line_numbers = true;

static void reset(void)
{
    line_numbers = true;
}

static void screen(void)
{
    jui_stylesheet("preferences.jss");

    jui_container("preferences");
        jui_title("Editor preferences");
        jui_checkbox("Line numbers", &line_numbers);

        jui_container("actions");
            jui_button("Reset", reset);
            jui_button("Close", jui_close);
        jui_end();
    jui_end();
}

int main(void)
{
    return jui_run("Preferences", screen);
}
```

`preferences.jss`

```css
.preferences {
    _padding: 12dp;
    _gap: 10dp;
}

.actions {
    _layout: row;
    _align: end;
    _gap: 6dp;
}
```

`jui_container("actions")` opens a group with the `actions` JSS class. The
following declarations go inside it until `jui_end()` closes it. Indentation
makes the nesting easy to read. Use `jui_container(NULL)` for a group with
default styling. A container defaults to a column. Changing `_layout` in JSS
changes the arrangement of the same children.

## Everyday calls

| Call | What it declares |
| --- | --- |
| `jui_run("Title", screen)` | A window whose contents come from `screen`. |
| `jui_container("name")` and `jui_end()` | A group and its closing boundary. Pass a JSS class or `NULL`. |
| `jui_title("Editor preferences")` or `jui_text("Ready")` | A heading or ordinary text. |
| `jui_button("Reset", reset)` | A button that calls `reset` when activated. |
| `jui_checkbox("Line numbers", &line_numbers)` | A checkbox bound to an application-owned `bool`. |
| `jui_input("Find", query, sizeof query)` | A field bound to a writable UTF-8 buffer. |
| `jui_class("primary")` | A stylesheet class for the preceding item, such as a button. |

Declare the screen's content inside `screen` and keep application state in
your variables or model. Actions change that state. JUI can read the screen
callback again to display the new state. Use `jui_run_with_stylesheet` for a
parsed sheet that should be present on the first frame without a file watcher.
[Control reference](current-syntax.md) · [JSS loading](stylesheets.md#using-it).

## A shared page area

The C code can group a navigation rail beside one active page. The application
chooses the page in `active_page()`. JSS gives each group its space.

```c
jui_container("workbench");
    jui_container("navigation");
        navigation();
    jui_end();

    jui_container("page");
        active_page();
    jui_end();
jui_end();
```

```css
.workbench { _layout: row; _fill: true; }
.navigation { _width: 52dp; }
.page { _fill: true; }
```

The workbench fills the window's available content height. Inside the row,
the navigation rail has a preferred width and the page takes the remaining
width. `active_page()` can declare Workspace, Visual Code, or Diagnostics
from application state. Juicer's production workbench uses JUI's native page
placement while the outer layout still assigns the page area beside the rail.
[Container layout rules](container-layout.md) ·
[Current workspace ownership](architecture.md).

## A custom drawing view

Use managed canvases for custom-drawn content such as a code viewport or image
preview. The screen controls around it still use JSS. The host supplies the
native parent and keeps the canvas handle on the window thread.

```c
#include <jui.h>

static JgeStatus paint(void *state, const JuiCanvasDraw *frame)
{
    (void)state;
    JgeColor ink = {0.40f, 0.71f, 0.97f, 1.0f};
    JuiPaintQuad marker = {0};
    marker.size = sizeof(marker);
    marker.abi_version = JUI_ABI_VERSION;
    marker.kind = JUI_PAINT_SOLID;
    marker.x = 8.0f;
    marker.y = 8.0f;
    marker.width = 4.0f;
    marker.height = 12.0f;
    marker.transform = (JuiPaintTransform){1, 0, 0, 1, 0, 0};
    marker.clip = (JgeRect){0, 0, frame->pixel_width, frame->pixel_height};
    marker.top = marker.bottom = ink;
    return jui_painter_quad(frame->painter, &marker);
}

static JgeStatus mount_view(void *parent, JuiCanvas **canvas)
{
    JuiCanvasViewDesc view = {0};
    view.size = sizeof(view);
    view.abi_version = JUI_ABI_VERSION;
    view.draw = paint;
    view.clear = (JgeColor){0.043f, 0.051f, 0.059f, 1.0f};
    view.interactive = true;
    JgeStatus status = jui_win32_canvas_view(parent, &view, canvas);
    if (status == JGE_OK)
        status = jui_canvas_view_fit(*canvas);
    if (status == JGE_OK)
        status = jui_canvas_view_show(*canvas, true);
    if (status != JGE_OK) {
        jui_canvas_destroy(*canvas);
        *canvas = NULL;
    }
    return status;
}
```

The painter uses physical pixels. The draw callback can be replayed when the
painter grows, so keep it free of edits and retain a borrowed texture until
the frame no longer references it. Request a redraw with
`jui_canvas_view_request`. Feed viewport resizes through
`jui_canvas_view_fit` or place the child in a physical client region.
Destroy the retained handle even after the parent closes. A C++ caller may
use `jui::drawing::Paint` and `jui::drawing::Text` from the same header.
[Canvas lifetime](<../../src/frameworks/Juicer Native UI/platform/windows/canvas/README.md>).
