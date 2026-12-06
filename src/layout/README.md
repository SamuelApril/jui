# Layout

Generic containers, sections, and the compatibility groups share the same
measure and placement rules. A container keeps its structural kind while JSS
selects column, row, or grid flow. The layout uses logical pixels and supplies
geometry for rendering, hit testing, and keyboard traversal.

Plain labels and checkbox captions wrap to the space the parent assigns.
Measure and paint share the same width-specific cached text.

The layout assigns remaining row or column space to filling children.
Containers clip children to their padded content bounds. Scroll areas use
the same retained coordinates for drawing, mouse input, and accessibility.
[Container rules](../../../../../docs/jui/container-layout.md).

Virtual tables share list placement and clipping. A fixed header and any
horizontal scrollbar reserve space before computing the scrollable body.

Tabs measure their label widths in logical units and take one fixed-height row.
