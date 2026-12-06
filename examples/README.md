# JUI examples

The [calculator](calculator/README.md) uses C and demonstrates buttons, a
value display and a grid. [Preferences](preferences/README.md) uses C++ and
shows two bound checkboxes and state-dependent controls. Both applications
include `<jui.h>` and link `JUI::NativeUI`, which contains JGE.
Both embed ordinary JSS and apply it before the first frame. The C++
example also accepts an optional stylesheet path for live edits.
