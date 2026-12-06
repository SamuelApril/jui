#include "ListAccessibility.h"
#include "layout/core/Tabs.h"
#include <algorithm>
#include <cmath>

namespace jui {
LONG accessibleCount(const JuiWindow *w) noexcept {
    if (!w || w->view.nodes.empty()) return 0;
    LONG total=LONG(w->view.nodes.size()-1);
    for (const auto &n:w->view.nodes) if(hasVirtualChildren(n.kind)) total+=LONG(listAccessibleCount(w->view,n));
    return total;
}
bool listTarget(const JuiWindow *w, VARIANT id, ListTarget &out) noexcept {
    if(!w || id.vt!=VT_I4 || id.lVal<LONG(w->view.nodes.size())) return false;
    auto row=uint32_t(id.lVal-LONG(w->view.nodes.size()));
    for(Index i=1;i<w->view.nodes.size();++i) {
        const auto &n=w->view.nodes[i];
        if(!hasVirtualChildren(n.kind)) continue;
        const auto count = listAccessibleCount(w->view,n);
        if (row >= count) { row -= count; continue; }
        if (n.kind == Kind::list || n.kind == Kind::tree) { out = {i,row}; return true; }
        if (n.kind == Kind::tabs) {
            if (row < n.optionCount) { out = {i,row}; return true; }
            row -= n.optionCount;
            for (uint32_t tab = 0; tab < n.optionCount; ++tab) {
                if (!tabClosable(w->view, n, tab)) continue;
                if (!row--) { out = {i,tab,0}; return true; }
            }
            out = {i,none,none}; // Overflow button comes after any close buttons.
            return true;
        }
        const auto columns = tableModel(w->view,n).count;
        if (row < columns) { out = {i,none,row}; return true; }
        row -= columns;
        const auto slot = row % (columns + 1);
        out = {i,row / (columns + 1),slot ? slot - 1 : none};
        return true;
    }
    return false;
}
LONG listChildId(const JuiWindow &w, Index list, uint32_t row, uint32_t column) noexcept {
    LONG result=LONG(w.view.nodes.size());
    for(Index i=1;i<list;++i) if(hasVirtualChildren(w.view.nodes[i].kind)) result+=LONG(listAccessibleCount(w.view,w.view.nodes[i]));
    const auto &node = w.view.nodes[list];
    if (node.kind == Kind::list || node.kind == Kind::tree) return result + LONG(row);
    if (node.kind == Kind::tabs) {
        if (row != none && column == none) return result + LONG(row);
        result += LONG(node.optionCount);
        const auto limit = row == none ? node.optionCount : row;
        for (uint32_t i = 0; i < limit; ++i) if (tabClosable(w.view, node, i)) ++result;
        return result;
    }
    if (row == none) return result + LONG(column);
    const auto columns = tableModel(w.view,node).count;
    result += LONG(columns + row * (columns + 1));
    if (column != none) result += LONG(column + 1);
    return result;
}
static HRESULT utf16(std::string_view text, BSTR *out) noexcept {
    *out = nullptr;
    const auto count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0);
    if(!count && !text.empty()) return E_INVALIDARG;
    *out=SysAllocStringLen(nullptr,UINT(count));
    if(!*out) return E_OUTOFMEMORY;
    if(count && !MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),*out,count)) {SysFreeString(*out);*out=nullptr;return E_INVALIDARG;}
    return S_OK;
}
HRESULT listName(const JuiWindow &w, ListTarget target, BSTR *out) noexcept {
    *out = nullptr;
    const auto &node = w.view.nodes[target.index];
    if (node.kind == Kind::tabs) {
        if (target.row == none) return utf16("More tabs", out);
        const auto &tab = tabItem(w.view, node, target.row);
        const std::string_view label(w.view.text.data() + tab.label, tab.bytes);
        try {
            if (target.column != none) return utf16("Close " + std::string(label), out);
            if (!tab.stateBytes && !tab.detailBytes) return utf16(label, out);
            std::string name(label);
            if (tab.detailBytes) name.append(", ").append(w.view.text.data() + tab.detail, tab.detailBytes);
            if (tab.stateBytes) name.append(", ").append(w.view.text.data() + tab.state, tab.stateBytes);
            return utf16(name, out);
        } catch (...) { return E_OUTOFMEMORY; }
    }
    if (node.kind == Kind::list || node.kind == Kind::tree) {
        JuiListRow row{};
        if (node.kind == Kind::tree) {
            JuiTreeRow branch{};
            if (!treeRow(w.view, node, target.row, branch)) return E_INVALIDARG;
            if (!branch.detail_bytes && !branch.description_bytes) return utf16({branch.text, branch.bytes}, out);
            try {
                std::string name(branch.text, branch.bytes);
                if (branch.detail_bytes) name.append(", ").append(branch.detail, branch.detail_bytes);
                if (branch.description_bytes) name.append(", ").append(branch.description, branch.description_bytes);
                return utf16(name, out);
            } catch (...) { return E_OUTOFMEMORY; }
        }
        return listRow(w.view,node,target.row,row) ? utf16({row.text,row.bytes},out) : E_INVALIDARG;
    }
    if (target.row == none) {
        const auto &column = tableColumn(w.view,node,target.column);
        return utf16({w.view.text.data() + column.label,column.bytes},out);
    }
    if (target.column != none) {
        JuiTableCell cell{};
        return tableCell(w.view,node,target.row,target.column,cell) ? utf16({cell.text,cell.bytes},out) : S_FALSE;
    }
    // A selected row is one focus target. Announce its values without storing
    // names or accessible objects for rows that have never been visited.
    try {
        std::string name;
        for (uint32_t i = 0; i < tableModel(w.view,node).count; ++i) {
            JuiTableCell cell{};
            if (!tableCell(w.view,node,target.row,i,cell) || !cell.bytes) continue;
            if (name.size() + cell.bytes + (name.empty() ? 0 : 2) >= maxLabel) break;
            if (!name.empty()) name += ", ";
            name.append(cell.text,cell.bytes);
        }
        return utf16(name,out);
    } catch (...) { return E_OUTOFMEMORY; }
}
LONG listRole(const JuiWindow &w, ListTarget t) noexcept {
    if (w.view.nodes[t.index].kind == Kind::tabs)
        return t.row == none || t.column != none ? ROLE_SYSTEM_PUSHBUTTON : ROLE_SYSTEM_PAGETAB;
    if (w.view.nodes[t.index].kind == Kind::table)
        return t.row == none ? ROLE_SYSTEM_COLUMNHEADER : t.column == none ? ROLE_SYSTEM_ROW : ROLE_SYSTEM_CELL;
    if (w.view.nodes[t.index].kind == Kind::tree) return ROLE_SYSTEM_OUTLINEITEM;
    JuiListRow row{};
    if (listRow(w.view, w.view.nodes[t.index], t.row, row)) {
        if (row.flags & JUI_ROW_SEPARATOR) return ROLE_SYSTEM_SEPARATOR;
        if (row.flags & JUI_ROW_CHECKABLE) return ROLE_SYSTEM_CHECKBUTTON;
    }
    return ROLE_SYSTEM_LISTITEM;
}
Rect listBounds(const JuiWindow &w, ListTarget t) noexcept {
    const auto &n=w.view.nodes[t.index];
    if (n.kind == Kind::tabs) {
        const auto layout = tabLayout(w.view, n);
        auto bounds = t.row == none ? layout.overflow : tabBounds(w.view, n, layout, t.row);
        if (t.column != none) bounds = tabCloseBounds(bounds);
        return intersection(n.clip, bounds);
    }
    const auto height=listModel(w.view,n).row_height;
    const auto body = listBody(w.view,n);
    auto bounds = t.column == none ? Rect{body.x,n.paintY,body.width,height} : tableColumnBox(w.view,n,t.column);
    auto clip = n.clip;
    if (t.row != none) {
        bounds.y = body.y + float(t.row) * height - n.scroll;
        bounds.height = height;
        clip = intersection(clip,body);
    } else clip = intersection(clip,{body.x,n.paintY,body.width,height});
    auto result=intersection(clip,bounds);
    if(result.width<=0 || result.height<=0) return {};
    return result;
}
LONG listState(const JuiWindow &w, ListTarget t) noexcept {
    const auto &n=w.view.nodes[t.index];JuiListRow row{};
    if (n.kind == Kind::tabs) {
        const bool tab = t.row != none && t.column == none;
        const auto box = listBounds(w, t);
        LONG flags = IsWindowVisible(w.handle) ? 0 : STATE_SYSTEM_INVISIBLE;
        if (!enabledWindow(w.handle) || !n.enabled || (t.row != none && !tabEnabled(w.view, n, t.row)) ||
            (t.row == none && !box.width))
            flags |= STATE_SYSTEM_UNAVAILABLE;
        else flags |= STATE_SYSTEM_FOCUSABLE;
        if (tab) flags |= STATE_SYSTEM_SELECTABLE;
        if (tab && n.value == t.row) {
            flags |= STATE_SYSTEM_SELECTED;
            if (w.keyboardFocus && w.focused == t.index) flags |= STATE_SYSTEM_FOCUSED;
        }
        if (!box.width || !box.height) flags |= STATE_SYSTEM_OFFSCREEN;
        return flags;
    }
    LONG flags=t.row == none ? STATE_SYSTEM_READONLY : STATE_SYSTEM_SELECTABLE;
    if(!IsWindowVisible(w.handle)) flags|=STATE_SYSTEM_INVISIBLE;
    bool disabledRow = n.kind == Kind::list && (!listRow(w.view,n,t.row,row) || (row.flags & JUI_ROW_DISABLED));
    if (n.kind == Kind::tree) {
        JuiTreeRow item{};
        disabledRow = !treeRow(w.view, n, t.row, item) || (item.flags & JUI_TREE_DISABLED);
        if (item.flags & JUI_TREE_BRANCH)
            flags |= item.flags & JUI_TREE_EXPANDED ? STATE_SYSTEM_EXPANDED : STATE_SYSTEM_COLLAPSED;
    }
    if(!enabledWindow(w.handle) || !n.enabled || disabledRow) flags|=STATE_SYSTEM_UNAVAILABLE;
    if(n.enabled && t.row != none && t.column == none) flags|=STATE_SYSTEM_FOCUSABLE;
    if(row.flags & (JUI_ROW_CHECKED | JUI_ROW_CURRENT)) flags|=STATE_SYSTEM_CHECKED;
    if(t.row != none && n.value==t.row) {
        flags|=STATE_SYSTEM_SELECTED;
        if(t.column == none && w.keyboardFocus && w.focused==t.index) flags|=STATE_SYSTEM_FOCUSED;
    }
    const auto bounds=listBounds(w,t);
    if(!bounds.width || !bounds.height) flags|=STATE_SYSTEM_OFFSCREEN;
    return flags;
}
}
