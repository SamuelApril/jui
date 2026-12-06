#include "host/Window.h"
#include "ListAccessibility.h"
#include "layout/Layout.h"
#include "layout/core/TreeRows.h"
#include <jui_tree_edit.h>
#include <algorithm>
#include <cmath>
#include <utility>

void JuiWindow::revealRow(jui::Index index, uint32_t row) noexcept {
    if (index >= view.nodes.size()) return;
    const auto &node = view.nodes[index];
    const auto rowHeight = jui::listModel(view,node).row_height;
    const float top = float(row)*rowHeight;
    if (top < node.scroll) scroll(index, top);
    else {
        const auto body = jui::listBody(view, node).height;
        if (top + rowHeight > node.scroll + body) scroll(index, top + rowHeight - body);
    }
}
void JuiWindow::listAction(jui::Index index, uint32_t row, uint32_t action) noexcept {
    if (inCallback || !jui::enabledWindow(handle) || index >= view.nodes.size()) return;
    const auto node = view.nodes[index];
    if (!jui::isList(node.kind) || !node.interactive()) return;
    const auto model = jui::listModel(view,node);
    if (row >= model.count && action != JUI_LIST_COPY) return;
    JuiListRow data{};
    if (node.kind == jui::Kind::list && action != JUI_LIST_COPY && !jui::listRow(view,node,row,data)) return;
    if (node.kind == jui::Kind::tree) {
        JuiTreeRow branch{};
        if (!jui::treeRow(view, node, row, branch)) return;
        const bool expandable = branch.flags & JUI_TREE_BRANCH;
        if (action == JUI_TREE_ACTIVATE && expandable)
            action = branch.flags & JUI_TREE_EXPANDED ? JUI_TREE_COLLAPSE : JUI_TREE_EXPAND;
        if ((action == JUI_TREE_EXPAND || action == JUI_TREE_COLLAPSE) && !expandable) return;
        if (branch.flags & JUI_TREE_DISABLED) action = JUI_TREE_SELECT;
    }
    if (data.flags & JUI_ROW_SEPARATOR) return;
    if (action == JUI_LIST_ACTIVATE && (data.flags & JUI_ROW_CHECKABLE)) action = JUI_LIST_TOGGLE;
    if ((action == JUI_LIST_ACTIVATE || action == JUI_LIST_TOGGLE) && (data.flags & JUI_ROW_DISABLED)) action = JUI_LIST_SELECT;
    if (row < model.count) {*node.choice=row;view.nodes[index].value=row;revealRow(index,row);}
    focused=index;
    listCallback(model,row,action,node.tag);
    if (handle) {
        bool painted=false;
        if(refresh(&painted)!=JUI_OK || !painted) redraw();
        if(index<view.nodes.size() && jui::isList(view.nodes[index].kind) && view.nodes[index].value<view.nodes[index].optionCount) {
            const auto child=jui::Index(jui::listChildId(*this,index,view.nodes[index].value));
            accessibilityEvent(EVENT_OBJECT_SELECTION,child);
            if(keyboardFocus) accessibilityEvent(EVENT_OBJECT_FOCUS,child);
            if (action == JUI_TREE_EXPAND || action == JUI_TREE_COLLAPSE)
                accessibilityEvent(EVENT_OBJECT_STATECHANGE, child);
        }
    }
}
void JuiWindow::listPointer(jui::Index index, float x, float y, bool activate) noexcept {
    if (index >= view.nodes.size()) return;
    const auto &node = view.nodes[index];
    const auto row = jui::listRowAt(view, node, y);
    if (row == jui::none) return;
    if (node.kind == jui::Kind::tree) {
        JuiTreeRow value{};
        if (!jui::treeRow(view, node, row, value)) return;
        const auto disclosure = jui::treeDisclosureX(jui::listBody(view, node), value.depth);
        if (value.command.bytes && x >= jui::listBody(view, node).x + jui::listBody(view, node).width - 24.f) {
            if (!activate) listAction(index, row, JUI_TREE_COMMAND);
            return;
        }
        const bool onDisclosure = (value.flags & JUI_TREE_BRANCH) &&
            x >= disclosure && x < disclosure + jui::treeIndentStep;
        // The first release already handles a disclosure double-click.
        if (onDisclosure && activate) return;
        if (activate && (value.flags & JUI_TREE_EDITABLE)) {
            listAction(index, row, JUI_TREE_EDIT);
            return;
        }
        listAction(index, row, onDisclosure || activate ? JUI_TREE_ACTIVATE : JUI_TREE_SELECT);
        return;
    }
    listAction(index, row, node.kind == jui::Kind::list || activate ? JUI_LIST_ACTIVATE : JUI_LIST_SELECT);
}

void JuiWindow::hoverTree(jui::Index target, float x, float y) noexcept {
    bool changed = false;
    const auto update = [&](jui::Index index, bool underPointer) {
        if (index >= view.nodes.size() || view.nodes[index].kind != jui::Kind::tree) return;
        const auto &node = view.nodes[index];
        auto &rows = view.treeReaders[node.capacity];
        if (!rows.style.hover_rgba) return; // Opt-in row hover.
        const auto row = underPointer && jui::contains(jui::listBody(view, node), x, y)
            ? jui::listRowAt(view, node, y) : jui::none;
        changed = changed || rows.hovered != row;
        rows.hovered = row;
    };
    if (hovered != target) update(hovered, false);
    update(target, true);
    if (changed) redraw();
}

bool JuiWindow::listInput(const JuiInputEvent &event) noexcept {
    if (focused>=view.nodes.size() || !jui::isList(view.nodes[focused].kind) || !view.nodes[focused].interactive()) return false;
    if (event.kind == JUI_INPUT_TEXT && view.nodes[focused].kind == jui::Kind::tree) {
        const auto &node = view.nodes[focused];
        const auto type = view.treeReaders[node.capacity].type;
        const auto &text = event.data.text;
        if (!type || !text.bytes || uint8_t(text.utf8[0]) < 32) return false;
        try { type(jui::listModel(view, node).state, text.utf8, text.bytes); } catch (...) {}
        if (handle) refresh();
        return true;
    }
    if (event.kind != JUI_INPUT_KEY_DOWN || (event.data.key.flags & JUI_KEY_SYSTEM)) return false;
    const auto key = event.data.key.key;
    const bool control = (event.modifiers & JUI_MOD_CONTROL) != 0;
    const auto &node=view.nodes[focused];
    if ((key == VK_F2 || key == VK_DELETE) && !event.modifiers && node.kind == jui::Kind::tree) {
        JuiTreeRow row{};
        const auto flags = key == VK_F2 ? (JUI_TREE_EDITABLE | JUI_TREE_RENAMABLE) : JUI_TREE_REMOVABLE;
        if (jui::treeRow(view, node, node.value, row) && (row.flags & flags)) {
            listAction(focused, node.value, key == VK_F2 ? JUI_TREE_EDIT : JUI_TREE_DELETE);
            return true;
        }
    }
    if(key==VK_LEFT || key==VK_RIGHT) {
        if (node.kind == jui::Kind::tree) {
            JuiTreeRow row{};
            const auto selection = node.value;
            if (!jui::treeRow(view, node, selection, row)) return true;
            const bool branch = row.flags & JUI_TREE_BRANCH;
            const bool expanded = row.flags & JUI_TREE_EXPANDED;
            if (key == VK_LEFT) {
                if (expanded) listAction(focused, selection, JUI_TREE_COLLAPSE);
                else if (row.parent != jui::none) listAction(focused, row.parent, JUI_TREE_SELECT);
            } else if (branch) {
                if (!expanded) listAction(focused, selection, JUI_TREE_EXPAND);
                else {
                    JuiTreeRow child{};
                    if (jui::treeRow(view, node, selection + 1, child) && child.parent == selection)
                        listAction(focused, selection + 1, JUI_TREE_SELECT);
                }
            }
            return true;
        }
        const auto &model=jui::listModel(view,node);
        if(!model.horizontal_scroll) return false;
        scrollHorizontal(focused,*model.horizontal_scroll+(key==VK_LEFT?-1:1)*(control?node.box.width:40.f));return true;
    }
    if (key=='C' && control && node.kind != jui::Kind::tree) {listAction(focused,node.value,JUI_LIST_COPY);return true;}
    if (key!=VK_UP && key!=VK_DOWN && key!=VK_HOME && key!=VK_END && key!=VK_PRIOR && key!=VK_NEXT) return false;
    const auto count=node.optionCount;
    if (!count) return true;
    const int64_t current=node.value<count ? node.value : 0;
    const auto page=int64_t(std::max(1.f,std::floor(jui::listBody(view, node).height/jui::listModel(view,node).row_height)-1));
    const auto destination=key==VK_HOME ? 0 : key==VK_END ? int64_t(count)-1 : node.value==JUI_NO_SELECTION ? 0 :
        current+(key==VK_UP ? -1 : key==VK_DOWN ? 1 : key==VK_PRIOR ? -page : page);
    auto row = std::clamp(destination, int64_t(0), int64_t(count) - 1);
    if (node.kind == jui::Kind::list) {
        const auto direction = key == VK_END || key == VK_UP || key == VK_PRIOR ? -1 : 1;
        JuiListRow candidate{};
        while (row >= 0 && row < count && jui::listRow(view, node, uint32_t(row), candidate) &&
               (candidate.flags & JUI_ROW_SEPARATOR)) row += direction;
    }
    if (row >= 0 && row < count) listAction(focused, uint32_t(row), JUI_LIST_SELECT);
    return true;
}

bool JuiWindow::treeInput(const JuiInputEvent &event) noexcept {
    using namespace jui;
    const auto kind = event.kind;
    const bool cancel = kind == JUI_INPUT_CANCEL || kind == JUI_INPUT_CAPTURE_LOST ||
        (kind == JUI_INPUT_KEY_DOWN && event.data.key.key == VK_ESCAPE);
    const bool up = kind == JUI_INPUT_POINTER_UP, move = kind == JUI_INPUT_POINTER_MOVE;
    const bool down = kind == JUI_INPUT_POINTER_DOWN, context = kind == JUI_INPUT_CONTEXT_MENU;
    if (!cancel && !up && !move && !down && !context) return false;
    if ((up || down) && event.data.pointer.button != JUI_BUTTON_LEFT) return false;
    const auto x = cancel ? 0.f : float(event.data.pointer.x) / scale;
    const auto y = cancel ? 0.f : float(event.data.pointer.y) / scale;
    if (down || context) {
        const bool keyboard = context && (event.data.pointer.flags & JUI_POINTER_KEYBOARD_MENU);
        const auto index = keyboard ? focused : hitControl(view, x, y);
        if (index >= view.nodes.size()) return false;
        const auto &node = view.nodes[index];
        if (node.kind != Kind::tree || !node.interactive() || !view.treeReaders[node.capacity].reorder) return false;
        const auto body = listBody(view, node);
        if (!keyboard && !contains(body, x, y)) return false;
        const auto row = keyboard ? node.value : listRowAt(view, node, y);
        JuiTreeRow data{};
        if (!treeRow(view, node, row, data)) return false;
        if (context) { listAction(index, row, JUI_TREE_CONTEXT); return true; }
        if ((data.flags & JUI_TREE_BRANCH) && x < treeDisclosureX(body, data.depth) + treeIndentStep) return false;
        treePress = {index, row, listModel(view, node).revision, x, y, false};
        // The normal control path acquires capture and handles a simple click.
        return false;
    }
    if (treePress.node >= view.nodes.size()) { treePress = {}; return false; }
    auto &node = view.nodes[treePress.node];
    if (node.kind != Kind::tree || treePress.revision != listModel(view, node).revision) {
        treePress = {};
        return false;
    }
    auto &drop = view.treeReaders[node.capacity];
    const auto model = listModel(view, node);
    if (!treePress.dragging && !cancel && std::max(std::abs(x - treePress.x), std::abs(y - treePress.y)) >= 5.f)
        treePress.dragging = true;
    if (!treePress.dragging) {
        if (up || cancel) treePress = {};
        return false;
    }
    const auto body = listBody(view, node);
    auto target = !cancel && contains(body, x, y) ? listRowAt(view, node, y) : none;
    uint32_t slot = 0;
    if (target != none && drop.reorder) {
        const auto fraction = (y - body.y + node.scroll) / model.row_height - float(target);
        slot = fraction < .27f ? JUI_TREE_BEFORE : fraction > .73f ? JUI_TREE_AFTER : JUI_TREE_INSIDE;
        try {
            if (!drop.reorder(model.state, treePress.row, target, slot, false)) {
                slot = fraction < .5f ? JUI_TREE_BEFORE : JUI_TREE_AFTER;
                if (!drop.reorder(model.state, treePress.row, target, slot, false)) target = none;
            }
        } catch (...) { target = none; }
    }
    if (up || cancel) {
        const auto source = std::exchange(treePress, {}).row;
        const auto reorder = drop.reorder;
        drop.target = none;
        mouseDown = none;
        if (GetCapture() == handle) ReleaseCapture();
        redraw();
        if (up && target != none && reorder) {
            try { reorder(model.state, source, target, slot, true); } catch (...) {}
        }
    } else if (drop.target != target || (target != none && drop.slot != slot)) {
        drop.target = target; drop.slot = slot; redraw();
    }
    return true;
}

bool JuiWindow::tableInput(const JuiInputEvent &event) noexcept {
    const auto kind = event.kind;
    if (kind == JUI_INPUT_CAPTURE_LOST || kind == JUI_INPUT_CANCEL) {
        tablePress = {};
        tableDoubleClick = false;
        return false;
    }
    if (view.tables.empty() && tablePress.table == jui::none) return false;
    const bool move = kind == JUI_INPUT_POINTER_MOVE;
    const bool up = kind == JUI_INPUT_POINTER_UP;
    const bool down = kind == JUI_INPUT_POINTER_DOWN || kind == JUI_INPUT_POINTER_DOUBLE_CLICK;
    if (!move && !up && !down) return false;
    const auto &pointer = event.data.pointer;
    if (!move && pointer.button != JUI_BUTTON_LEFT) return false;
    const auto x = float(pointer.x) / scale, y = float(pointer.y) / scale;

    if (tablePress.table != jui::none) {
        if (tablePress.table >= view.nodes.size() || view.nodes[tablePress.table].kind != jui::Kind::table ||
            view.nodes[tablePress.table].choice != tablePress.selection) {
            tablePress = {};
            if (GetCapture() == handle) ReleaseCapture();
            return true;
        }
        const auto &node = view.nodes[tablePress.table];
        const auto &table = jui::tableModel(view, node);
        if (up) {
            const auto press = std::exchange(tablePress, {});
            const bool sort = !press.resizing && jui::contains(node.clip, x, y) &&
                y < node.paintY + jui::listHeader(view, node) && jui::tableColumnAt(view, node, x) == press.column;
            if (GetCapture() == handle) ReleaseCapture();
            if (sort) tableSort(press.table, press.column);
            return true;
        }
        if (move && tablePress.resizing && tablePress.column + 1 < table.count) {
            const auto &left = jui::tableColumn(view, node, tablePress.column);
            const auto &right = jui::tableColumn(view, node, tablePress.column + 1);
            const auto dx = int(std::round(x - tablePress.x));
            if (left.resized && right.resized && dx) {
                const int total = int(left.width) + int(right.width);
                const int minimum = std::max(24, total - 8192);
                JuiSplitItem columns[]{{0, minimum, 0, int(left.width), false},
                                       {0, minimum, 0, int(right.width), false}};
                if (jui_split_move(columns, 2, 1, dx)) {
                    auto *leftWidth = left.resized, *rightWidth = right.resized;
                    const auto first = *leftWidth, second = *rightWidth;
                    const auto shift = float(columns[0].preferred) - left.width;
                    *leftWidth = float(columns[0].preferred);
                    *rightWidth = float(columns[1].preferred);
                    if (refresh() == JUI_INVALID_VIEW) {
                        *leftWidth = first;
                        *rightWidth = second;
                    } else if (tablePress.resizing) tablePress.x += shift;
                }
            }
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
        }
        return true;
    }

    if (up || mouseDown != jui::none || draggingScroll != jui::none || horizontalDrag != jui::none) return false;
    const auto index = jui::hitControl(view, x, y);
    if (index == jui::none) return false;
    const auto &node = view.nodes[index];
    if (node.kind != jui::Kind::table || y >= node.paintY + jui::listHeader(view, node)) return false;
    const auto &table = jui::tableModel(view, node);
    auto column = jui::tableColumnAt(view, node, x);
    bool resize = false;
    // Test divider edges independently of cell hit testing so a pointer can
    // pick up either side of a resize handle.
    for (uint32_t i = 0; i + 1 < table.count; ++i) {
        const auto box = jui::tableColumnBox(view, node, i);
        if (std::abs(x - box.x - box.width) <= 4 && jui::tableColumn(view, node, i).resized &&
            jui::tableColumn(view, node, i + 1).resized) {
            column = i;
            resize = true;
            break;
        }
    }
    if (resize) SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
    if (down && column != jui::none && (resize || table.sort)) {
        tablePress = {index, column, node.choice, x, resize};
        focused = index;
        SetCapture(handle);
        SetFocus(handle);
    }
    return down || resize;
}
