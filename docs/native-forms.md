# Native forms

Hamburger and action menus, project setup, settings, tool dialogs, and
typed utility forms use JUI controls. Screens bind the state they need and
own the commands and validation that belong to their service.

Use `jui_container` with JSS form classes for controls and actions. Bind
edits to state and open repeated forms by raising their existing window.
Use the native owner for modal forms and Windows file or folder choices.

## Workspace confirmations and short selects

Use `jui::PromptOptions::workspaceConfirmation` for an explicit decision
that belongs to the active workspace. Pass the action-specific title and
button label, the project path, and the consequence separately. JUI places
the card on a DirectComposition surface over the owner's client area,
blocks input to the owner, tracks the owner's bounds, and restores focus
when the decision closes. Cancel receives initial focus. The message area
scrolls in a short window while actions remain in the footer. Page Up and
Page Down scroll the decision text while focus stays on the action.

The project command consent uses this presentation. The manifest fingerprint
and approval scope are the same as the project command service previously used.

Short `jui_choice` lists and tab overflow use the shared anchored surface.
The checked row is the committed value. Arrow keys and type-ahead move
focus, Enter commits, and Escape cancels. A shortened popup opens on the
side with more usable room and scrolls its options.

The Windows form fixture checks dialog ownership, focus restoration,
keyboard paging and cancellation, acceptance, and layout at normal and
short owner sizes with wrapped paths. It also checks that the choice stays
committed while the popup is navigated, including through type-ahead.

## Workspace tool pages and searchable selectors

Create Project, Settings, Market, and the notice reader mount in the shell's
work area beside the navigation rail. Closing a tool page returns to the
preceding page. Returning to the editor leaves open page state available
through its existing launcher. Hidden pages release their swap-chain
buffers. Smart Ignore uses the same explicit decision host as workspace
prompts and returns to its caller.

Use short selects for sets that are easy to scan. Use `jui_choice_model`
for inventories and `jui_searchable_choice` when a model already owns a
stable array of labels. Search results are virtual rows. The popup stores
matching row indexes and borrows the labels. Its current value and keyboard
selection are distinct. Toolbar view changes such as Staged/Unstaged use
tabs where the alternatives can stay visible. An explicit table background
keeps rows flat, with the active row still marked.

Project setup validates the name, path, and template before handing the
request to the project service. Problems and Diagnostics present typed
records through native controls. Verification should exercise native focus,
keyboard activation, cancellation, and late worker replies.

## Windows verification

The 27 November 2026 Windows bundle contains runtime revision `eaf2e86c`.
The native form, stylesheet, hardware rendering, and project storage tests
passed. The signed application walkthrough checked Settings save and
revert, notice search, Market release details, dependency consent, and
keyboard dismissal of the Compiler picker. It also created a Rust project
with the accepted Smart Ignore rules and verified the generated
`.gitignore`. The review was exercised in standard and narrow windows.

The installer updated the per-user app. The portable app, installed app,
and checkout launcher passed isolated startup checks and matched all 68
runtime manifest hashes. The installer matched Juicer's self-signed
certificate. Windows reported that its root certificate was untrusted.
This pass measured neither mixed-DPI behavior nor typing latency or memory
under sustained workloads.

[Project settings](../../JuicerDesktop/docs/development/build-configurations.md) · [Diagnostics](../../JuicerDesktop/docs/services/diagnostics.md)

An icon-only text label carries its accessible name without acting like a
button. Modeless forms can anchor to the focused control or virtual row
with `jui_win32_focus_bounds`, and `jui_placeholder` sets an accessible-label-preserving
field placeholder. `jui_tooltip_card` uses the shared tooltip path with
the theme's hover-card background and ink.

A virtual tree can provide row help, accessible state words, icon badges
and a command at the trailing edge. A tree style sets the row highlight,
detail ink and icon and heading sizes. Set a type-ahead callback to move
typed input to an application filter. F2 and Delete are opt-in row actions;
a key may drop onto a server through the existing inside reorder hook.

A tab strip can copy optional leading and trailing SVGs, a muted detail
label and a state description for assistive technology. Compact tabs use
28 dp. Middle-click uses the same close callback as the close button.
Pass a move callback to enable pointer reordering.

Command menus share the compact choice surface and use neutral focus
colors. Focus appears on the selected row. Menus preserve keyboard,
submenu and accessibility behavior. Toolbar menus can align to the right
edge of their named control and open above or below it.
Menu items can carry separator rows and optional hover help, including an
explanation for a disabled command.

A divider can register begin and end hooks with `jui_divider_gesture`.
The end hook runs after applying the final extent on pointer release or
capture loss, or after restoring the initial extent on Escape.
