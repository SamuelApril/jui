#include "Composition.h"
#include "Backend.h"
#include <dwmapi.h>
#include <algorithm>
#include <climits>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace jge::d3d11::composition {
using Microsoft::WRL::ComPtr;

// One visual per HWND on the path from a presenting window to its top-level
// window. `visual` carries the window's offset and clip; `content` holds the
// window's own pixels beneath the visuals of its child windows; `overlay`
// (optional, supplied by a host) sits above them.
struct Node {
    HWND window = nullptr;
    Node *parent = nullptr;
    ComPtr<IDCompositionVisual2> visual, content;
    ComPtr<IDCompositionVisual> overlay;
    // Top-level windows: a solid fill beneath everything, scaled to cover the
    // window, so area the window gains before its content presents (a
    // resize, a newly shown pane) shows the theme colour instead of nothing.
    ComPtr<IDCompositionVisual2> backdrop;
    ComPtr<IDCompositionTarget> target; // Top-level windows only.
    std::vector<Node *> children;       // Nodes of child windows.
    std::vector<Node *> shown;          // Child visuals in the tree, bottom to top.
    int users = 0;                      // Surfaces, hosted content and overlays.
    bool hosted = false;                // Content set through the interop API.
    // Content currently shown. Several surfaces may target one window (one
    // per workspace view); whichever presented last owns the pixels.
    IUnknown *current = nullptr;
    // Geometry last written to the visual.
    LONG x = LONG_MIN, y = LONG_MIN, width = -1, height = -1;
};

namespace {
struct Registry {
    ComPtr<IDCompositionDesktopDevice> device;
    bool unavailable = false;
    std::unordered_map<HWND, std::unique_ptr<Node>> nodes;
    int depth = 0;
    HWINEVENTHOOK hook = nullptr;
    bool committing = false;

    ~Registry() {
        if (hook) UnhookWinEvent(hook);
    }
};
thread_local Registry registry;

bool isChild(HWND window) noexcept {
    return (GetWindowLongPtrW(window, GWL_STYLE) & WS_CHILD) != 0;
}

bool shownStyle(HWND window) noexcept {
    return (GetWindowLongPtrW(window, GWL_STYLE) & WS_VISIBLE) != 0;
}

// Keep a host's overlay above every child visual.
void raiseOverlay(Node &node) noexcept {
    if (!node.overlay) return;
    node.visual->RemoveVisual(node.overlay.Get());
    // With no reference sibling, FALSE places the visual above all siblings.
    node.visual->AddVisual(node.overlay.Get(), FALSE, nullptr);
}

// Copy one window's geometry, visible children and their z-order into its
// visual, then recurse into the visible children.
void refresh(Node &node) noexcept {
    RECT client{};
    GetClientRect(node.window, &client);
    if (node.parent) {
        POINT origin{0, 0};
        MapWindowPoints(node.window, node.parent->window, &origin, 1);
        if (origin.x != node.x) node.visual->SetOffsetX(float(node.x = origin.x));
        if (origin.y != node.y) node.visual->SetOffsetY(float(node.y = origin.y));
    }
    if (client.right != node.width || client.bottom != node.height) {
        node.width = client.right;
        node.height = client.bottom;
        // A child's pixels and children stay inside its client area. A
        // top-level visual is not clipped: DWM bounds it by the window, and
        // its backdrop must reach area the window gained before this commit.
        if (node.parent) node.visual->SetClip(D2D_RECT_F{0, 0, float(node.width), float(node.height)});
    }
    // Windows lists children top to bottom; visuals are added bottom to top.
    std::vector<Node *> wanted;
    for (auto child = GetWindow(node.window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        const auto found = registry.nodes.find(child);
        if (found != registry.nodes.end() && shownStyle(child)) wanted.push_back(found->second.get());
    }
    if (!std::equal(wanted.rbegin(), wanted.rend(), node.shown.begin(), node.shown.end())) {
        for (auto *child : node.shown) node.visual->RemoveVisual(child->visual.Get());
        node.shown.assign(wanted.rbegin(), wanted.rend());
        IDCompositionVisual *below = node.content.Get();
        for (auto *child : node.shown) {
            node.visual->AddVisual(child->visual.Get(), TRUE, below);
            below = child->visual.Get();
        }
        raiseOverlay(node);
    }
    for (auto *child : node.shown) refresh(*child);
}

void reconcile() noexcept;

void commit() noexcept {
    auto &r = registry;
    if (!r.device || r.committing) return;
    r.committing = true;
    reconcile();
    for (auto &entry : r.nodes)
        if (!entry.second->parent && IsWindow(entry.first) && !IsIconic(entry.first)) refresh(*entry.second);
    r.device->Commit();
    r.committing = false;
}

// Window moves, resizes, show/hide and z-order changes made outside a
// deferral (for example by code that positions a child window directly)
// re-commit the tree so visuals follow their windows.
void CALLBACK windowEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
    if (object != OBJID_WINDOW || child != CHILDID_SELF || !window) return;
    if (event != EVENT_OBJECT_SHOW && event != EVENT_OBJECT_HIDE && event != EVENT_OBJECT_REORDER &&
        event != EVENT_OBJECT_LOCATIONCHANGE && event != EVENT_OBJECT_PARENTCHANGE)
        return;
    if (registry.nodes.count(window)) changed();
}

Node *ensure(HWND window) noexcept {
    auto &r = registry;
    if (const auto found = r.nodes.find(window); found != r.nodes.end()) return found->second.get();
    auto *dc = device();
    if (!dc || !IsWindow(window) || GetWindowThreadProcessId(window, nullptr) != GetCurrentThreadId())
        return nullptr;
    Node *parent = nullptr;
    if (isChild(window)) {
        parent = ensure(GetAncestor(window, GA_PARENT));
        if (!parent) return nullptr;
    }
    auto node = std::make_unique<Node>();
    node->window = window;
    node->parent = parent;
    if (FAILED(dc->CreateVisual(&node->visual)) || FAILED(dc->CreateVisual(&node->content)) ||
        FAILED(node->visual->AddVisual(node->content.Get(), FALSE, nullptr)))
        return nullptr;
    // The tree composes above the window's child HWNDs. Content that renders
    // on its own (a composition swap chain or an overlay) joins the tree
    // through the interop API instead of presenting to a child HWND. A target
    // below child windows showed nothing in Juicer's composition-only shell.
    if (!parent && (FAILED(dc->CreateTargetForHwnd(window, TRUE, &node->target)) ||
                    FAILED(node->target->SetRoot(node->visual.Get()))))
        return nullptr;
    if (!r.hook) {
        r.hook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_PARENTCHANGE, nullptr, windowEvent,
                                 GetCurrentProcessId(), GetCurrentThreadId(), WINEVENT_OUTOFCONTEXT);
    }
    auto *result = node.get();
    if (parent) parent->children.push_back(result);
    r.nodes.emplace(window, std::move(node));
    return result;
}

// Take a node out of its parent's tree (or off its own target as a root).
void unlink(Node &node) noexcept {
    if (auto *parent = node.parent) {
        auto &children = parent->children;
        children.erase(std::find(children.begin(), children.end(), &node));
        auto &shown = parent->shown;
        if (const auto it = std::find(shown.begin(), shown.end(), &node); it != shown.end()) {
            parent->visual->RemoveVisual(node.visual.Get());
            shown.erase(it);
        }
    } else if (node.target) {
        node.target->SetRoot(nullptr);
        node.target.Reset();
    }
    node.parent = nullptr;
}

// Remove nodes that nothing presents through and no child window uses.
void prune(Node *node) noexcept {
    while (node && !node->users && node->children.empty()) {
        auto *parent = node->parent;
        unlink(*node);
        registry.nodes.erase(node->window);
        node = parent;
    }
}

// Windows are often created under one parent and moved with SetParent (a
// parked view mounted into its pane, a tab dragged out to a frame). The tree
// follows: a node whose window has a different parent now, or became top
// level or a child, moves under the right node before the next Commit.
void reconcile() noexcept {
    auto &r = registry;
    std::vector<Node *> moved;
    std::vector<HWND> previous;
    for (auto &entry : r.nodes) {
        auto &node = *entry.second;
        if (!IsWindow(node.window)) {
            // A destroyed top-level window's backdrop holds its node; drop it.
            if (node.backdrop) moved.push_back(&node);
            continue;
        }
        const HWND actual = isChild(node.window) ? GetAncestor(node.window, GA_PARENT) : nullptr;
        if (actual != (node.parent ? node.parent->window : nullptr)) moved.push_back(&node);
    }
    auto *dc = r.device.Get();
    for (auto *node : moved) {
        if (!IsWindow(node->window)) {
            node->visual->RemoveVisual(node->backdrop.Get());
            node->backdrop.Reset();
            --node->users;
            previous.push_back(node->window);
            continue;
        }
        if (node->parent) previous.push_back(node->parent->window);
        unlink(*node);
        node->x = node->y = LONG_MIN;
        if (isChild(node->window)) {
            // ensure() inserts into the map; nodes are heap-owned, so the
            // pointers collected above stay valid.
            auto *parent = ensure(GetAncestor(node->window, GA_PARENT));
            if (parent) {
                node->parent = parent;
                parent->children.push_back(node);
            }
        } else if (dc && SUCCEEDED(dc->CreateTargetForHwnd(node->window, TRUE, &node->target))) {
            node->target->SetRoot(node->visual.Get());
        }
    }
    // Former parents left with nothing to show go only after every move.
    for (auto window : previous)
        if (const auto found = r.nodes.find(window); found != r.nodes.end()) prune(found->second.get());
}

Node *find(HWND window) noexcept {
    const auto found = registry.nodes.find(window);
    return found == registry.nodes.end() ? nullptr : found->second.get();
}
} // namespace

IDCompositionDesktopDevice *device() noexcept {
    auto &r = registry;
    if (!r.device && !r.unavailable) {
        // No rendering device: surfaces come from per-D3D-device surface
        // factories, so every JGE device (and hosted content) shares one tree.
        if (FAILED(DCompositionCreateDevice3(nullptr, IID_PPV_ARGS(&r.device)))) {
            r.device.Reset();
            r.unavailable = true;
        }
    }
    return r.device.Get();
}

Node *attach(HWND window) noexcept {
    auto *node = ensure(window);
    if (node) ++node->users;
    return node;
}

void setContent(Node *node, IUnknown *content) noexcept {
    if (!node || node->current == content) return;
    node->content->SetContent(content);
    node->current = content;
}

void releaseContent(Node *node, IUnknown *content) noexcept {
    // A surface leaving clears the window only if it still shows its pixels.
    if (node && content && node->current == content) setContent(node, nullptr);
}

void detach(Node *node) noexcept {
    if (!node) return;
    --node->users;
    prune(node);
    changed();
}

void changed() noexcept {
    if (!registry.depth) commit();
}

void defer() noexcept {
    ++registry.depth;
}

void flush() noexcept {
    if (registry.depth && --registry.depth == 0) commit();
}

bool deferred() noexcept {
    return registry.depth != 0;
}

// Interop entry points (see jge_win32_composition_* in jui.h).
JgeStatus host(HWND window, IUnknown *content) noexcept {
    auto *node = find(window);
    if (!content) {
        if (node && node->hosted) {
            node->hosted = false;
            setContent(node, nullptr);
            detach(node);
        }
        return JGE_OK;
    }
    if (!node || !node->hosted) {
        if (!(node = attach(window))) return JGE_PLATFORM_ERROR;
        node->hosted = true;
    }
    setContent(node, content);
    changed();
    return JGE_OK;
}

JgeStatus backdrop(HWND window, IUnknown *pixel) noexcept {
    const auto root = GetAncestor(window, GA_ROOT);
    auto *node = root ? find(root) : nullptr;
    if (!node || !node->backdrop) {
        // The backdrop counts as one user of the root node until the window
        // is destroyed (reconcile releases it).
        if (!root || !(node = attach(root))) return JGE_PLATFORM_ERROR;
        auto *dc = device();
        if (!dc || FAILED(dc->CreateVisual(&node->backdrop))) {
            detach(node);
            return JGE_PLATFORM_ERROR;
        }
        // A 1x1 pixel scaled past any monitor; the window bounds it.
        node->backdrop->SetTransform(D2D_MATRIX_3X2_F{65536.f, 0, 0, 65536.f, 0, 0});
        node->visual->AddVisual(node->backdrop.Get(), FALSE, node->content.Get());
    }
    node->backdrop->SetContent(pixel);
    changed();
    return JGE_OK;
}

JgeStatus overlay(HWND window, IDCompositionVisual *visual) noexcept {
    auto *node = find(window);
    if (node && node->overlay) {
        node->visual->RemoveVisual(node->overlay.Get());
        node->overlay.Reset();
        if (!visual) {
            detach(node);
            return JGE_OK;
        }
    } else if (!visual) {
        return JGE_OK;
    } else if (!(node = attach(window))) {
        return JGE_PLATFORM_ERROR;
    }
    node->overlay = visual;
    raiseOverlay(*node);
    changed();
    return JGE_OK;
}

namespace {
// The compositor clock: one thread waits for the next DWM frame only while
// some surface waits for frame capacity, then signals those surfaces.
struct Clock {
    std::mutex lock;
    std::condition_variable wake;
    std::vector<HANDLE> events;
    bool started = false;
};
Clock &clock() noexcept {
    static auto *instance = new Clock; // Lives for the process, like its thread.
    return *instance;
}
DWORD WINAPI runClock(void *) {
    auto &c = clock();
    for (;;) {
        {
            std::unique_lock<std::mutex> guard(c.lock);
            c.wake.wait(guard, [&] { return !c.events.empty(); });
        }
        if (FAILED(DwmFlush())) Sleep(8); // Without composition, pace at ~120 Hz.
        std::vector<HANDLE> batch;
        {
            std::lock_guard<std::mutex> guard(c.lock);
            batch.swap(c.events);
        }
        for (auto event : batch) {
            SetEvent(event);
            CloseHandle(event);
        }
    }
}
} // namespace

void signalAfterComposition(HANDLE event) noexcept {
    HANDLE copy = nullptr;
    // The clock owns a duplicate, so a surface may close its handle at any time.
    if (!DuplicateHandle(GetCurrentProcess(), event, GetCurrentProcess(), &copy, EVENT_MODIFY_STATE, FALSE, 0)) {
        SetEvent(event);
        return;
    }
    auto &c = clock();
    std::lock_guard<std::mutex> guard(c.lock);
    c.events.push_back(copy);
    if (!c.started) {
        if (auto thread = CreateThread(nullptr, 0, runClock, nullptr, 0, nullptr)) {
            CloseHandle(thread);
            c.started = true;
        } else {
            c.events.pop_back();
            SetEvent(copy);
            CloseHandle(copy);
            return;
        }
    }
    c.wake.notify_one();
}
} // namespace jge::d3d11::composition

// Public interop (jui.h): hosted content and overlays join the thread's tree.
void *jge_win32_composition_device(void) {
    return jge::d3d11::composition::device();
}

JgeStatus jge_win32_composition_content(void *hwnd, void *content) {
    return jge::d3d11::composition::host(static_cast<HWND>(hwnd), static_cast<IUnknown *>(content));
}

JgeStatus jge_win32_composition_overlay(void *hwnd, void *visual) {
    return jge::d3d11::composition::overlay(static_cast<HWND>(hwnd), static_cast<IDCompositionVisual *>(visual));
}

void jge_win32_composition_commit(void) {
    jge::d3d11::composition::changed();
}
