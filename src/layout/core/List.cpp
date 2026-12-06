#include "View.h"
#include "Tabs.h"
#include "TreeRows.h"
#include "layout/Layout.h"
#include <jui_tree_edit.h>
#include <jui_table_labels.h>
#include <algorithm>
#include <cmath>

namespace jui {
const JuiListModel &listModel(const Tree &tree, const Node &node) noexcept { return tree.models[node.options]; }
const Table &tableModel(const Tree &tree, const Node &node) noexcept { return tree.tables[node.capacity]; }
const TableColumn &tableColumn(const Tree &tree, const Node &node, uint32_t column) noexcept {
    return tree.tableColumns[tableModel(tree, node).first + column];
}

float listHeader(const Tree &tree, const Node &node) noexcept {
    return node.kind == Kind::table ? listModel(tree, node).row_height : 0.f;
}

Rect listBody(const Tree &tree, const Node &node) noexcept {
    const auto &model = listModel(tree, node);
    const auto width = std::max(0.f, node.box.width - scrollGutter);
    const auto bottom = model.horizontal_scroll && model.content_width > width ? 10.f : 0.f;
    const auto header = listHeader(tree, node);
    return {node.box.x, node.paintY + header, width, std::max(0.f, node.box.height - header - bottom)};
}

uint32_t listRowAt(const Tree &tree, const Node &node, float y) noexcept {
    const auto body = listBody(tree, node);
    if (y < body.y || y >= body.y + body.height) return none;
    const auto row = uint32_t(std::floor((y - body.y + node.scroll) / listModel(tree, node).row_height));
    return row < node.optionCount ? row : none;
}

uint32_t listAccessibleCount(const Tree &tree, const Node &node) noexcept {
    if (node.kind == Kind::tabs) {
        auto count = node.optionCount;
        for (uint32_t i = 0; i < node.optionCount; ++i) if (tabClosable(tree, node, i)) ++count;
        if (tree.tabStrips[node.capacity].flags & JUI_TABS_OVERFLOW) ++count;
        return count;
    }
    const auto columns = node.kind == Kind::table ? tableModel(tree, node).count : 0;
    return columns + node.optionCount * (columns + 1);
}

Rect tableColumnBox(const Tree &tree, const Node &node, uint32_t column) noexcept {
    const auto &table = tableModel(tree, node);
    const auto &data = tableColumn(tree, node, column);
    const auto &model = listModel(tree, node);
    const auto room = node.box.width - scrollGutter - model.content_width;
    const auto extra = std::max(0.f, room);
    const auto offset = model.horizontal_scroll && room < 0 && std::isfinite(*model.horizontal_scroll)
        ? std::clamp(*model.horizontal_scroll, 0.f, -room) : 0.f;
    const auto before = column > table.stretch ? extra : 0.f;
    const auto grow = column == table.stretch ? extra : 0.f;
    return {node.box.x + data.offset + before - offset, node.paintY, data.width + grow,
            std::min(node.box.height, model.row_height)};
}

uint32_t tableColumnAt(const Tree &tree, const Node &node, float x) noexcept {
    for (uint32_t column = 0; column < tableModel(tree, node).count; ++column) {
        const auto box = tableColumnBox(tree, node, column);
        if (x >= box.x && x < box.x + box.width) return column;
    }
    return none;
}

bool tableCell(const Tree &tree, const Node &node, uint32_t row, uint32_t column, JuiTableCell &out) noexcept {
    out = {};
    const auto &table = tableModel(tree, node);
    if (row >= node.optionCount || column >= table.count) return false;
    try {
        return table.read(listModel(tree, node).state, row, column, &out) && out.text && out.bytes < maxLabel &&
            !(out.flags & ~(JUI_TABLE_MONOSPACE | JUI_TABLE_CELL_COLOR | JUI_TABLE_ELLIPSIS));
    } catch (...) { return false; }
}

bool listRow(const Tree &tree, const Node &node, uint32_t row, JuiListRow &out) noexcept {
    out = {};
    const auto &model = listModel(tree, node);
    if (row >= model.count) return false;
    if (node.kind == Kind::tree) {
        JuiTreeRow entry{};
        if (!treeRow(tree, node, row, entry)) return false;
        out = {entry.text, entry.bytes, entry.flags & JUI_TREE_DISABLED ? JUI_ROW_DISABLED : 0u};
        return true;
    }
    if (node.kind == Kind::table) {
        JuiTableCell primary{};
        if (!tableCell(tree, node, row, 0, primary)) return false;
        out = {primary.text, primary.bytes, 0};
        return true;
    }
    try {
        if (!model.read(model.state, row, &out) || !out.text || out.bytes >= maxLabel ||
            (out.flags & ~(JUI_ROW_CHECKABLE | JUI_ROW_CHECKED | JUI_ROW_DISABLED | JUI_ROW_CURRENT | JUI_ROW_SEPARATOR)))
            return false;
        if (!out.icon || out.icon_bytes > JUI_LIST_ICON_MAX_BYTES) out.icon_bytes = 0;
        if (!out.tooltip || out.tooltip_bytes >= maxLabel) out.tooltip_bytes = 0;
        return true;
    } catch (...) { return false; }
}

bool treeRow(const Tree &tree, const Node &node, uint32_t row, JuiTreeRow &out) noexcept {
    out = {};
    if (row >= node.optionCount) return false;
    out.parent = JUI_NO_SELECTION;
    try {
        const bool valid = tree.treeReaders[node.capacity].read(listModel(tree, node).state, row, &out) &&
            out.text && out.bytes < maxLabel &&
            (out.parent == JUI_NO_SELECTION || out.parent < row) &&
            !(out.flags & ~(JUI_TREE_BRANCH | JUI_TREE_EXPANDED | JUI_TREE_DISABLED | JUI_TREE_EDITABLE |
                            JUI_TREE_MARKED | JUI_TREE_INACTIVE | JUI_TREE_RENAMABLE | JUI_TREE_REMOVABLE)) &&
            (!(out.flags & JUI_TREE_EXPANDED) || (out.flags & JUI_TREE_BRANCH));
        // Optional decorations are dropped, not rejected, when out of bounds.
        if (!out.icon || out.icon_bytes > JUI_LIST_ICON_MAX_BYTES) out.icon_bytes = 0;
        if (!out.detail || out.detail_bytes >= maxLabel) out.detail_bytes = 0;
        if (!out.tooltip || out.tooltip_bytes >= maxLabel) out.tooltip_bytes = 0;
        if (!out.description || out.description_bytes >= maxLabel) out.description_bytes = 0;
        const auto sanitize = [](JuiTreeIcon &icon) {
            if (!icon.svg || icon.bytes > JUI_LIST_ICON_MAX_BYTES) icon.bytes = 0;
        };
        for (auto &badge : out.badges) sanitize(badge);
        sanitize(out.command);
        return valid;
    } catch (...) { return false; }
}

float treeDisclosureX(Rect body, uint32_t depth) noexcept {
    return body.x + treeRowIndent(body.width, depth);
}
}
