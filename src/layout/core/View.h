#pragma once

#include "Style.h"
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace jui {
using Index = uint32_t;
constexpr Index none = UINT32_MAX;
constexpr uint32_t maxNodes = 4096;
constexpr uint32_t maxLabel = 4096;
constexpr uint32_t maxText = 65536;
constexpr uint32_t maxDepth = 48;
constexpr uint32_t maxColumns = 64;
constexpr float defaultPadding = 16;

struct Size { float width = 0, height = 0; };
struct Rect { float x = 0, y = 0, width = 0, height = 0; };
enum class Kind : uint8_t { column, section, row, grid, scroll, title, text, value, button, checkbox, input, choice, list, code, container, table, tabs, tree, divider, slot };
constexpr bool isGroup(Kind kind) noexcept {
    return kind == Kind::column || kind == Kind::section || kind == Kind::row ||
           kind == Kind::grid || kind == Kind::scroll || kind == Kind::container;
}

constexpr bool isList(Kind kind) noexcept { return kind == Kind::list || kind == Kind::table || kind == Kind::tree; }
constexpr bool hasVirtualChildren(Kind kind) noexcept { return isList(kind) || kind == Kind::tabs; }
constexpr bool isViewport(Kind kind) noexcept { return kind == Kind::scroll || isList(kind); }
// A label's typeface. Each control kind has a default; JSS font-size,
// font-weight and font override it per item.
struct Font {
    float size = 16;
    uint16_t weight = 400;
    Family family = Family::ui;
};
inline bool operator==(Font a, Font b) noexcept { return a.size == b.size && a.weight == b.weight && a.family == b.family; }
// Compact identity for caches: quarter-dp size, weight class, family.
inline uint32_t fontKey(Font f) noexcept {
    return uint32_t(f.size * 4 + .5f) << 8 | uint32_t(f.weight / 100) << 4 | uint32_t(f.family);
}
Font fontFor(Kind kind) noexcept;
Rect intersection(Rect a, Rect b) noexcept;
bool contains(Rect box, float x, float y) noexcept;

struct Node : LayoutStyle, PaintStyle {
    static constexpr uint32_t menuChevron = 1; // Node::options on a button.
    static constexpr uint32_t choiceOption = 2;
    Kind kind = Kind::column;
    Index parent = none, first = none, last = none, next = none;
    uint32_t label = 0, length = 0;
    uint32_t placeholder = 0, placeholderLength = 0;
    Color background = 0, textColor = 0;
    bool hasBackground = false, hasTextColor = false;
    uint32_t explicitStyle = 0; // StyleProperty bits set by C/C++ calls; they beat the stylesheet.
    bool stateBackground = false;
    uint32_t classes = 0, styleId = 0;
    uint32_t tip = 0, tipLength = 0; // Tooltip text in Tree::tips; no layout or paint effect.
    bool tipCard = false;
    uint32_t icon = 0, iconLength = 0; // Button SVG in Tree::icons (jui_icon).
    bool iconOnly = false;
    bool checked = false, selected = false;
    uint8_t tone = 0; // Built-in look from a class word: 1 primary, 2 danger, 3 muted, 4 success.
    bool enabled = true, secret = false;
    bool multiline = false; // A jui_text_area: an input whose value keeps its line breaks.
    bool paired = false; // A group opened by a *_begin call and closed by jui_end.
    uintptr_t tag = 0;
    uint32_t scrub = 0; // 1-based index into Tree::scrubs (jui_scrub on a text label).
    uint32_t *choice = nullptr;
    uint32_t options = 0, optionCount = 0;
    JuiClick click = nullptr;
    JuiClick submit = nullptr; // Used by single-line input fields.
    bool *binding = nullptr;
    char *input = nullptr;
    uint32_t capacity = 0; // Input capacity or index into auxiliary control metadata.
    uint32_t value = 0, valueLength = 0;
    uint32_t inputBytes = 0; // UTF-8 editing offsets can differ from the displayed mask.
    float *scrollPosition = nullptr;
    float scroll = 0, contentHeight = 0;
    Size intrinsic{};
    Rect box{}, clip{};
    float paintY = 0;
    float naturalWidth = 0;
    float wrapWidth = 0;
    // Choices with packed labels: the widest option, measured at layout so the
    // popup can show every option in full. Layout scratch, like intrinsic.
    float optionsWidth = 0;
    // Main-axis size an adjacent divider assigns during placement; negative
    // when no divider owns this item. Placement scratch, like box.
    float extent = -1;

    bool interactive() const noexcept {
        if (!enabled) return false;
        if (kind == Kind::tabs) return choice && optionCount;
        if (kind == Kind::divider) return true; // Its binding is validated at declaration.
        if (kind == Kind::choice || isList(kind)) return choice != nullptr;
        if (kind == Kind::input)
            return input != nullptr;
        return kind == Kind::checkbox ? binding != nullptr : click != nullptr;
    }
};

struct TableColumn {
    uint32_t label, bytes;
    float offset, width;
    float *resized;
};
struct Table {
    uint32_t first, count, sorted, stretch;
    bool descending;
    decltype(JuiTableModel::read) read;
    decltype(JuiTableModel::sort) sort;
};
struct TabItem {
    uint32_t label, bytes, flags;
    float width = 0;
    uint32_t icon = 0, iconBytes = 0, iconRgba = 0;
    uint32_t glyph = 0, glyphBytes = 0, glyphRgba = 0;
    uint32_t detail = 0, detailBytes = 0, state = 0, stateBytes = 0;
    float labelWidth = 0;
};

struct TabStrip {
    JuiTabClose close;
    void *state;
    uint32_t flags;
    JuiTabMove move;
};

// A scrubby label's callback (jui_scrub); Node::scrub indexes Tree::scrubs.
struct Scrub {
    JuiScrubChange change;
    void *state;
};
// A divider's binding; Node::capacity indexes Tree::dividers.
struct Divider {
    float *extent;
    float minimum, maximum, reserve;
    uint32_t flags;
    JuiClick changed; // jui_on_change: drag end or key resize.
    uint32_t boundary = 0; // Weighted splits use a boundary instead of an extent binding.
    JuiClick gestureBegin = nullptr, gestureEnd = nullptr;
};
struct SplitGroup {
    JuiSplitItem *items;
    size_t count;
    int gap;
};
struct FixedExtent {
    float extent = -1, minimum = 0, reserve = 0;
    bool operator==(const FixedExtent &other) const noexcept {
        return extent == other.extent && minimum == other.minimum && reserve == other.reserve;
    }
};
// A slot's borrowed child window or placement callback; Node::capacity
// indexes Tree::slots.
struct Slot {
    void *window;
    JuiSlotPlace place;
    FixedExtent size;
    uint32_t shapeFirst = 0, shapeCount = 0; // jui_draw: shapes painted in the area.
};
// One jui_draw shape, in dp from the drawing's top left corner.
struct Shape {
    float x, y, width, height, radius, stroke; // stroke 0 fills; otherwise an inside outline.
    uint32_t top, bottom;                       // RGBA; different colors make a vertical gradient.
    bool operator==(const Shape &o) const noexcept {
        return x == o.x && y == o.y && width == o.width && height == o.height && radius == o.radius &&
               stroke == o.stroke && top == o.top && bottom == o.bottom;
    }
};

struct TreeRows {
    decltype(JuiTreeModel::read) read;
    decltype(JuiTreeModel::reorder) reorder;
    uint32_t target = none, slot = 0, hovered = none;
    JuiTreeStyle style{};
    decltype(JuiTreeModel::type_ahead) type = nullptr;
};

struct Tree {
    std::vector<Node> nodes;
    std::vector<Divider> dividers; // Allocated only by screens that declare them.
    std::vector<Scrub> scrubs; // Allocated only by screens that declare scrubby labels.
    std::vector<Slot> slots;
    std::vector<Shape> shapes;
    std::vector<FixedExtent> containerExtents;
    std::vector<SplitGroup> splits; // Container::options is a one-based index.
    std::vector<JuiListModel> models; // Allocated only by virtual-list consumers.
    std::vector<TreeRows> treeReaders;
    std::vector<Table> tables;
    std::vector<TableColumn> tableColumns;
    std::vector<TabItem> tabItems;
    std::vector<TabStrip> tabStrips;
    std::string text;
    // Large input bindings have a separate bounded snapshot. Their values
    // can change without invalidating layout or the regular label budget.
    std::string editValues;
    // Separate style metadata does not invalidate text measurement or identity.
    std::string styleNames, stylesheet;
    std::string tips; // Hover and accessibility descriptions, kept apart for the same reason.
    std::string icons; // Button and tab SVG markup.
    std::string_view iconOf(const Node &node) const noexcept { return {icons.data() + node.icon, node.iconLength}; }
    std::vector<StyleValues> styleBase; // Allocated only for stylesheet consumers.
    Size opening{};
    Palette palette{};
    float padding = defaultPadding;

    void swap(Tree &other) noexcept;
    const char *label(const Node &node) const noexcept { return text.c_str() + node.label; }
    std::string_view displayLabel(const Node &node) const noexcept {
        if (node.kind == Kind::input && node.placeholderLength)
            return {text.data() + node.placeholder, node.placeholderLength};
        return node.kind == Kind::button && node.options == Node::menuChevron ? "\xe2\x96\xbe" :
            std::string_view(label(node), node.length);
    }
    // Long and multi-line input values live in editValues and are drawn
    // through the editable text layout with a horizontal viewport.
    static bool longInput(const Node &node) noexcept {
        return node.kind == Kind::input && (node.capacity > maxLabel || node.multiline);
    }
    std::string_view inputText(const Node &node) const noexcept {
        return {(longInput(node) ? editValues : text).c_str() + node.value, node.valueLength};
    }
    std::string_view tooltip(const Node &node) const noexcept { return {tips.data() + node.tip, node.tipLength}; }
};

// Reconciliation publishes successful declarations and keeps the current
// tree alive on invalid input, budget exhaustion or a throwing callback.
bool describe(Tree &next, JuiView view, void *state) noexcept;
void centeredStack(JuiView contents);
void markChoiceOption();
enum class Change { none, paint, layout };
Change difference(const Tree &current, const Tree &next) noexcept;
void reconcile(Tree &current, Tree &next, Change change) noexcept;
const JuiListModel &listModel(const Tree &, const Node &) noexcept;
const Table &tableModel(const Tree &, const Node &) noexcept;
const TableColumn &tableColumn(const Tree &, const Node &, uint32_t column) noexcept;
bool tableCell(const Tree &, const Node &, uint32_t row, uint32_t column, JuiTableCell &) noexcept;
Rect tableColumnBox(const Tree &, const Node &, uint32_t column) noexcept;
uint32_t tableColumnAt(const Tree &, const Node &, float x) noexcept;
float listHeader(const Tree &, const Node &) noexcept;
Rect listBody(const Tree &, const Node &) noexcept;
uint32_t listRowAt(const Tree &, const Node &, float y) noexcept;
uint32_t listAccessibleCount(const Tree &, const Node &) noexcept;
bool listRow(const Tree &, const Node &, uint32_t row, JuiListRow &out) noexcept;
bool treeRow(const Tree &, const Node &, uint32_t row, JuiTreeRow &out) noexcept;
float treeDisclosureX(Rect body, uint32_t depth) noexcept;
void invokeList(const JuiListModel &, uint32_t row, uint32_t action, void *state, uintptr_t tag) noexcept;
void invokeTableSort(decltype(JuiTableModel::sort), void *model, uint32_t, bool, void *state, uintptr_t) noexcept;
void invokeTabClose(const TabStrip &, uint32_t, void *state, uintptr_t) noexcept;
void invokeTabMove(const TabStrip &, uint32_t, uint32_t, void *state, uintptr_t) noexcept;
bool activate(const Node &node, void *state) noexcept;
// Divider geometry shared by layout and input. The clamp keeps reserve DIPs
// for the other siblings out of the space they leave (room).
const FixedExtent *fixedExtent(const Tree &, const Node &) noexcept;
float boundedExtent(float wanted, float minimum, float reserve, float room) noexcept;
float dividerExtent(const Divider &, float room) noexcept;
const SplitGroup *splitGroup(const Tree &, const Node &) noexcept;
bool dividerHorizontal(const Tree &, const Node &divider) noexcept; // A bar across a column.
Index dividerTarget(const Tree &, Index divider) noexcept;
Font fontOf(const Node &node) noexcept;
void invoke(JuiClick callback, void *state, uintptr_t tag = 0) noexcept;
// Controls that report use by returning true (jui_button and friends): the
// window notes which item was used before it declares the screen again, and
// asks for one more declaration after a control reported it.
void noteActivation(Index item) noexcept;
bool takeActivationReport() noexcept;
void noteSubmit(Index input) noexcept; // Enter in a field (jui_submitted).
}
