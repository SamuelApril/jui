#include "Window.h"
#include "controls/ListAccessibility.h"
#include "layout/Layout.h"
#include <imm.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

using jui::none;

JgeStatus jui_win32_tooltip_card_set(void *, JuiTooltip **, const char *, JgeRect, int32_t, int32_t);

namespace {
jui::Index scrollAt(const jui::Tree &view, float x, float y) noexcept {
    for (size_t i = view.nodes.size(); i > 1; --i) {
        const auto &node = view.nodes[i - 1];
        if (jui::isViewport(node.kind) && node.contentHeight > node.box.height && jui::contains(node.clip, x, y))
            return jui::Index(i - 1);
    }
    return none;
}

}

// The innermost item under the pointer that declares jui_tooltip owns the
// native tip. Descendants follow their group in the tree, so search backwards.
void JuiWindow::hoverTip(float x, float y, int32_t pixelX, int32_t pixelY) noexcept {
    auto target = none;
    auto row = none, column = none;
    jui::Rect clip{};
    std::string_view hint;
    for (size_t i = view.nodes.size(); i > 1; --i) {
        const auto &node = view.nodes[i - 1];
        if (!jui::contains(node.clip, x, y)) continue;
        if (node.kind == jui::Kind::table) {
            const auto body = jui::listBody(view, node);
            if (jui::contains(body, x, y)) {
                const auto cellRow = jui::listRowAt(view, node, y);
                const auto cellColumn = jui::tableColumnAt(view, node, x);
                JuiTableCell cell{};
                if (jui::tableCell(view, node, cellRow, cellColumn, cell) && (cell.flags & JUI_TABLE_ELLIPSIS)) {
                    const auto bounds = jui::tableColumnBox(view, node, cellColumn);
                    const auto height = jui::listModel(view, node).row_height;
                    clip = jui::intersection(jui::intersection(body, node.clip),
                        {bounds.x, body.y + float(cellRow) * height - node.scroll, bounds.width, height});
                    target = jui::Index(i - 1);
                    row = cellRow;
                    column = cellColumn;
                    hint = {cell.text, cell.bytes};
                    break;
                }
            }
        }
        if (node.kind == jui::Kind::tree) {
            const auto body = jui::listBody(view, node);
            const auto item = jui::listRowAt(view, node, y);
            JuiTreeRow value{};
            if (jui::contains(body, x, y) && jui::treeRow(view, node, item, value) && value.tooltip_bytes) {
                const auto extent = jui::listModel(view, node).row_height;
                clip = jui::intersection(jui::intersection(body, node.clip),
                    {body.x, body.y + float(item) * extent - node.scroll, body.width, extent});
                hint = {value.tooltip, value.tooltip_bytes};
                target = jui::Index(i - 1);
                row = item;
                break;
            }
        }
        if (node.kind == jui::Kind::list) {
            const auto body = jui::listBody(view, node);
            const auto item = jui::listRowAt(view, node, y);
            JuiListRow value{};
            if (jui::contains(body, x, y) && jui::listRow(view, node, item, value) && value.tooltip_bytes) {
                const auto height = jui::listModel(view, node).row_height;
                clip = jui::intersection(jui::intersection(body, node.clip),
                    {body.x, body.y + float(item) * height - node.scroll, body.width, height});
                hint = {value.tooltip, value.tooltip_bytes};
                target = jui::Index(i - 1);
                row = item;
                break;
            }
        }
        if (node.tipLength) {
            target = jui::Index(i - 1);
            clip = node.clip;
            hint = view.tooltip(node);
            break;
        }
    }
    if (target == tipNode && row == tipRow && column == tipColumn) return;
    hideTip();
    if (target == none) return;
    const auto left = std::max(0.f, std::floor(clip.x * scale)), top = std::max(0.f, std::floor(clip.y * scale));
    const JgeRect region{uint32_t(left), uint32_t(top),
        uint32_t(std::max(1.f, std::ceil((clip.x + clip.width) * scale) - left)),
        uint32_t(std::max(1.f, std::ceil((clip.y + clip.height) * scale) - top))};
    try {
        const std::string text(hint); // Both tooltip sources supply counted text.
        const auto set = view.nodes[target].tipCard && row == none
            ? jui_win32_tooltip_card_set : jui_win32_tooltip_set;
        if (set(handle, &tooltip, text.c_str(), region, pixelX, pixelY) == JGE_OK) {
            tipNode = target;
            tipRow = row;
            tipColumn = column;
        }
    } catch (...) {}
}
void JuiWindow::hideTip() noexcept {
    tipNode = none;
    tipRow = tipColumn = none;
    jui_tooltip_hide(tooltip);
}

bool JuiWindow::scroll(jui::Index index, float offset) noexcept {
    if (index >= view.nodes.size())
        return false;
    auto &node = view.nodes[index];
    offset = std::clamp(offset, 0.f, std::max(0.f, node.contentHeight - node.box.height));
    if (node.scroll == offset)
        return false;
    if (tipRow != none) hideTip();
    node.scroll = offset;
    if (node.scrollPosition)
        *node.scrollPosition = offset;
    jui::clipTree(view, {float(width) / scale, float(height) / scale});
    redraw();
    return true;
}

void JuiWindow::revealFocus() noexcept {
    if (focused >= view.nodes.size())
        return;
    for (auto i = view.nodes[focused].parent; i < view.nodes.size(); i = view.nodes[i].parent) {
        const auto &viewport = view.nodes[i];
        if (viewport.kind != jui::Kind::scroll)
            continue;
        const auto &node = view.nodes[focused];
        const float offset = node.paintY - viewport.paintY;
        if (offset < 0)
            scroll(i, viewport.scroll + offset);
        else if (offset + node.box.height > viewport.box.height)
            scroll(i, viewport.scroll + offset + node.box.height - viewport.box.height);
    }
}

void JuiWindow::focusChanged() noexcept {
    if (inputFocus != focused) {
        inputFocus = focused;
        inputState.pending_surrogate = 0;
        if (inputState.composing) {
            inputState.composing = false;
            if (const auto context = ImmGetContext(handle)) {
                // Cancel preedit before a different logical field can receive it.
                ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
                ImmReleaseContext(handle, context);
            }
        }
    }
    revealFocus();
    if (editNode() || editing)
        redraw();
    interaction();
    auto accessible = focused;
    if (focused < view.nodes.size()) {
        const auto &node = view.nodes[focused];
        if (node.kind == jui::Kind::tabs && node.value < node.optionCount)
            accessible = jui::Index(jui::listChildId(*this, focused, node.value));
    }
    accessibilityEvent(EVENT_OBJECT_FOCUS, accessible);
    if (parent && keyboardFocus && focused < view.nodes.size()) {
        const auto &box = view.nodes[focused].box;
        NMHDR notification{handle, UINT_PTR((box.y + box.height / 2) * scale), JUI_WIN32_FOCUS_MOVED};
        SendMessageW(parent, WM_NOTIFY, notification.idFrom, reinterpret_cast<LPARAM>(&notification));
    }
}

void JuiWindow::focus(bool backwards) noexcept {
    if (handle) {
        focusByKeyboard = true;
        focused = nextControl(view, none, backwards);
        if (GetFocus() == handle)
            focusChanged();
        else
            SetFocus(handle);
    }
}

void JuiWindow::tab(bool backwards) noexcept {
    if (view.nodes.empty())
        return;
    auto step = backwards ? -1 : 1;
    const auto end = backwards ? -1 : int(view.nodes.size());
    int index = focused == none ? (backwards ? int(view.nodes.size()) - 1 : 0) : int(focused) + step;
    while (index != end && !view.nodes[index].interactive())
        index += step;
    if (index == end && traverse && traverse(traverseState, !backwards)) return;
    if (index == end && parent) {
        NMHDR notification{handle, UINT_PTR(backwards), JUI_WIN32_TAB_OUT};
        if (SendMessageW(parent, WM_NOTIFY, notification.idFrom, reinterpret_cast<LPARAM>(&notification)))
            return;
    }
    focused = index == end ? nextControl(view, none, backwards) : jui::Index(index);
    focusChanged();
}

bool JuiWindow::input(UINT message, WPARAM word, LPARAM param, LRESULT &result) noexcept {
    if (message == WM_GETDLGCODE) {
        result = DLGC_WANTTAB | DLGC_WANTARROWS | DLGC_WANTCHARS;
        return true;
    }
    const bool textClient = keyboardFocus && (choiceOwner || editNode() ||
        (focused < view.nodes.size() && (view.nodes[focused].kind == jui::Kind::choice ||
         (view.nodes[focused].kind == jui::Kind::tree && view.treeReaders[view.nodes[focused].capacity].type))));
    inputState.text_mode = textClient ? JUI_INPUT_SYSTEM_IME : JUI_INPUT_TEXT_OFF;
    const auto sink = [](void *context, const JuiInputEvent *event) {
        return static_cast<JuiWindow *>(context)->routeInput(*event);
    };
    intptr_t delivered = 0;
    const bool handled = jui_win32_input_message(&inputState, handle, message, word, param, sink, this, &delivered);
    result = LRESULT(delivered);
    // Action keys are handled by their down/up messages.
    return handled || message == WM_CHAR;
}

bool JuiWindow::routeInput(const JuiInputEvent &event) noexcept {
    const auto kind = event.kind;
    const bool pointer = kind >= JUI_INPUT_POINTER_MOVE && kind <= JUI_INPUT_WHEEL;
    if (pointer && event.data.pointer.id)
        return false; // Let Windows promote the primary touch/pen to mouse for these controls.
    if (!jui::enabledWindow(handle) && (kind <= JUI_INPUT_COMPOSITION_END || pointer))
        return true;
    // Track modality before dispatching to specialized controls: a choice or
    // a tree can consume the same pointer or keyboard event.
    if ((kind == JUI_INPUT_POINTER_DOWN || kind == JUI_INPUT_POINTER_DOUBLE_CLICK) && focusByKeyboard) {
        focusByKeyboard = false;
        interaction();
    } else if (kind == JUI_INPUT_KEY_DOWN && !focusByKeyboard && event.data.key.key != VK_SHIFT &&
               event.data.key.key != VK_CONTROL && event.data.key.key != VK_MENU) {
        focusByKeyboard = true;
        interaction();
    }
    if (scrubInput(event) || dividerInput(event) || tableInput(event) || treeInput(event) || listHorizontal(event) || listInput(event) || tabsInput(event) ||
        choiceInput(event) || editInput(event))
        return true;
    switch (kind) {
    case JUI_INPUT_FOCUS_IN:
        keyboardFocus = true;
        focusChanged();
        return true;
    case JUI_INPUT_FOCUS_OUT:
        keyboardFocus = false;
        keyDown = none;
        actionKey = 0;
        if (GetCapture() == handle)
            ReleaseCapture();
        if (editing)
            redraw();
        interaction();
        return true;
    case JUI_INPUT_POINTER_MOVE: {
        if (movingDialog) { moveDialog(); return true; }
        const auto x = float(event.data.pointer.x) / scale, y = float(event.data.pointer.y) / scale;
        if (draggingScroll < view.nodes.size()) {
            const auto &node = view.nodes[draggingScroll];
            const auto range = node.box.height - jui::scrollGrip(node);
            if (range > 0)
                scroll(draggingScroll, dragScroll + (y - dragY) * (node.contentHeight - node.box.height) / range);
            return true;
        }
        if (mouseDown == focused && editNode()) {
            editClick(x, y, true);
            return true;
        }
        hoverTip(x, y, event.data.pointer.x, event.data.pointer.y);
        const auto target = hitControl(view, x, y);
        hoverTree(target, x, y);
        if (target != hovered) {
            hovered = target;
            interaction();
        }
        return true;
    }
    case JUI_INPUT_POINTER_LEAVE:
        hoverTree(none, 0, 0);
        hideTip();
        hovered = none;
        interaction();
        return true;
    case JUI_INPUT_WHEEL: {
        if (!event.data.pointer.wheel_y) return false;
        if (editScroll(float(event.data.pointer.x) / scale, float(event.data.pointer.y) / scale,
                       float(event.data.pointer.wheel_y)))
            return true;
        const auto target = scrollAt(view, float(event.data.pointer.x) / scale, float(event.data.pointer.y) / scale);
        if (target != none) {
            UINT lines = 3;
            SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
            const float step = lines == WHEEL_PAGESCROLL ? view.nodes[target].box.height : float(lines) * 20;
            scroll(target, view.nodes[target].scroll - step * event.data.pointer.wheel_y);
            return true;
        }
        return false;
    }
    case JUI_INPUT_POINTER_DOWN: case JUI_INPUT_POINTER_DOUBLE_CLICK: {
        if (event.data.pointer.button != JUI_BUTTON_LEFT) return false;
        const auto x = float(event.data.pointer.x) / scale, y = float(event.data.pointer.y) / scale;
        const auto viewport = scrollAt(view, x, y);
        if (viewport != none && x >= view.nodes[viewport].box.x + view.nodes[viewport].box.width - jui::scrollGutter) {
            auto &node = view.nodes[viewport];
            const auto length = jui::scrollGrip(node);
            const auto range = node.box.height - length;
            const auto limit = node.contentHeight - node.box.height;
            const auto top = node.paintY + range * node.scroll / limit;
            if (y < top || y >= top + length)
                scroll(viewport, node.scroll + (y < top ? -node.box.height : node.box.height));
            draggingScroll = viewport;
            dragY = y;
            dragScroll = node.scroll;
            SetCapture(handle);
            return true;
        }
        const auto target = hitControl(view, x, y);
        // Empty glass moves a liquid dialog, the way a title bar would.
        if (target == none && liquid && kind == JUI_INPUT_POINTER_DOWN) {
            beginDialogMove();
            return true;
        }
        const bool alreadyFocused = keyboardFocus;
        if (target != none) {
            hovered = mouseDown = focused = target;
            tableDoubleClick = kind == JUI_INPUT_POINTER_DOUBLE_CLICK;
            pressedTab = tabPart(target, x, y);
            tabPressX = x;
            SetCapture(handle);
        }
        SetFocus(handle);
        if (alreadyFocused && target != none)
            focusChanged();
        if (target != none && editNode())
            editClick(x, y, (event.modifiers & JUI_MOD_SHIFT) != 0);
        interaction();
        return true;
    }
    case JUI_INPUT_POINTER_UP: {
        if (event.data.pointer.button != JUI_BUTTON_LEFT) return false;
        if (movingDialog) { endDialogMove(); return true; }
        const auto pressed = mouseDown;
        const bool activate = std::exchange(tableDoubleClick, false);
        const auto tab = std::exchange(pressedTab, none);
        draggingScroll = none;
        mouseDown = none;
        hovered = hitControl(view, float(event.data.pointer.x) / scale, float(event.data.pointer.y) / scale);
        if (GetCapture() == handle)
            ReleaseCapture();
        interaction();
        if (pressed == hovered) {
            if (pressed < view.nodes.size() && jui::isList(view.nodes[pressed].kind))
                listPointer(pressed, float(event.data.pointer.x) / scale, float(event.data.pointer.y) / scale, activate);
            else if (pressed < view.nodes.size() && view.nodes[pressed].kind == jui::Kind::tabs) {
                const float x = float(event.data.pointer.x) / scale;
                const float y = float(event.data.pointer.y) / scale;
                if (tab != none && !moveTab(pressed, tab, x, y) && tab == tabPart(pressed, x, y))
                    activateTabPart(pressed, tab);
            } else action(pressed);
        }
        return true;
    }
    case JUI_INPUT_CANCEL:
        if (event.data.pointer.id) return false;
        horizontalDrag = draggingScroll = mouseDown = keyDown = dividerDrag = none;
        pressedTab = none;
        actionKey = 0;
        if (GetCapture() == handle)
            ReleaseCapture();
        else interaction();
        return true;
    case JUI_INPUT_CAPTURE_LOST:
        if (event.data.pointer.id) return false;
        if (movingDialog) endDialogMove();
        draggingScroll = none;
        mouseDown = none;
        pressedTab = none;
        interaction();
        return true;
    case JUI_INPUT_KEY_DOWN: {
        if (event.data.key.flags & JUI_KEY_SYSTEM) return false;
        const auto word = event.data.key.key;
        if (word == VK_TAB) {
            tab((event.modifiers & JUI_MOD_SHIFT) != 0);
            return true;
        }
        if (word == VK_PRIOR || word == VK_NEXT) {
            for (auto index = focused; index < view.nodes.size(); index = view.nodes[index].parent) {
                const auto &node = view.nodes[index];
                if (node.kind == jui::Kind::scroll) {
                    scroll(index, node.scroll + (word == VK_PRIOR ? -node.box.height : node.box.height));
                    return true;
                }
            }
            // Workspace decisions leave focus in the footer even while the
            // user pages through the decision text above it.
            if (overlayScrim) {
                for (jui::Index index = 0; index < view.nodes.size(); ++index) {
                    const auto &node = view.nodes[index];
                    if (node.kind == jui::Kind::scroll && node.contentHeight > node.box.height) {
                        scroll(index, node.scroll + (word == VK_PRIOR ? -node.box.height : node.box.height));
                        return true;
                    }
                }
            }
        }
        if (word == VK_RETURN || word == VK_SPACE) {
            // Store the button on the initial press. Repeat messages must not
            // run handlers, and moving focus cancels activation on release.
            if (!(event.data.key.flags & JUI_KEY_REPEAT) && !actionKey) {
                if (focused == none)
                    focused = nextControl(view, none, false);
                keyDown = focused;
                actionKey = word;
                interaction();
            }
            return true;
        }
        if (word == VK_ESCAPE && !parent) {
            PostMessageW(handle, WM_CLOSE, 0, 0);
            return true;
        }
        return false;
    }
    case JUI_INPUT_KEY_UP: {
        if (event.data.key.flags & JUI_KEY_SYSTEM) return false;
        const auto word = event.data.key.key;
        if (word != VK_RETURN && word != VK_SPACE)
            return false;
        if (word == actionKey) {
            const auto pressed = keyDown;
            keyDown = none;
            actionKey = 0;
            interaction();
            if (pressed == focused)
                action(pressed);
        }
        return true;
    }
    default:
        return false;
    }
}
