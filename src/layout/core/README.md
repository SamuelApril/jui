# View

The semantic C calls describe a compact retained tree. A reusable scratch
tree captures the next declaration after an action. Comparing it with the
current tree determines whether layout or drawing needs to run. The current
callback supplies the context for application state.

`Style.cpp` parses hex colors during view declaration. The tree holds the
resulting window palette and the optional fill and text colors for each item.
Changing a color invalidates drawing while reusing the measured layout.

`View.cpp` copies class/ID metadata separately from label text, records explicit
property precedence, and declares an optional stylesheet path. Programmatic
baselines are retained only for stylesheet consumers, enabling rule removal to
restore native values. The parser/cascade lives in `../../style`.

`List.cpp` validates on-demand row results. A list retains one node and a copied
model descriptor in the optional model vector, rather than expanding rows into
nodes or the tree text pool. Model revision changes invalidate paint; count or
row-height changes invalidate layout. Tables reuse that node and row
geometry. Copied headers and column geometry live in table-only vectors.
Only the column headers enter the retained text pool.

`ScrollBar.cpp` provides a standalone scroll range and thumb interaction for
custom-drawn views. Hosts supply their track coordinate space, render the
thumb and act on capture requests. The model allocates no memory.

Split.cpp computes weighted layout, minimum extents, collapse snap points and
divider hit testing for caller-owned groups. The allocator-free API returns
positions in the caller’s integer axis. A mounted grip uses the same layout
for dragging and for ordinary resizes.

Tabs retain packed UTF-8 labels and item widths. Tabs.cpp shares overflow and hit geometry across the renderer, input and accessibility.
Form trees use the existing fixed-height list viewport and share indentation
geometry with the canvas tree. The model owns the visible hierarchy.

Inputs whose buffers exceed 4 KiB have a separate, bounded UTF-8 snapshot.
Changes to those values repaint without measuring the rest of the form.

Virtual list readers keep the row label when optional icon markup is missing or exceeds the icon budget.

Virtual list validation accepts menu-style rows alongside the monospace
text flag. Menu lists use the same selection and activation model.

Fixed-width table cells can carry an ellipsis flag without changing their
selection, copy or accessibility text.
