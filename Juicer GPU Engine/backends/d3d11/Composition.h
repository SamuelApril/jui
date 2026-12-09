#pragma once

// One DirectComposition tree per top-level window, mirroring its HWND tree.
//
// Every JGE surface draws into its own texture and, on present, copies it into
// a composition surface attached to its window's visual. Window geometry
// (offset, clip, z-order, visibility) is copied from the live HWNDs into the
// visuals when the tree commits. Surface updates and visual changes reach the
// screen only on Commit (see the DirectComposition "composition surface"
// documentation), so a layout step that moves several panels and repaints
// them becomes one atomic screen update when it commits once. This is the
// model Chrome's DirectComposition presenter and single-surface UIs such as
// Zed rely on; separate HWND swap chains cannot be synchronised.
//
// Each top-level window gets a topmost target, so the tree composes above
// child HWNDs. Content that renders on its own (an embedded browser's
// composition swap chain, the mobile emulator's shell overlay) joins the tree
// through jge_win32_composition_content/overlay instead (jui.h).
//
// All functions run on the thread that owns the windows and their surfaces.

#include <windows.h>
#include <dcomp.h>
#include <wrl/client.h>
#include <jui.h>

namespace jge::d3d11::composition {
struct Node;

// The shared composition device, created on first use. Null when unavailable.
IDCompositionDesktopDevice *device() noexcept;

// Visual for `window`, creating the chain of ancestor visuals up to the
// top-level window's target. Released with detach().
Node *attach(HWND window) noexcept;
// Content shown beneath the window's child windows; null clears it.
void setContent(Node *node, IUnknown *content) noexcept;
// Clears the window's content when content is what it currently shows.
void releaseContent(Node *node, IUnknown *content) noexcept;
void detach(Node *node) noexcept;

// Publish pending updates now, or at the end of the outermost deferral.
void changed() noexcept;
// Deferral nests; flush() at depth zero commits whatever is pending, even with
// no surface update, so moved windows always carry their visuals with them.
void defer() noexcept;
void flush() noexcept;
bool deferred() noexcept;

// Signal `event` after the compositor's next frame. Emulates a swap chain's
// frame-latency waitable object for pacing continuous rendering.
void signalAfterComposition(HANDLE event) noexcept;

// Interop behind jge_win32_composition_content/overlay (jui.h).
JgeStatus host(HWND window, IUnknown *content) noexcept;
JgeStatus overlay(HWND window, IDCompositionVisual *visual) noexcept;
// Solid fill beneath the whole tree of `window`'s top-level window; `pixel`
// is a 1x1 composition surface (see jge_win32_surface_backdrop).
JgeStatus backdrop(HWND window, IUnknown *pixel) noexcept;
}
