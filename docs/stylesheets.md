# JSS live styles

This reference covers current JSS. See [container layout](container-layout.md)
for placement and sizing rules.

JSS v2 (21 November 2026) uses CSS property names and adds shapes, borders,
shadows, gradients, opacity, typography, stack layers, backdrop blur, liquid
glass and an application theme that canvases read. The language section below
is the contract; [v2 design and research](#v2-design-and-research) explains it.

First implemented 15 November 2026. JUI can load a stylesheet without rebuilding the
application or rerunning its screen callback. The native parser compiles bounded
text into immutable typed rules. File watching is optional and off by default.
The supplied `JSS_Language_Architecture_v0.1.md` and screenshots were design
suggestions, not an implementation specification. This document is the current
contract; the proposal's broader component catalog remains unimplemented.

## Using it

```c
#include <jui.h>

int main(void)
{
    while (jui_window("Example")) {
        jui_stylesheet("app.jss");
        if (jui_button("Save", "primary")) { /* save */ }
    }
}
```

```css
/* app.jss, next to the program */
@import "theme.jss";

.primary { background: var(--accent); color: var(--foreground); radius: 8dp; }
.primary:hover { background: #426b96; }
.primary:pressed { background: #274563; }
```

```css
/* theme.jss */
:root { --accent: #31547a; --foreground: #eef4ff; }
```

It works like `<link rel="stylesheet">` in HTML:

- **Anywhere, as many as you like.** Call `jui_stylesheet` at the top of the
  loop, inside a page's `if`, or inside a group. Sheets apply in the order they
  are declared, so later rules win, and variables from one sheet work in the
  others.
- **On while their line runs.** A sheet declared inside your Settings page
  styles the window only while Settings is shown. Leave the page and it turns
  off. Style by class (`.settings-row`) rather than by bare element names if a
  page sheet should not touch the rest of the window.
- **`@import "file.jss";`** pulls in another file, relative to the importing
  file. `url("file.jss")` also works. A file imported twice is included once.
- **Found next to the program.** Relative paths are looked up next to the
  `.exe`, then in each parent folder (so a program in `build/Release` finds
  `app.jss` in your project folder), then in the current folder. Absolute
  paths are used as given.
- **Loaded before the first frame.** The window opens already styled, at the
  right size.
- **Live.** Save any of the files (imports included) and the running app
  updates. Text you typed, focus and scroll positions stay.
- **Mistakes don't break the app.** A syntax error is printed as
  `theme.jss:12:5: message` (to the console and the debugger) and the last good
  look stays until you fix it. A missing file is reported and skipped.
- **Inline styles.** `jui_style("button { radius: 12dp; }")` works like a
  `<style>` tag, for small programs that ship as one `.exe`.

Classes go on the item itself: `jui_button("Save", "primary")`. The older
`jui_class("primary")` after an item still works. Programs that manage
stylesheet handles themselves can still pass a parsed sheet to
`jui_run_with_stylesheet(title, screen, state, sheet)`.

## Supported language

| Feature | Contract |
| --- | --- |
| Element selectors | `container`, `column`, `section`, `row`, `grid`, `scroll`, `title`, `text`, `code`, `value`, `button`, `checkbox`, `input`, `text_area` (a `jui_text_area`; `input` does not match it), `choice`, `list`, `table`, `tabs`. Only declared items are matched. |
| Other selectors | `*`, `.class`, `#id`, one compound such as `button.primary.large:hover`, comma-separated alternatives |
| States | `hover`, `pressed`, `focus`, `focus-visible`, `enabled`, `disabled`, `checked`, `unchecked`, `selected` |
| Tokens | `:root { --name: value; }` and `var(--name)` or `var(--name, fallback)` anywhere inside a value, so tokens compose (`shadow: var(--lift) #0006;`). Forward references are allowed; cycles are rejected. |
| Syntax | Case-sensitive ASCII identifiers, block comments, required semicolons, optional UTF-8 BOM |

### Properties

Lengths are logical `dp` (`12dp`, or a bare `0`). Colors are `#RGB`, `#RGBA`,
`#RRGGBB`, `#RRGGBBAA` (alpha last, sRGB) or `transparent`.
`jui_parse_color` applies the same hexadecimal parsing to embedded resource
values. It writes RRGGBBAA only if the input is valid.

| Property | Values | Applies to |
| --- | --- | --- |
| `background` | a color, or `linear-gradient([<angle>deg,] <from>, <to>)` (CSS angles: 0deg up, 90deg right, 180deg down, the default) | every item |
| `color` | text color | labels, controls, section headings |
| `radius` | corner radius, `0` to 1024dp; replaces the control's built-in corner | every item |
| `border` | `<width> <color>` in either order, or `none`; drawn inside the shape over the fill | every item |
| `shadow` | `<x> <y> <blur> [<spread>] <color>` or `none`; one CSS box shadow, never painted under the item itself | every item |
| `opacity` | `0` to `1` or a percentage; multiplies the item and its descendants | every item |
| `backdrop` | `blur(<dp>)`, `glass`, `glass(<dp>)` or `none`. `blur` frosts what is drawn behind the item. `glass` is clear liquid glass: a squircle-rimmed lens that refracts the sharp backdrop (Snell's law, six-wavelength dispersion), reflects it at the rim (Schlick Fresnel) and adds GGX highlights and a rim caustic; `glass(<dp>)` frosts the backdrop first. `background` becomes the tint. | containers, rows, columns, grids, sections |
| `height` | a length; replaces a control's built-in height (36dp buttons, 32dp fields, 28/34dp tab strips) for compact toolbars. `jui_height` sets it in code. | buttons, fields, choices, tab strips and other leaf controls; groups ignore it |
| `font-size` | `6dp` to `96dp` | text-bearing items |
| `font-weight` | `100` to `900`, `normal`, `medium`, `semibold`, `bold` | text-bearing items |
| `font` | `ui` (the system UI face) or `mono` | text-bearing items |
| `transition` | `[all] <time> [<easing>]` or `none`; time in `ms` or `s` (at most 10s); easing `ease` (default), `linear`, `ease-in`, `ease-out`, `ease-in-out` or `spring` | every item except lists and tab strips |
| `layout`, `gap`, `padding`, `fill`, `align`, `align-items`, `columns`, `span`, `width` | see [container layout](container-layout.md#layout-properties) | groups; `padding` also on `text`, `title`, `code` |

Interaction states (`:hover`, `:pressed`, `:focus`, `:focus-visible`) accept paint properties only
(`background`, `color`, `radius`, `border`, `shadow`, `opacity`, `backdrop`,
`transition`).

### Transitions

```css
button.go { background: #2a6fdb; radius: 8dp; transition: 160ms ease-out; }
button.go:hover { background: #3b82f6; radius: 12dp; shadow: 0 6dp 18dp #2a6fdb66; }
```

An item with `transition` animates every paint change instead of jumping:
fill and gradient stop, border color and width, label color, radius, the
shadow, opacity, and the built-in hover shading and focus ring of buttons,
inputs and choices. Changes come from interaction states, a refreshed
declaration (for example `selected`) or a reloaded sheet. As in CSS, the
destination's `transition` applies, colors blend in premultiplied space (a
fill fading in never darkens), and reversing a running transition takes only
the time already spent. `spring` overshoots by about 5% and settles. Layout
properties never animate. When Windows "Animation effects" is off, changes jump.

A first appearance does not animate. Items are tracked by their place in the
declaration, so a structural change that moves an item can snap its look.

### The window

```css
window { backdrop: mica; background: #14161c99; }   /* translucent: the material shows through */
```

`window` is the top-level window itself. It accepts `background`, the surface
behind every item, and `backdrop: mica | acrylic | tabbed | liquid | liquid(<dp>) | none`, the
Windows 11 system materials (DWMWA_SYSTEMBACKDROP_TYPE, build 22621 and
later). Mica tints the window with the desktop wallpaper, Acrylic is a live
frosted view of what is behind the window, and tabbed is the stronger Mica
used behind tab strips. A window chooses its surface when it opens, from its
own sheet or else the application theme (`jui_theme_set`): with a material it
is created without a redirection bitmap and JGE presents through
DirectComposition with premultiplied alpha. The window background may then be
translucent, and text in that window uses grayscale antialiasing, because
subpixel coverage needs a known opaque background. The `--window` palette role
stays opaque: controls use it too (check marks, the glass tint). Without a
material, or without a window `background`, the window surface is the opaque
`--window`. On Windows versions without system backdrops the
window stays opaque too. A material added by a later sheet reaches only the
title bar and frame until the window is opened again. Embedded views and
popups do not take a material.

### Themes: palette roles and canvas tokens

A sheet's `:root` tokens do three jobs:

1. **Rules** use them through `var()`.
2. **Palette roles** theme the controls JUI draws itself: `--window`,
   `--surface` (buttons), `--field` (inputs, values), `--text`, `--muted`,
   `--disabled`, `--border`, `--focus` and `--accent` (selected buttons, list
   selection, text selection). A window applying the sheet takes them, with no
   `jui_theme` call.
3. **Application tokens** serve code that draws its own pixels. Install one
   sheet as the application theme with `jui_theme_set`; read it with
   `jui_theme_color` / `jui_theme_length` (C) or `jui::drawing::Theme` (C++),
   which caches the value until the theme generation changes:

```cpp
static const jui::drawing::Theme paper{"viewer-paper"}, rule{"hex-rule"};
paint.fillRect(rect(), paper);          // converts to jui::drawing::Color
p.fill(box, rule.rgba());               // packed RRGGBBAA for raw painters
```

Application code therefore keeps no color literals. Juicer's theme is
`resources/themes/nocturne.jss` (base palette, palette roles, one role token
per canvas surface) joined with `native-forms.jss` (form rules) at build time
by `jui_embed_stylesheet`, which accepts a list of files. Changing the theme
at run time advances the generation; canvases pick it up on their next frame,
but nothing yet asks every view to repaint.

`jui_class` replaces the previous item's space-separated class list; `jui_id`
replaces its style ID. Both copy their arguments, support NULL/empty to clear, and
work after container calls. Classes require no registration. IDs are selectors,
**not stable reconciliation keys**; repeated IDs match repeated controls. The
ordinary C/C++ calls remain valid, with no bracket macro or source preprocessor.

Specificity compares ID count, class/state count, then type count. Later source
order wins ties, independently for each property. Explicit `jui_background`,
`jui_text_color`, `jui_width`, `jui_gap`, `jui_fill`, `jui_span` and
`jui_align_right` override their corresponding stylesheet values. Explicit
NULL colors restore the native default and still win.
There is no inheritance. Text colors apply to labels, controls and section
headings; gap applies to groups. Generic selectors skip properties a matched kind
does not own. Backgrounds apply to groups, scroll viewports and leaves.

Hover, pressed and focus match enabled interactive controls. Focus-visible
matches keyboard focus and focused text entry, where keyboard input is
expected. Pointer focus still matches focus. Checked/unchecked match
checkboxes, selected follows `jui_selected`. Interaction selectors accept colors
only, avoiding layout/hit-test feedback on pointer movement. A winning interaction
background replaces the built-in hover tint. Only buttons, inputs, choices and
tabs have that tint; lists, trees and tables never brighten as a whole on
hover. Give them a look with `list:hover`/`tree:hover` backgrounds, or a
per-row highlight with `JuiTreeStyle::hover_rgba`. Default focus borders, disabled
behavior, keyboard actions and application state remain owned by JUI.

Unknown properties, types, states, units and grammar reject the candidate with a
line/byte-column diagnostic. A completely empty file is a valid request to remove
all rules. Tokens are resolved at parse time, not retained expression graphs.
Token values are checked against the consuming property. A cyclic token or an
unresolved token without fallback is rejected even when it is not consumed.

Limits: 256 KiB source; 512 selectors; 2048 declarations; eight alternatives per
list; four classes and one ID per compound; eight classes per item; 63 bytes per
identifier; 160 bytes per value (512 resolved); 512 tokens; 16 value/reference levels. Existing
4096-node and 64-KiB tree metadata budgets still apply. Long or malformed input
cannot add unbounded recursion or retained rule storage.

## Reload, state and rendering

`StyleWatch.cpp` owns a cancellable worker per opted-in window, a directory change
notification and a single-result mailbox. It handles editor rename/replacement
saves, waits 75 ms to coalesce notifications, retries transient read failures up
to three times, and reads/parses away from the input thread. It compares source
bytes before parsing unchanged files. No idle polling, filesystem reads, parser,
or background worker exists for ordinary windows without file styles. Directory
notifications may cause a read for an unrelated file change; unchanged target
contents do not produce a generation. Network/removable filesystems and directory
replacement have not been validated. Shutdown cancels pending reads and joins the
worker before destroying the destination HWND.

The owner thread publishes a successful generation. A semantic rule diff includes
removed rules, resolved token values and cascade order. The first implementation
**scans node bindings**, matching changed selectors, and runs the full cascade
only for affected nodes. It is not yet a class-to-node reverse index. A semantic
no-op skips the scan. On normal C/C++ screen refreshes, unchanged selector inputs
and programmatic baselines reuse their resolved values; editing text alone does
not rerun every control's cascade. Pointer/focus changes use six inline index slots
and do not allocate a change list.

Color reloads patch retained CPU background/text vertex ranges, preserving
measurements, layout, input buffer, selection/caret, focus, callbacks and scroll.
Adding a background where no geometry existed rebuilds scene geometry while
retaining layout. Effective geometry changes use JUI's whole-view layout pass,
with a separate candidate tree. Styles never execute application callbacks.
**JGE still uploads the complete changed scene vertex buffer and presents a full
frame.** Partial GPU writes, damage-region presentation, incremental layout and
complete browser-style live C/C++ structural editing are separate future work.

Virtual `list` controls rebuild visible row geometry for color changes while
retaining layout; individual virtual rows are not separate selector targets.
Their label working set remains bounded during scrolling. See the
[list and native-review contract](juicer/ignore-review.md).

For unsaved editor text, parse with `jui_stylesheet_parse` on a host worker and
publish the resulting immutable handle with `jui_win32_set_stylesheet` on the
window owner thread. Publication retains it; release the caller's reference with
`jui_stylesheet_release`. A host should revision-check its results before publishing.
Manual publication and the per-view file watcher are mutually exclusive. Pass NULL
to clear a manual sheet. There is no JIE editor integration or inspector yet.

`jui_win32_style_info` reports successful generations, examined/restyled/changed
node counts and the latest file diagnostic. Source failures retain the previous
valid sheet. Diagnostics are data for the host; they do not interrupt typing with
dialogs. Counts describe the last publication, not subsequent pointer movement.
`retained_bytes` estimates the active sheet and active baseline capacities; it
excludes the spare tree, style-name pools, watcher/stack, allocator, scene and GPU.
It is not process memory. GPU allocation/device failures still use the existing
JUI/JGE failure path, not a promised graphics-recovery mechanism.

## Review and research decisions

| Primary reference | Decision for JUI |
| --- | --- |
| [Blink style invalidation](https://chromium.googlesource.com/chromium/src/+/HEAD/third_party/blink/renderer/core/css/style-invalidation.md) separates finding affected elements from recalculation. | Diff typed rules, then resolve only matching controls. Start with a bounded binding scan; add reverse indices if measured workloads justify their memory. |
| [GTK CSS nodes](https://gnome.pages.gitlab.gnome.org/gtk/gtk4/css-overview.html) expose named elements, classes and states. | Match JUI's actual node kinds; defer component parts until controls export real contracts. |
| [W3C specificity](https://www.w3.org/TR/selectors-4/#specificity) defines lexicographic selector precedence. | Use that familiar order within the deliberately limited selector grammar, with explicit native properties above sheets. |
| [RmlUi FAQ](https://mikke89.github.io/RmlUiDoc/pages/faq.html) describes stylesheet reload and logical `dp` scaling. | Keep styles separate from application structure and map dimensions to JUI's existing logical units. |
| [Windows change notifications](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstchangenotificationw) report directory changes; [ReadDirectoryChangesW](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-readdirectorychangesw) can identify individual files. | Use one bounded notification handle per opted-in file consumer, read on a worker, compare bytes, support rename saves. A shared dependency watcher becomes useful when imports exist. |

These are architectural lessons; no third-party parser, code, CSS engine or new
license obligation was imported. Reusing JBE's web CSS stack would add semantics,
dependencies and retained data beyond the native contract.
Full incremental parsing is premature at 64 KiB; changed-rule invalidation is more
useful than maintaining edit-sensitive parser state for this first language.

Still absent: keyframe animations, descendant selectors, `::part`,
imports and media queries, multiple shadows or gradient stops, and live
structural editing (that needs stable keys and a code/module update path).
Properties are added only with their native setter, invalidation category,
renderer and tests.

## V2 design and research

**Rendering.** Every fill is one signed-distance rounded rectangle in the
scene shader (`Scene.hlsl`, `Shapes.hlsli`): radius, a border of any width
composited over the fill, and a two-stop gradient evaluated along the CSS
gradient line. Shadows are a separate quad using Evan Wallace's closed-form
Gaussian of a rounded rectangle (CC0), cut out under the item as CSS does. A
scene without `backdrop` renders as before in one pass. With backdrop layers it
renders into a frame target in segments: before each blur or glass item it
builds a dual-filter (Kawase) pyramid of what is drawn so far, draws the item
from it (`Effects.hlsl`), continues, and copies the frame to the window. The
level count follows the blur radius. Targets exist only while such items do.
Color-only patches still skip geometry; items with rich paint are rebuilt
without relayout.

**Typography.** Labels are keyed by a `Font` (size, weight, family) instead of a
control kind; DirectWrite formats are cached in a bounded set of 32.

**Liquid windows.** `window { backdrop: liquid(26dp); background: #11121488; }`
turns an in-window dialog (`jui_win32_open_dialog`) into one floating slab of
clear liquid glass with that corner radius. The host captures the owner window
with Windows Graphics Capture on JUI's Direct3D 11 device (two owner-sized
frame buffers, released with the window; no cursor or capture border) and
copies what lies under the dialog before each render. The slab draws a contact
shadow in an 18dp margin, a frosted body from the dual-filter pyramid tinted
with `background` for legibility, and a clear refracting rim over it; the
dialog's content is laid out inside the slab. Other windows treat `liquid` as
no material. Without Windows Graphics Capture the slab shows its tint.

**Layout.** `layout: stack` layers children in one box (like SwiftUI's ZStack or
a CSS grid area), which is what makes glass over content possible in a flow
layout. Hit testing prefers the topmost item.

| Reference | Decision for JUI |
| --- | --- |
| [GPUI `Styled`](https://docs.rs/crate/gpui/0.2.2/source/src/styled.rs) and Tailwind: a small set of composable style primitives over one element model | Keep JUI's ordinary calls for structure and put every visual decision in JSS with CSS-familiar names; no per-control styling API. |
| [Fast rounded-rectangle shadows](https://madebyevan.com/shaders/fast-rounded-rectangle-shadows/), [blurred rounded rects](https://raphlinus.github.io/graphics/2020/04/21/blurred-rounded-rects.html), [Flutter Impeller rrect blur](https://flutter.googlesource.com/mirrors/engine/+/HEAD/impeller/entity/shaders/rrect_blur.frag) | Analytic shadow in one quad, constant cost for any blur radius; no offscreen pass. |
| [Dual filtering (Bjorge, SIGGRAPH 2015)](https://community.arm.com:443/cfs-file/__key/communityserver-blogs-components-weblogfiles/00-00-00-20-66/siggraph2015_2D00_mmg_2D00_marius_2D00_notes.pdf), [KWin blur](https://invent.kde.org/plasma/kwin/-/blob/0179f741bbd4cc01da5866fdf7b6a302869a099b/effects/blur/blur.h), [dual Kawase explained](https://blog.frost.kiwi/dual-kawase/) | Backdrop blur through a half-resolution pyramid; most work happens at low resolution. |
| Liquid glass write-ups: [Prismal](https://raw.githubusercontent.com/styropyr0/Prismal/master/TECHNICAL.md), [Haze](https://chrisbanes.github.io/haze/latest/effects/liquid-glass/), [WebGL2 series](https://javascript.plainenglish.io/building-real-liquid-glass-for-the-web-with-webgl2-shaders-part-1-fd6c8dc9f6da) | SDF mask, normals from the SDF, refraction offsets into a pre-blurred backdrop, dispersion and a specular rim. Implemented natively; no code was imported. |
| [DWM system backdrops](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwm_systembackdrop_type), [CreateSwapChainForComposition](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_2/nf-dxgi1_2-idxgifactory2-createswapchainforcomposition), [per-pixel transparency with DirectComposition](https://msdn.microsoft.com/en-us/magazine/dn745861.aspx) | `window { backdrop: mica; }`. The window is created with `WS_EX_NOREDIRECTIONBITMAP`; JGE's opt-in transparent surface is a premultiplied flip-sequential composition swap chain on one DirectComposition visual; the frame is extended over the client area. Opaque windows keep the HWND swap chain. |
| [CSS Transitions Level 2](https://drafts.csswg.org/css-transitions-2/), WebKit's UnitBezier solver, SwiftUI-style springs | `transition: <time> [<easing>]` on paint only. The named cubic curves are solved with Newton steps and bisection; `spring` is the closed-form underdamped step response (damping 0.7). Interrupted transitions start from the current look; reversals use the CSS reversing shortening factor. The scene keeps one record per transitioned item and re-arranges only on frames while one runs, paced by the swap chain; settled windows submit no frames. |

**Checked.** `jui_stylesheet_contracts` parses every new property, token
composition, palette roles and the theme API, and rejects malformed values.
`JuicerJuiStyleSample out.bmp [sheet.jss]` renders a stack with gradients,
pills, a badge, a liquid-glass card with shadow and a gradient button; the
capture was inspected at 100% scale on a hardware adapter. Not yet measured:
GPU time of the blur passes, other DPI scales, and the WARP fallback.

Transitions and the window material (22 November 2026): the contract test
checks `transition` and `window` parsing and rejections, curve end points and
monotonicity, the spring's overshoot band, premultiplied color blending, the
reversing shortening factor and the jump when animation is off.
`JuicerJuiStyleSample --window <prefix>` opens a top-level Mica window and
focuses a button with a 480ms linear transition. On the development PC the
button read `#2a6fdb` at rest, `#8163ad` about 240ms after focus and `#e2557a`
at the end, which is the declared start and end with an intermediate value
between them. The window color differed from the opaque `--window` and varied
slightly across the client area, consistent with DWM drawing the material
beneath. Not measured: the cost of a re-arranged frame in large trees, Acrylic
and tabbed captures, and an inactive window (Windows draws a solid fallback).

## Verification and delivery

`jui_stylesheet_contracts` compiles the public API from C and tests cascade,
tokens, precedence, interaction, declaration removal, diagnostics, budgets,
truncated input and 2000 deterministic malformed mutations. Its 500-button
fixture checks exactly three restyles for a shared-class color edit and no layout,
then checks semantic no-op and screen-refresh reuse.

`jui_win32_hardware_calculator` also runs `StyleWindows.cpp`: real filesystem
reload, atomic replacement, malformed/deleted recovery, empty-file reset,
presented colors/hover, layout edits, manual publication and draft/focus/caret
preservation. `Capture.h` shares the existing composed-desktop capture helper.
The same fixture reports synthetic insert/backspace dispatch with and without
styles. These are bounded fixtures, not proof of zero end-to-end typing latency.
See [validation](stylesheets-validation.md) for measured results and package state.
