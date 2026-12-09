#include "Scene.h"
#include "layout/Layout.h"
#include "layout/core/TreeRows.h"
#include <jui.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace jui {
JgeStatus Scene::arrange(const Tree &tree, uint32_t w, uint32_t h, float dpi, InputState input) {
    labels.setMode(dpi, subpixel);
    auto status = arrangeContents(tree, w, h, dpi, input);
    if (status == JGE_LIMIT) {
        // Scrolling must not retain every row ever visited. Rebuild the current
        // visible working set when the existing bounded text cache fills.
        TextCache retired;
        retired.setMode(dpi, subpixel);
        labels.replaceEntries(retired);
        status = arrangeContents(tree, w, h, dpi, input);
    }
    return status;
}
JgeStatus Scene::fitLabel(std::string_view text, float room, Font font, bool middle, bool truncated,
                         const Label *&label) {
    auto status = labels.get(gpu.text, text, font, 0, label);
    if (status != JGE_OK || (!truncated && label->size.width <= room)) return status;
    const auto fullWidth = label->size.width;
    constexpr std::string_view dots = "\xe2\x80\xa6";
    status = labels.get(gpu.text, dots, font, 0, label);
    if (status != JGE_OK) return status;
    const auto available = std::max(0.f, room - label->size.width);
    const auto split = gpu.text.position(text, middle ? available * .52f : available, font, false, true);
    std::string shortened(text.substr(0, split));
    shortened.append(dots);
    if (middle) {
        const auto suffix = gpu.text.position(text, fullWidth - available * .48f, font, false, false);
        if (suffix > split) shortened.append(text.substr(suffix));
    }
    status = labels.get(gpu.text, shortened, font, 0, label);
    if (status == JGE_OK && middle && label->size.width > room)
        status = labels.get(gpu.text, dots, font, 0, label);
    return status;
}

JgeStatus Scene::listRows(const Tree &tree, Index index) {
    const auto &node = tree.nodes[index];
    const auto &model = listModel(tree, node);
    Rect box = node.box; box.y = node.paintY;
    const auto fill=node.hasBackground ? node.background : palette.value;
    const auto firstVertex=Index(vertices.size());
    const bool menu = (model.flags & JUI_LIST_MENU) != 0;
    const auto *treeRows = node.kind == Kind::tree ? &tree.treeReaders[node.capacity] : nullptr;
    const auto *treeStyle = treeRows && treeRows->style.icon_size > 0 ? &treeRows->style : nullptr;
    rectangle(box,fill,treeStyle ? 0.f : 4.f);
    // Menu focus belongs to the selected row. The panel already has its own border.
    if (!menu) {
        // Lists, trees and tables get no built-in hover/pressed shading: a
        // panel that brightens whenever the pointer crosses it reads as noise.
        // Their hover look comes from JSS (`list:hover { background: ... }`)
        // or the opt-in row hover (JuiTreeStyle::hover_rgba).
        controls[index]={firstVertex,fill,palette.border,node.enabled,true};
        controls[index].backgroundFirst=firstVertex;
    }
    const bool horizontal=model.horizontal_scroll && model.content_width>box.width-scrollGutter;
    const auto xOffset=horizontal ? std::clamp(std::isfinite(*model.horizontal_scroll)?*model.horizontal_scroll:0.f,0.f,model.content_width-box.width+scrollGutter) : 0.f;
    if(horizontal) {
        const auto track=std::max(1.f,box.width-scrollGutter);
        const auto grip=std::min(track,std::max(14.f,track*track/model.content_width));
        rectangle({box.x+(track-grip)*xOffset/(model.content_width-track),box.y+box.height-6,grip,4},palette.border,2);
    }
    if (node.contentHeight > box.height && box.height > 0) {
        const auto grip = scrollGrip(node);
        rectangle({box.x + box.width - 5, box.y + (box.height-grip)*node.scroll/(node.contentHeight-box.height), 4, grip}, palette.border, 2);
    }
    const auto body = listBody(tree, node);
    if (node.kind == Kind::table) return tableRows(tree, node, body, fill);
    scissor = intersection(node.clip, body);
    const auto first = uint32_t(std::max(0.f, std::floor((scissor.y-box.y+node.scroll)/model.row_height)));
    const auto last = std::min(model.count, uint32_t(std::max(0.f, std::ceil((scissor.y+scissor.height-box.y+node.scroll)/model.row_height))));
    const bool treeControl = node.kind == Kind::tree;
    for (uint32_t row = first; row < last; ++row) {
        JuiListRow value{};
        JuiTreeRow branch{};
        const bool valid = treeControl ? treeRow(tree, node, row, branch) : listRow(tree, node, row, value);
        if (treeControl && valid)
            value = {branch.text, branch.bytes, branch.flags & JUI_TREE_DISABLED ? JUI_ROW_DISABLED : 0u,
                     branch.icon, branch.icon_bytes, branch.icon_rgba};
        if (!valid) {value.text="Row unavailable";value.bytes=15;value.flags=JUI_ROW_DISABLED;}
        const Rect line{box.x, box.y + float(row)*model.row_height-node.scroll, scissor.width, model.row_height};
        if (treeControl) {
            const auto &drop = tree.treeReaders[node.capacity];
            if (drop.target == row) {
                const auto y = line.y + (drop.slot == JUI_TREE_AFTER ? line.height - 2 : 0);
                if (drop.slot == JUI_TREE_INSIDE) rectangle(line, palette.accent, 2);
                else rectangle({line.x, y, line.width, 2}, palette.focus, 0);
            }
        }
        if (value.flags & JUI_ROW_SEPARATOR) {
            rectangle({line.x + 8, line.y + line.height * .5f, std::max(0.f, line.width - 16), 1},
                      palette.border, 0);
            continue;
        }
        const bool selected = row == node.value || (treeControl && (branch.flags & JUI_TREE_MARKED));
        if (treeStyle && !selected && row == treeRows->hovered && treeStyle->hover_rgba)
            rectangle(line, Color(treeStyle->hover_rgba), 0);
        if (selected) {
            if (menu) {
                const Rect rowBounds{line.x + 1, line.y + 1, std::max(0.f, line.width - 2), line.height - 2};
                surface(rowBounds, {palette.button, palette.button, false, 180.f, palette.border, 1.f, 5.f});
            } else if (treeStyle && treeStyle->selected_rgba) rectangle(line, Color(treeStyle->selected_rgba), 0);
            else rectangle(line, treeControl && (branch.flags & JUI_TREE_INACTIVE) ? palette.border : palette.accent, 2);
        }
        float x = line.x + 8 - xOffset;
        const bool disabled = !node.enabled || (value.flags & JUI_ROW_DISABLED);
        const auto color = disabled ? palette.disabledText : node.hasTextColor ? node.textColor : palette.text;
        if (treeControl) {
            const auto disclosure = treeDisclosureX(body, branch.depth);
            if (branch.flags & JUI_TREE_BRANCH) {
                const float centerX = disclosure + treeIndentStep / 2.f;
                const float centerY = line.y + line.height * .5f;
                for (int step = 0; step < 4; ++step) {
                    const float span = 7.f - 2.f * step;
                    const Rect mark = (branch.flags & JUI_TREE_EXPANDED)
                        ? Rect{centerX - span * .5f, centerY - 2 + step, span, 1.5f}
                        : Rect{centerX - 2 + step, centerY - span * .5f, 1.5f, span};
                    rectangle(mark, disabled ? palette.disabledText : palette.sectionText, 0);
                }
            }
            x = disclosure + treeIndentStep + 2;
        }
        if (value.flags & JUI_ROW_CHECKABLE) {
            const Rect check{x, line.y+(line.height-checkboxSize)*.5f, checkboxSize, checkboxSize};
            rectangle(check, palette.border, 2);
            rectangle({check.x+1,check.y+1,check.width-2,check.height-2}, value.flags & JUI_ROW_CHECKED ? palette.focus : palette.value, 1);
            if (value.flags & JUI_ROW_CHECKED) checkMark({check.x+3,check.y+3,check.width-6,check.height-6}, palette.window);
            x += checkboxLabelInset;
        }
        if (value.icon && value.icon_bytes) {
            // A square icon before the label, sized to the row and snapped
            // to whole device pixels so its cached mask stays sharp.
            const auto side = treeStyle ? std::clamp(treeStyle->icon_size, 12.f, 32.f)
                                        : std::clamp(model.row_height - 10, 12.f, 32.f);
            const auto pixels = uint32_t(std::lround(side * scale));
            const Label *icon = nullptr;
            if (pixels && labels.icon({value.icon, value.icon_bytes}, pixels, icon) == JGE_OK) {
                const auto rgba = treeControl && selected && branch.selected_icon_rgba
                    ? branch.selected_icon_rgba : value.icon_rgba;
                const auto tint = disabled ? palette.disabledText : Color(rgba ? rgba : icon->rgba);
                const auto size = icon->size.width;
                drawLabel(*icon, {x, line.y, size, line.height}, x, line.y + (line.height - size) * .5f, tint);
                x += size + 6;
            }
        }
        const bool current = value.flags & JUI_ROW_CURRENT;
        if (current && line.width >= 32)
            checkMark({line.x + line.width - 22, line.y + (line.height - 15) * .5f, 15, 15}, palette.focus);
        const Label *label = nullptr;
        auto font = treeControl ? fontOf(node) : fontFor(model.flags & JUI_LIST_MONOSPACE ? Kind::code : Kind::text);
        if (treeStyle && branch.heading && treeStyle->heading_size > 0) {
            font.size = treeStyle->heading_size;
            font.weight = 600;
        }
        float right = line.x + line.width - (current ? 26.f : 4.f);
        const auto badge = [&](JuiTreeIcon icon, float side, Color fallback) {
            if (!icon.bytes || right - x < side) return;
            const Label *mask = nullptr;
            const auto pixels = uint32_t(std::lround(side * scale));
            if (pixels && labels.icon({icon.svg, icon.bytes}, pixels, mask) == JGE_OK) {
                right -= side;
                drawLabel(*mask, {right, line.y, side, line.height}, right,
                    line.y + (line.height - mask->size.height) * .5f, icon.rgba ? Color(icon.rgba) : fallback);
                right -= 4;
            }
        };
        if (treeControl) {
            if (branch.command.bytes && (selected || row == treeRows->hovered)) badge(branch.command, 16, color);
            for (const auto &icon : branch.badges) badge(icon, 16, color);
        }
        const auto nameRoom = branch.detail_bytes && branch.middle_ellipsis
            ? std::max(0.f, (right - x - 6) * .66f) : std::max(0.f, right - x);
        const auto status = branch.middle_ellipsis
            ? fitLabel({value.text, value.bytes}, nameRoom, font, true, false, label)
            : labels.get(gpu.text, {value.text, value.bytes}, font, 0, label);
        if (status != JGE_OK) return status;
        drawLabel(*label, {x, line.y, nameRoom, line.height}, x, line.y+(line.height-label->size.height)*.5f, color);
        // A tree row's muted detail (a type or count) follows the label when
        // there is room; it is clipped first so the name always stays legible.
        if (treeControl && branch.detail && branch.detail_bytes) {
            const float detailX = x + label->size.width + 6;
            const Label *detail = nullptr;
            auto detailFont = font;
            if (treeStyle && treeStyle->detail_size > 0) detailFont.size = treeStyle->detail_size;
            const auto detailRgba = treeStyle ? (selected ? treeStyle->selected_detail_rgba : treeStyle->detail_rgba) : 0;
            if (detailX < right - 12 &&
                (branch.middle_ellipsis
                    ? fitLabel({branch.detail, branch.detail_bytes}, right - detailX, detailFont, true, false, detail)
                    : labels.get(gpu.text, {branch.detail, branch.detail_bytes}, detailFont, 0, detail)) == JGE_OK && detail)
                drawLabel(*detail, {detailX, line.y, right - detailX, line.height}, detailX,
                          line.y + (line.height - detail->size.height) * .5f,
                          disabled ? palette.disabledText : detailRgba ? Color(detailRgba) : palette.sectionText);
        }
    }
    return JGE_OK;
}

JgeStatus Scene::tableRows(const Tree &tree, const Node &node, Rect body, Color fill) {
    const auto &table = tableModel(tree, node);
    const auto height = listModel(tree, node).row_height;
    const auto textColor = !node.enabled ? palette.disabledText : node.hasTextColor ? node.textColor : palette.text;
    const auto print = [&](std::string_view text, Rect box, Kind kind, Color color, bool elide = false) -> JgeStatus {
        if (box.width <= 14 || scissor.height <= 0) return JGE_OK;
        // A clipped cell only needs enough text to cover its drawable width.
        // Do not shape a long diagnostic or data value just to clip its tail.
        const auto shown = std::min(box.width, scissor.x + scissor.width - box.x);
        auto bytes = std::min(text.size(), size_t(std::max(0.f, shown) * 3 + 16));
        while (bytes < text.size() && bytes && (uint8_t(text[bytes]) & 0xc0) == 0x80) --bytes;
        const bool truncated = bytes < text.size();
        text = text.substr(0, bytes);
        const Label *label = nullptr;
        const auto font = fontFor(kind);
        const auto status = elide ? fitLabel(text, box.width - 14, font, false, truncated, label)
                                  : labels.get(gpu.text, text, font, 0, label);
        if (status == JGE_OK)
            drawLabel(*label, {box.x + 7, box.y, std::max(0.f, box.width - 14), box.height},
                      box.x + 7, box.y + (box.height - label->size.height) * .5f, color);
        return status;
    };

    // Header and body share one set of horizontal bounds. Retain at most the
    // visible column spans on the stack, independent of how many rows exist.
    struct Visible { uint32_t index; Rect box; };
    std::array<Visible, maxColumns> columns{};
    size_t count = 0;
    scissor = intersection(node.clip, {body.x, node.paintY, body.width, std::min(height, node.box.height)});
    rectangle({body.x, node.paintY, body.width, height}, palette.button, 0);
    for (uint32_t i = 0; i < table.count; ++i) {
        const auto box = tableColumnBox(tree, node, i);
        if (box.x + box.width <= scissor.x || box.x >= scissor.x + scissor.width) continue;
        columns[count++] = {i, box};
        const auto &column = tableColumn(tree, node, i);
        auto title = box;
        if (i == table.sorted) title.width -= 16;
        if (const auto status = print({tree.text.data() + column.label, column.bytes}, title, Kind::text, textColor);
            status != JGE_OK) return status;
        if (i == table.sorted) {
            const Rect arrow{box.x + box.width - 23, box.y, 23, box.height};
            if (const auto status = print(table.descending ? "\xe2\x96\xbe" : "\xe2\x96\xb4", arrow, Kind::text, textColor);
                status != JGE_OK) return status;
        }
        if (i + 1 < table.count)
            rectangle({box.x + box.width - 1, box.y + 4, 1, std::max(0.f, box.height - 8)}, palette.border, 0);
    }

    scissor = intersection(node.clip, body);
    if (!scissor.width || !scissor.height) return JGE_OK;
    const auto first = uint32_t(std::max(0.f, std::floor((scissor.y - body.y + node.scroll) / height)));
    const auto last = std::min(node.optionCount,
        uint32_t(std::ceil((scissor.y + scissor.height - body.y + node.scroll) / height)));
    for (auto row = first; row < last; ++row) {
        const Rect line{body.x, body.y + float(row) * height - node.scroll, body.width, height};
        if (row == node.value) rectangle(line, palette.accent, 2);
        // A declared surface keeps a consistent fill through all its rows.
        else if ((row & 1) && !node.hasBackground) rectangle(line, fill == palette.window ? palette.value : palette.window, 0);
        for (size_t i = 0; i < count; ++i) {
            JuiTableCell cell{};
            const auto &column = columns[i];
            if (!tableCell(tree, node, row, column.index, cell) || !cell.bytes) continue;
            const auto color = node.enabled && (cell.flags & JUI_TABLE_CELL_COLOR) ? cell.rgba : textColor;
            const Rect box{column.box.x, line.y, column.box.width, height};
            if (const auto status = print({cell.text, cell.bytes}, box,
                    cell.flags & JUI_TABLE_MONOSPACE ? Kind::code : Kind::text, color,
                    (cell.flags & JUI_TABLE_ELLIPSIS) != 0); status != JGE_OK)
                return status;
        }
    }
    return JGE_OK;
}
}
