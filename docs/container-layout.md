# JUI container and JSS layout

The [syntax guide](syntax.md) shows how to group controls in C and C++.
The [JSS reference](stylesheets.md) covers loading and the cascade.

## Container calls

```c
void jui_container(const char *classes);
void jui_end(void);
```

Use these calls during a screen declaration. `jui_container` opens one group.
Its following items become children in declaration order. `jui_end` closes the
nearest open container. Containers can nest, and an empty container is valid.

The argument copies a space-separated JSS class list. `NULL` or an empty
string selects the default style. The JSS type selector is `container`.
Use the existing `jui_id` when a specific container needs an ID. Closing a
container makes it the preceding item in its parent scope, so the same ID and
class calls work after `jui_end()`.

Each screen must balance its container calls. An extra closing call, a missing
closing call, or a depth or node budget error rejects the candidate declaration.
An established window keeps its last valid view on a rejected refresh. Scoped
callbacks used by controls such as `jui_scroll` must finish within their own
container boundaries. The builder discards invalid candidates without leaking
an open group into another screen.

## Layout properties

A container defaults to vertical flow, an 8dp gap, zero padding, and an
automatic width. Sizing uses existing JUI logical units. The application owns
the set of children and their order. JSS chooses their arrangement.

| Property | Values and behavior |
| --- | --- |
| `layout` | `column`, `row`, `grid` or `stack`. A column stacks children top to bottom. A row places them left to right. A grid uses equal-width columns and fills them in declaration order. A stack layers its children in the same box, later ones on top, so a glass panel can sit over live content. |
| `gap` | Space between children or grid cells. Uses the existing 0–8192dp range. |
| `padding` | Inner space: one length for all sides, or vertical then horizontal (`4dp 8dp`). Containers inset their children; `text`, `title` and `code` labels inset their glyphs, which makes badges and chips. |
| `width` | The existing preferred width. Accepts `auto` or a positive size up to 8192dp. The parent can shrink it at narrow widths. |
| `fill` | `true` or `false` on a child of a row, column or stack. A filling child gets an equal share of remaining space after fixed children, padding, and gaps; in a stack it covers the whole box. |
| `align` | `start` or `end` on a row or column. Packs the children at the chosen end when spare space remains and there are no filling children. |
| `align-items` | `start`, `center` or `end`. In a row it places shorter items on the cross axis; in a stack it places non-filling layers on both axes. |
| `columns` | An integer from 1 through 64 for grid layout. The default is 1. |
| `span` | An integer from 1 through 64 on a grid child. The effective span is capped by the parent's current column count. |

A row with an assigned height gives child containers that height. Ordinary
controls retain their natural height. A column gives child containers its
available width, subject to their preferred widths. When a group has no
assigned main-axis extent, it measures from its children. Grid rows use the
height of their tallest child. An item that cannot fit in the remaining
columns starts the next row.

```css
.keypad { layout: grid; columns: 4; gap: 6dp; }
.wide-key { span: 2; }
.overlay { layout: stack; align-items: center; }
```

The existing type, class, ID, token, and specificity rules apply. Layout
properties participate in the existing geometry invalidation path. Interaction
states such as `:hover` and `:focus` set paint properties. JUI recomputes the
boxes and hit regions together when the effective layout changes. The same
controls and their data bindings survive a successful stylesheet reload.
[Current cascade and reload behavior](stylesheets.md#reload-state-and-rendering) ·
[CSS cascade](https://www.w3.org/TR/css-cascade-5/#cascade).

## Workspace pages

A container provides the shared page rectangle. Application state chooses the
active page and owns its session data. The workspace host also needs to manage
pane lifetimes, focus handoff, divider dragging, and saved sizes. Juicer's
outer page region uses native JUI placement. Explorer, drawer and dock
boundaries use the shared JUI splitter geometry and input. Their current
Host child pages mount in those rectangles.
[Page example](syntax.md#a-shared-page-area) ·
[Current workspace ownership](architecture.md).

`jui_split_layout_pinned` preserves one pane's requested extent while its
neighbor yields to a smaller window. A hidden pane gives all available space
to its neighbor and consumes no divider width. `jui::SplitInput` uses that
geometry for pointer hit testing, capture, the resize cursor and tooltip. It
coalesces move events and applies the last pointer position on release.
Embedding hosts supply pane state, a logical-coordinate extent and placement
callbacks. The host paints the returned grip rectangle.
The public C++ input control has no declarative JSS divider or keyboard binding
yet. [Windows mouse capture](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-setcapture) ·
[WAI-ARIA Window Splitter Pattern](https://www.w3.org/WAI/ARIA/apg/patterns/windowsplitter/).

## Implementation

One group adds one retained node. The bounded view builder copies class
names into the tree's existing storage and tracks open groups on its scope
stack. The parser resolves typed layout values through the same cascade as
paint. Flow is separate from the node's structural kind. The ordinary layout
pass places the same controls and clips their bounds for painting and input.
Column placement lays out fixed children once before distributing flexible
space. Containers share the existing painter and window surface.

The calculator keypad, Preferences, editor search and viewer toolbars,
recovery, Settings, Create project, and version control forms use the public
container syntax. Their bundled JSS is compiled as source text and parsed on
demand. The desktop shares one immutable form sheet. The legacy row, column,
and grid calls still work for existing clients.
[Retained tree](<../../src/frameworks/Juicer Native UI/src/layout/core/README.md>) ·
[Layout implementation](<../../src/frameworks/Juicer Native UI/src/layout/README.md>).

Current verification is limited to Release compilation and linking. When
runtime calibration resumes, verify changing layout on a live group with
keyboard focus in a field. Check that resize, tab order, pointer hit testing,
and scroll clipping agree with the new geometry. Check nested and empty groups,
rejection of an unbalanced declaration, and fallback to default layout after
removing a rule. Compare memory and update work using the same screens and
content in both builds. [Validation workloads](validation.md).
