# JSS runtime

`Parser.cpp` validates bounded JSS text into immutable typed rules. `Stylesheet.h`
defines private values/selectors and the shared ownership boundary. `Resolve.cpp`
applies the cascade, diffs generations and restores programmatic baselines.
Layout values use the same data model on the stylesheet and view node.
File IO and publication belong to the Windows host, not the parser or painter.
See [JSS contract](../../../../../docs/jui/stylesheets.md) for syntax and limits.

JSS v2 uses CSS property names. `Parser.cpp` also resolves `var()` anywhere in a
value, keeps the resolved `:root` tokens sorted for lookups, and collects the
palette role tokens. `Theme.cpp` holds the application theme (`jui_theme_set`)
that canvases read through `jui_theme_color` or `jui::drawing::Theme`.
Resource consumers call `jui_parse_color` to use the same hexadecimal decoder
as theme tokens.
The parser also reads `transition` and the `window` rule (background and system
material); both are described in the JSS contract.

The `table` element styles virtual tables through the same enabled, hover,
pressed and focus states as virtual lists.

The `tabs` element styles the retained tab strip through the standard control states.
The `tree` selector styles a form's virtual outline through the normal
element, class and state cascade.

The focus-visible state resolves from input modality alongside ordinary focus.
