#include "View.h"
#include "style/Stylesheet.h"
#include <jui.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <utility>

namespace jui {
namespace {
struct Build {
    Tree &tree;
    Index parent = 0, previous = none;
    uint32_t depth = 0;
    bool valid = true;
};

// The public syntax is implicit only while a window calls user code.
// Saving both slots allows nested calls to restore the enclosing view.
thread_local Build *builder = nullptr;
thread_local void *userState = nullptr;
thread_local uintptr_t eventTag = 0;
// The item the user just used, noted by the window before it declares the
// screen again. A control at that place reports it once by returning true.
thread_local Index activatedItem = none, submittedItem = none;
thread_local bool activationReported = false;
// Returning controls need a click target to be interactive; using them only
// notes the item (above).
void pressed() {}

bool report(Index at) noexcept {
    if (at == none || at != activatedItem) return false;
    activatedItem = none;
    activationReported = true;
    return true;
}

class Scope {
    Build *previousBuild = builder;
    void *previousState = userState;
public:
    Scope(Build *build, void *state) noexcept { builder = build; userState = state; }
    ~Scope() { builder = previousBuild; userState = previousState; }
};

Index append(Kind kind, const char *label = nullptr, JuiClick click = nullptr) noexcept {
    if (!builder || !builder->valid)
        return none;
    auto &build = *builder;
    auto &tree = build.tree;
    size_t length = 0;
    if (label) {
        while (length < maxLabel && label[length])
            ++length;
    }
    if (tree.nodes.size() >= maxNodes || length == maxLabel || length + 1 > maxText - tree.text.size()) {
        build.valid = false;
        return none;
    }
    try {
        const auto at = Index(tree.nodes.size());
        Node node;
        node.kind = kind;
        node.parent = build.parent;
        node.click = click;
        node.label = uint32_t(tree.text.size());
        node.length = uint32_t(length);
        if (length)
            tree.text.append(label, length);
        tree.text.push_back('\0');
        tree.nodes.push_back(node);
        auto &parent = tree.nodes[build.parent];
        if (parent.first == none)
            parent.first = at;
        else
            tree.nodes[parent.last].next = at;
        parent.last = at;
        build.previous = at;
        return at;
    } catch (...) {
        build.valid = false;
        return none;
    }
}

void group(Kind kind, const char *label, uint32_t columns, JuiView contents) {
    if (!builder)
        return;
    const auto outer = builder->parent, depth = builder->depth;
    if (!contents || depth == maxDepth || columns == 0 || columns > maxColumns) {
        builder->valid = false;
        return;
    }
    const auto at = append(kind, label);
    if (at == none)
        return;
    auto &node = builder->tree.nodes[at];
    node.columns = uint8_t(columns);
    if (kind == Kind::row) node.flow = Flow::row;
    if (kind == Kind::grid) node.flow = Flow::grid;
    builder->parent = at;
    builder->previous = none;
    ++builder->depth;
    contents();
    // A callback owns its scope even when it declares paired containers.
    if (builder->parent != at) builder->valid = false;
    builder->depth = depth;
    builder->parent = outer;
    builder->previous = at;
}

bool dimension(float value, bool allowZero = false) noexcept {
    return std::isfinite(value) && value <= 8192 && (allowZero ? value >= 0 : value > 0);
}

Node *last() noexcept {
    if (!builder)
        return nullptr;
    if (builder->previous == none || !builder->valid) {
        builder->valid = false;
        return nullptr;
    }
    return &builder->tree.nodes[builder->previous];
}

Node *appendList(Kind kind, const char *label, const JuiListModel &model,
                 uint32_t *selected, float *scroll) noexcept {
    const auto index = append(kind, label);
    if (index == none) return nullptr;
    if (model.count > 4194304 || !std::isfinite(model.row_height) ||
        model.row_height < 16 || model.row_height > 128 || !selected ||
        (*selected != JUI_NO_SELECTION && *selected >= model.count)) {
        builder->valid = false;
        return nullptr;
    }
    try {
        auto &tree = builder->tree;
        auto &node = tree.nodes[index];
        node.options = uint32_t(tree.models.size());
        tree.models.push_back(model);
        node.choice = selected;
        node.value = *selected;
        node.optionCount = model.count;
        node.scrollPosition = scroll;
        if (scroll && std::isfinite(*scroll)) node.scroll = *scroll;
        return &node;
    } catch (...) { builder->valid = false; return nullptr; }
}

bool tableGeometry(const Tree &a, const Node &item, const Tree &b, const Node &previous) {
    const auto &x = tableModel(a, item), &y = tableModel(b, previous);
    if (x.count != y.count || x.stretch != y.stretch) return false;
    for (uint32_t i = 0; i < x.count; ++i) {
        const auto &column = tableColumn(a, item, i);
        const auto &old = tableColumn(b, previous, i);
        if (column.width != old.width || column.resized != old.resized ||
            column.label != old.label || column.bytes != old.bytes) return false;
    }
    return true;
}
}

void Tree::swap(Tree &other) noexcept {
    nodes.swap(other.nodes);
    dividers.swap(other.dividers);
    scrubs.swap(other.scrubs);
    slots.swap(other.slots);
    shapes.swap(other.shapes);
    containerExtents.swap(other.containerExtents);
    splits.swap(other.splits);
    models.swap(other.models);
    treeReaders.swap(other.treeReaders);
    tables.swap(other.tables);
    tableColumns.swap(other.tableColumns);
    tabItems.swap(other.tabItems);
    tabStrips.swap(other.tabStrips);
    text.swap(other.text);
    editValues.swap(other.editValues);
    styleNames.swap(other.styleNames);
    tips.swap(other.tips);
    icons.swap(other.icons);
    stylesheet.swap(other.stylesheet);
    styleBase.swap(other.styleBase);
    std::swap(opening, other.opening);
    std::swap(palette, other.palette);
    std::swap(padding, other.padding);
}

bool describe(Tree &next, JuiView view, void *state) noexcept {
    if (!view)
        return false;
    try {
        next.nodes.clear();
        next.dividers.clear();
        next.scrubs.clear();
        next.slots.clear();
        next.shapes.clear();
        next.containerExtents.clear();
        next.splits.clear();
        next.models.clear();
        next.treeReaders.clear();
        next.tables.clear();
        next.tableColumns.clear();
        next.tabItems.clear();
        next.tabStrips.clear();
        next.text.clear();
        next.editValues.clear();
        next.styleNames.assign(1, '\0');
        next.tips.clear();
        next.icons.clear();
        next.stylesheet.clear();
        next.styleBase.clear();
        next.opening = {};
        next.palette = {};
        next.padding = defaultPadding;
        next.nodes.emplace_back();
        Build build{next};
        Scope scope(&build, state);
        view();
        activatedItem = submittedItem = none; // Consumed by this pass or not claimed.
        uint64_t virtualItems = 0;
        if (build.valid) for (const auto &node : next.nodes) {
            if (hasVirtualChildren(node.kind)) virtualItems += listAccessibleCount(next, node);
        }
        return build.valid && build.parent == 0 && virtualItems <= 16777216;
    } catch (...) {
        return false;
    }
}

static bool sameShapes(const Tree &next, const Node &a, const Tree &current, const Node &b) {
    const auto &x = next.slots[a.capacity], &y = current.slots[b.capacity];
    return x.shapeCount == y.shapeCount &&
           std::equal(next.shapes.begin() + x.shapeFirst, next.shapes.begin() + x.shapeFirst + x.shapeCount,
                      current.shapes.begin() + y.shapeFirst);
}
Change difference(const Tree &current, const Tree &next) noexcept {
    if (next.nodes.size() != current.nodes.size() || next.text != current.text ||
        next.padding != current.padding || next.containerExtents != current.containerExtents)
        return Change::layout;
    // The screen may have adjusted a borrowed split's preferred weights.
    if (!next.splits.empty() || !current.splits.empty()) return Change::layout;
    auto change = current.palette == next.palette && current.editValues == next.editValues ? Change::none : Change::paint;
    for (size_t i = 0; i < next.nodes.size(); ++i) {
        const auto &a = next.nodes[i];
        const auto &b = current.nodes[i];
        if (a.kind == Kind::tree && b.kind == Kind::tree) {
            const auto &x = next.treeReaders[a.capacity].style, &y = current.treeReaders[b.capacity].style;
            if (x.hover_rgba != y.hover_rgba || x.selected_rgba != y.selected_rgba ||
                x.detail_rgba != y.detail_rgba || x.selected_detail_rgba != y.selected_detail_rgba ||
                x.icon_size != y.icon_size || x.detail_size != y.detail_size || x.heading_size != y.heading_size)
                change = Change::paint;
        }
        if (a.kind == Kind::tabs && b.kind == Kind::tabs) {
            const auto &x = next.tabStrips[a.capacity], &y = current.tabStrips[b.capacity];
            if (a.optionCount != b.optionCount || x.flags != y.flags || bool(x.close) != bool(y.close)) return Change::layout;
            for (uint32_t n = 0; n < a.optionCount; ++n) {
                const auto &fresh = next.tabItems[a.options + n];
                const auto &old = current.tabItems[b.options + n];
                if (fresh.flags != old.flags || bool(fresh.iconBytes) != bool(old.iconBytes) ||
                    bool(fresh.glyphBytes) != bool(old.glyphBytes) || fresh.detailBytes != old.detailBytes)
                    return Change::layout;
                if (fresh.iconRgba != old.iconRgba || fresh.glyphRgba != old.glyphRgba ||
                    std::string_view(next.icons.data() + fresh.icon, fresh.iconBytes) !=
                        std::string_view(current.icons.data() + old.icon, old.iconBytes) ||
                    std::string_view(next.icons.data() + fresh.glyph, fresh.glyphBytes) !=
                        std::string_view(current.icons.data() + old.glyph, old.glyphBytes))
                    change = Change::paint;
            }
            if (a.value != b.value) change = Change::paint;
        }
        if (a.kind == Kind::divider && b.kind == Kind::divider) {
            const auto &x = next.dividers[a.capacity], &y = current.dividers[b.capacity];
            if (x.extent != y.extent || x.minimum != y.minimum || x.maximum != y.maximum ||
                x.reserve != y.reserve || x.flags != y.flags) return Change::layout;
        }
        if (a.kind == Kind::slot && b.kind == Kind::slot) {
            const auto &x = next.slots[a.capacity], &y = current.slots[b.capacity];
            if (!(x.size == y.size)) return Change::layout;
        }
        if (isList(a.kind) && a.kind == b.kind) {
            const auto &x = listModel(next, a), &y = listModel(current, b);
            if (x.count != y.count || x.row_height != y.row_height) return Change::layout;
            if (x.revision != y.revision || x.state != y.state || x.read != y.read || x.action != y.action ||
                x.flags != y.flags || x.horizontal_scroll != y.horizontal_scroll || x.content_width != y.content_width || a.value != b.value) change = Change::paint;
            if (a.kind == Kind::table) {
                if (!tableGeometry(next, a, current, b)) return Change::layout;
                const auto &u = tableModel(next, a), &v = tableModel(current, b);
                if (u.sorted != v.sorted || u.descending != v.descending || u.read != v.read || u.sort != v.sort)
                    change = Change::paint;
            }
            if (a.kind == Kind::tree && (next.treeReaders[a.capacity].read != current.treeReaders[b.capacity].read ||
                next.treeReaders[a.capacity].reorder != current.treeReaders[b.capacity].reorder ||
                current.treeReaders[b.capacity].target != none))
                change = Change::paint;
        }
        const bool longInput = Tree::longInput(a) && Tree::longInput(b);
        if (a.kind != b.kind || a.first != b.first || a.next != b.next ||
            a.label != b.label || a.length != b.length ||
            (a.kind == Kind::button && a.options != b.options) ||
            (a.iconLength != b.iconLength || a.iconOnly != b.iconOnly) ||
            (a.kind == Kind::container && a.capacity != b.capacity) ||
            (a.kind == Kind::slot && !sameShapes(next, a, current, b)) ||
            Tree::longInput(a) != Tree::longInput(b) || a.multiline != b.multiline ||
            (!longInput && ((!isList(a.kind) && a.kind != Kind::tabs && a.value != b.value) ||
                            a.valueLength != b.valueLength)) ||
            !sameLayout(a, b) || a.scrollPosition != b.scrollPosition ||
            (a.scrollPosition && a.scroll != b.scroll))
            return Change::layout;
        if (a.background != b.background || a.textColor != b.textColor ||
            a.hasBackground != b.hasBackground || a.hasTextColor != b.hasTextColor ||
            a.stateBackground != b.stateBackground || a.secret != b.secret || !samePaint(a, b) ||
            a.checked != b.checked || a.selected != b.selected || a.tone != b.tone || a.interactive() != b.interactive() ||
            (a.iconLength && next.iconOf(a) != current.iconOf(b)))
            change = Change::paint;
    }
    return change;
}

void reconcile(Tree &current, Tree &next, Change change) noexcept {
    if (change != Change::layout) {
        for (size_t i = 0; i < next.nodes.size(); ++i) {
            auto &a = next.nodes[i];
            const auto &b = current.nodes[i];
            if (a.kind == Kind::tree) {
                auto &fresh = next.treeReaders[a.capacity];
                const auto &old = current.treeReaders[b.capacity];
                if (listModel(next, a).revision == listModel(current, b).revision) fresh.hovered = old.hovered;
            }
            a.box = b.box;
            a.clip = b.clip;
            a.paintY = b.paintY;
            a.intrinsic = b.intrinsic;
            a.naturalWidth = b.naturalWidth;
            a.wrapWidth = b.wrapWidth;
            a.contentHeight = b.contentHeight;
            if (a.kind == Kind::tabs) for (uint32_t n = 0; n < a.optionCount; ++n) {
                auto &fresh = next.tabItems[a.options + n];
                const auto &old = current.tabItems[b.options + n];
                fresh.width = old.width;
                fresh.labelWidth = old.labelWidth;
            }
            if (!a.scrollPosition)
                a.scroll = b.scroll;
        }
    }
    current.swap(next);
}

void invoke(JuiClick click, void *state, uintptr_t tag) noexcept {
    if (!click)
        return;
    const auto previousTag = eventTag;
    eventTag = tag;
    try {
        Scope scope(nullptr, state);
        click();
    } catch (...) {
        // The window can still publish a value the handler already changed.
    }
    eventTag = previousTag;
}

void invokeList(const JuiListModel &model, uint32_t row, uint32_t action, void *state, uintptr_t tag) noexcept {
    if (!model.action) return;
    const auto previousTag = eventTag; eventTag = tag;
    try { Scope scope(nullptr, state); model.action(model.state, row, action); } catch (...) {}
    eventTag = previousTag;
}
void invokeTableSort(decltype(JuiTableModel::sort) sort, void *model, uint32_t column,
                     bool descending, void *state, uintptr_t tag) noexcept {
    const auto previousTag = eventTag;
    eventTag = tag;
    try { Scope scope(nullptr, state); sort(model, column, descending); } catch (...) {}
    eventTag = previousTag;
}
void invokeTabClose(const TabStrip &strip, uint32_t tab, void *state, uintptr_t tag) noexcept {
    const auto previousTag = eventTag;
    eventTag = tag;
    try { Scope scope(nullptr, state); strip.close(strip.state, tab); } catch (...) {}
    eventTag = previousTag;
}
void invokeTabMove(const TabStrip &strip, uint32_t tab, uint32_t destination, void *state, uintptr_t tag) noexcept {
    const auto previousTag = eventTag;
    eventTag = tag;
    try { Scope scope(nullptr, state); strip.move(strip.state, tab, destination); } catch (...) {}
    eventTag = previousTag;
}
Font fontFor(Kind kind) noexcept {
    switch (kind) {
    case Kind::title: return {20, 600, Family::ui};
    case Kind::section: return {13, 600, Family::ui};
    case Kind::button: case Kind::input: case Kind::choice: case Kind::tabs: return {15, 400, Family::ui};
    case Kind::value: return {28, 600, Family::ui};
    case Kind::code: return {14, 400, Family::mono};
    default: return {16, 400, Family::ui};
    }
}
Font fontOf(const Node &node) noexcept {
    auto font = fontFor(node.kind);
    if (node.fontSize > 0) font.size = node.fontSize;
    if (node.fontWeight) font.weight = node.fontWeight;
    if (node.fontFamily != Family::standard) font.family = node.fontFamily;
    return font;
}
const FixedExtent *fixedExtent(const Tree &tree, const Node &node) noexcept {
    if (node.kind == Kind::slot) {
        const auto &size = tree.slots[node.capacity].size;
        return size.extent >= 0 ? &size : nullptr;
    }
    if (node.kind == Kind::container && node.capacity)
        return &tree.containerExtents[node.capacity - 1];
    return nullptr;
}

float boundedExtent(float wanted, float minimum, float reserve, float room) noexcept {
    const float limit = room - reserve;
    return std::max(0.f, std::min(wanted, std::max(std::min(minimum, room), limit)));
}

float dividerExtent(const Divider &divider, float room) noexcept {
    const float stored = std::isfinite(*divider.extent) ? *divider.extent : divider.minimum;
    // A collapsible neighbor stays closed at 0 whatever its minimum.
    if ((divider.flags & JUI_DIVIDER_COLLAPSIBLE) && stored <= 0) return 0;
    const float upper = divider.maximum > 0 ? divider.maximum : stored;
    const float wanted = std::clamp(stored, divider.minimum, std::max(divider.minimum, upper));
    // Shrink below the minimum only when the window itself has no room.
    return boundedExtent(wanted, divider.minimum, divider.reserve, room);
}

const SplitGroup *splitGroup(const Tree &tree, const Node &node) noexcept {
    return node.kind == Kind::container && node.options ? &tree.splits[node.options - 1] : nullptr;
}

bool dividerHorizontal(const Tree &tree, const Node &divider) noexcept {
    return divider.parent < tree.nodes.size() && tree.nodes[divider.parent].flow != Flow::row;
}

// The sibling whose size the divider owns, or none at the edge of its group.
Index dividerTarget(const Tree &tree, Index index) noexcept {
    const auto &node = tree.nodes[index];
    if (tree.dividers[node.capacity].flags & JUI_DIVIDER_AFTER) return node.next;
    if (node.parent >= tree.nodes.size()) return none;
    for (auto child = tree.nodes[node.parent].first; child != none; child = tree.nodes[child].next)
        if (tree.nodes[child].next == index) return child;
    return none;
}

void noteActivation(Index item) noexcept { activatedItem = item; }
void noteSubmit(Index input) noexcept { submittedItem = input; }
bool takeActivationReport() noexcept { return std::exchange(activationReported, false); }

bool activate(const Node &node, void *state) noexcept {
    if (!node.interactive() || node.kind == Kind::input)
        return false;
    const auto click = node.click;
    if (node.binding)
        *node.binding = !*node.binding;
    invoke(click, state, node.tag);
    return true;
}
}

using namespace jui;
static void styleName(const char *name, bool classes);
// The optional trailing class list of every control.
static void classesOf(Index at, const char *classes) {
    if (at != none && classes && *classes) styleName(classes, true);
}
void jui_title(const char *text, const char *classes) { classesOf(append(Kind::title, text), classes); }
void jui_text(const char *text, const char *classes) { classesOf(append(Kind::text, text), classes); }
void jui_code(const char *text, const char *classes) { classesOf(append(Kind::code, text), classes); }
void jui_value(const char *text, const char *classes) { classesOf(append(Kind::value, text), classes); }
bool jui_button(const char *label, const char *classes) {
    const auto at = append(Kind::button, label, pressed);
    classesOf(at, classes);
    return report(at);
}
void jui_button_callback(const char *label, JuiClick on_click) { append(Kind::button, label, on_click); }
void jui_split_button(const char *label, JuiClick primary, const char *menuName, JuiClick menu) {
    jui_container(nullptr);
    if (!builder || !builder->valid) return;
    auto &row = builder->tree.nodes[builder->parent];
    row.flow = Flow::row;
    row.explicitStyle |= layoutProperty;
    jui_button_callback(label, primary);
    jui_fill();
    jui_enabled(primary != nullptr);
    jui_button_callback(menuName, menu);
    // Keep the full name for accessibility. Layout and paint use the chevron.
    if (auto *node = last()) node->options = Node::menuChevron;
    jui_width(28.f);
    jui_tooltip(menuName);
    jui_enabled(menu != nullptr);
    jui_end();
    jui_gap(1.f);
}
bool jui_checkbox(const char *label, bool *checked, const char *classes) {
    const auto index = append(Kind::checkbox, label);
    if (index != none) {
        auto &node = builder->tree.nodes[index];
        node.binding = checked;
        node.checked = checked && *checked;
        classesOf(index, classes);
    }
    return report(index);
}
static Index declareInput(const char *placeholder, char *text, size_t capacity, bool secret, bool multiline = false) {
    const auto index = append(Kind::input, placeholder);
    if (index == none)
        return none;
    auto &build = *builder;
    auto &node = build.tree.nodes[index];
    if (!text || !capacity) {
        build.valid = false;
        return none;
    }
    size_t length = 0;
    const size_t supported = std::min(capacity, size_t(JUI_INPUT_MAX_BYTES) + 1);
    while (length < supported && text[length])
        ++length;
    const bool extended = supported > maxLabel || multiline;
    auto &values = extended ? build.tree.editValues : build.tree.text;
    const auto budget = extended ? size_t(JUI_INPUT_MAX_BYTES) + maxNodes : maxText;
    if (length == supported || length + 1 > budget - values.size()) {
        build.valid = false;
        return none;
    }
    try {
        node.input = text;
        node.multiline = multiline;
        node.capacity = uint32_t(supported);
        node.value = uint32_t(values.size());
        node.inputBytes = uint32_t(length);
        node.secret = secret;
        if (secret) {
            // Store only the visible mask in layout and paint data.
            const auto scalars = std::count_if(text, text + length,
                [](unsigned char byte) { return (byte & 0xc0) != 0x80; });
            node.valueLength = uint32_t(scalars);
            values.append(size_t(scalars), '*');
            values.push_back('\0');
        } else {
            node.valueLength = uint32_t(length);
            values.append(text, length + 1);
        }
    } catch (...) {
        build.valid = false;
        return none;
    }
    return index;
}
static bool reportInput(Index at, const char *classes) {
    if (at == none) return false;
    builder->tree.nodes[at].submit = pressed; // Enter reaches jui_submitted.
    classesOf(at, classes);
    return report(at);
}
bool jui_input(const char *placeholder, char *text, size_t capacity, const char *classes) {
    return reportInput(declareInput(placeholder, text, capacity, false), classes);
}
bool jui_submitted(void) {
    if (!builder || builder->previous == none || builder->previous != submittedItem) return false;
    submittedItem = none;
    activationReported = true;
    return true;
}
bool jui_password(const char *placeholder, char *text, size_t capacity, const char *classes) {
    return reportInput(declareInput(placeholder, text, capacity, true), classes);
}
void jui_input_secret(const char *placeholder, char *text, size_t capacity) {
    declareInput(placeholder, text, capacity, true);
}
bool jui_text_area(const char *label, char *text, size_t capacity, const char *classes) {
    const auto at = declareInput(label, text, capacity, false, true);
    classesOf(at, classes);
    return report(at);
}
void jui_on_change(JuiClick changed) {
    if (auto *node = last(); node && node->kind == Kind::divider)
        builder->tree.dividers[node->capacity].changed = changed;
    else if (node && (node->kind == Kind::checkbox || node->kind == Kind::input ||
                                     node->kind == Kind::choice || node->kind == Kind::tabs))
        node->click = changed;
    else if (builder)
        builder->valid = false;
}
void jui_on_submit(JuiClick submitted) {
    if (auto *node = last(); node && node->kind == Kind::input)
        node->submit = submitted;
    else if (builder)
        builder->valid = false;
}

bool jui_choice(const char *label, const char *const *options, uint32_t count, uint32_t *selected,
                const char *classes) {
    const auto index = append(Kind::choice, label);
    if (index == none) return false;
    auto &build = *builder;
    // JUI_NO_SELECTION is a valid state: the control shows its label as a
    // placeholder until the user picks an option (a value no option matches).
    if (!options || !selected || !count || count > 256 || (*selected >= count && *selected != JUI_NO_SELECTION)) {
        build.valid = false; return false;
    }
    classesOf(index, classes);
    try {
        auto &node = build.tree.nodes[index];
        node.choice = selected;
        node.options = uint32_t(build.tree.text.size());
        node.optionCount = count;
        // One packed label pool also serves the popup; no per-option objects.
        for (uint32_t i = 0; i < count; ++i) {
            const auto length = options[i] ? strnlen(options[i], maxLabel) : maxLabel;
            if (length >= maxLabel || build.tree.text.size() + length + 1 > maxText) { build.valid = false; return false; }
            if (i == *selected) { node.value = uint32_t(build.tree.text.size()); node.valueLength = uint32_t(length); }
            build.tree.text.append(options[i], length + 1);
        }
    } catch (...) { build.valid = false; return false; }
    return report(index);
}
void jui_choice_model(const char *label, const JuiListModel *model, uint32_t *selected) {
    const auto index = append(Kind::choice, label);
    if (index == none) return;
    auto &build = *builder;
    if (!model || model->size < sizeof(*model) || model->abi_version != JUI_ABI_VERSION ||
        !model->read || !model->count || model->count > 4194304 || !selected || *selected >= model->count) {
        build.valid = false;
        return;
    }
    try {
        JuiListRow row{};
        if (!model->read(model->state, *selected, &row) || !row.text || row.bytes >= maxLabel ||
            build.tree.text.size() + row.bytes + 1 > maxText) { build.valid = false; return; }
        auto &node = build.tree.nodes[index];
        node.choice = selected;
        node.capacity = 1; // A choice with a borrowed row model.
        node.options = uint32_t(build.tree.models.size());
        node.optionCount = model->count;
        node.value = uint32_t(build.tree.text.size());
        node.valueLength = row.bytes;
        build.tree.text.append(row.text, row.bytes);
        build.tree.text.push_back('\0');
        build.tree.models.push_back(*model);
    } catch (...) { build.valid = false; }
}

void jui_searchable_choice(const char *label, const char *const *options, uint32_t count, uint32_t *selected) {
    const JuiListModel model{sizeof(model), JUI_ABI_VERSION, count, 0, 0,
        const_cast<void *>(static_cast<const void *>(options)),
        [](void *state, uint32_t row, JuiListRow *out) -> int {
            const auto *labels = static_cast<const char *const *>(state);
            if (!labels || !labels[row]) return 0;
            auto bytes = strnlen(labels[row], maxLabel);
            if (bytes == maxLabel) {
                --bytes;
                while (bytes && (uint8_t(labels[row][bytes]) & 0xc0) == 0x80) --bytes;
            }
            *out = {labels[row], uint32_t(bytes), 0};
            return 1;
        }};
    jui_choice_model(label, &model, selected);
}

void jui_list(const char *label, const JuiListModel *model, uint32_t *selected, float *scroll) {
    if (!builder) return;
    if (!model || model->size < sizeof(*model) || model->abi_version != JUI_ABI_VERSION || !model->read ||
        !std::isfinite(model->content_width) || model->content_width < 0 || model->content_width > 65536 ||
        (model->flags & ~(JUI_LIST_MONOSPACE | JUI_LIST_MENU))) {
        builder->valid = false;
        return;
    }
    appendList(Kind::list, label, *model, selected, scroll);
}

void jui_tree(const char *label, const JuiTreeModel *model, uint32_t *selected, float *scroll) {
    if (!builder || !builder->valid) return;
    if (!model || model->size < offsetof(JuiTreeModel, reorder) || model->abi_version != JUI_ABI_VERSION || !model->read) {
        builder->valid = false;
        return;
    }
    // Keep the same virtual viewport, scroll and selection state as a list.
    const JuiListModel list{sizeof(list), JUI_ABI_VERSION, model->count, model->row_height,
        model->revision, model->state, nullptr, model->action, 0, nullptr, 0};
    if (auto *node = appendList(Kind::tree, label, list, selected, scroll)) {
        try {
            auto &readers = builder->tree.treeReaders;
            node->capacity = uint32_t(readers.size());
            TreeRows rows{};
            rows.read = model->read;
            if (model->size >= offsetof(JuiTreeModel, style)) rows.reorder = model->reorder;
            if (model->size >= sizeof(*model)) {
                if (model->style) rows.style = *model->style;
                rows.type = model->type_ahead;
            }
            readers.push_back(rows);
        } catch (...) { builder->valid = false; }
    }
}

bool jui_tabs(const char *label, const JuiTabItem *items, uint32_t count,
              uint32_t *selected, const JuiTabsOptions *options) {
    const auto index = append(Kind::tabs, label);
    if (index == none) return false;
    if (!selected || (count && !items) || count > 256 ||
        (*selected != JUI_NO_SELECTION && *selected >= count) ||
        (options && (options->size < offsetof(JuiTabsOptions, decorations) ||
            options->abi_version != JUI_ABI_VERSION ||
            (options->flags & ~(JUI_TABS_OVERFLOW | JUI_TABS_COMPACT))))) {
        builder->valid = false;
        return false;
    }
    try {
        auto &tree = builder->tree;
        auto &node = tree.nodes[index];
        node.choice = selected;
        node.value = *selected;
        node.options = uint32_t(tree.tabItems.size());
        node.optionCount = count;
        node.capacity = uint32_t(tree.tabStrips.size());
        const bool decorated = options && options->size >= sizeof(*options);
        tree.tabStrips.push_back(options ? TabStrip{options->close, options->state, options->flags,
            decorated ? options->move : nullptr} : TabStrip{});
        const auto addText = [&](const char *value, uint32_t &offset, uint32_t &bytes) {
            if (!value) return true;
            const auto length = strnlen(value, maxLabel);
            if (length >= maxLabel || tree.text.size() + length > maxText) return false;
            offset = uint32_t(tree.text.size());
            bytes = uint32_t(length);
            tree.text.append(value, length);
            return true;
        };
        const auto addIcon = [&](const char *value, uint32_t length, uint32_t &offset, uint32_t &bytes) {
            if (!length) return true;
            if (!value || length > JUI_LIST_ICON_MAX_BYTES || tree.icons.size() + length > maxText) return false;
            offset = uint32_t(tree.icons.size());
            bytes = length;
            tree.icons.append(value, length);
            return true;
        };
        for (uint32_t i = 0; i < count; ++i) {
            const auto length = items[i].label ? strnlen(items[i].label, maxLabel) : maxLabel;
            if (length >= maxLabel || tree.text.size() + length + 1 > maxText ||
                (items[i].flags & ~(JUI_TAB_DISABLED | JUI_TAB_CLOSABLE))) {
                builder->valid = false;
                return false;
            }
            TabItem tab{uint32_t(tree.text.size()), uint32_t(length), items[i].flags};
            tree.text.append(items[i].label, length + 1);
            if (decorated && options->decorations) {
                const auto &item = options->decorations[i];
                if (!addIcon(item.icon, item.icon_bytes, tab.icon, tab.iconBytes) ||
                    !addIcon(item.glyph, item.glyph_bytes, tab.glyph, tab.glyphBytes) ||
                    !addText(item.detail, tab.detail, tab.detailBytes) ||
                    !addText(item.state, tab.state, tab.stateBytes)) {
                    builder->valid = false;
                    return false;
                }
                tab.iconRgba = item.icon_rgba;
                tab.glyphRgba = item.glyph_rgba;
            }
            tree.tabItems.push_back(tab);
        }
    } catch (...) { builder->valid = false; return false; }
    return report(index);
}

void jui_scrub(JuiScrubChange change, void *state) {
    auto *node = last();
    if (!node || node->kind != Kind::text || !change) {
        if (builder) builder->valid = false;
        return;
    }
    try {
        builder->tree.scrubs.push_back({change, state});
        node->scrub = uint32_t(builder->tree.scrubs.size());
    } catch (...) { builder->valid = false; }
}

void jui_divider(const char *label, const JuiDivider *divider, JuiClick reset) {
    const auto index = append(Kind::divider, label, reset);
    if (index == none) return;
    if (!divider || divider->size < sizeof(*divider) || divider->abi_version != JUI_ABI_VERSION ||
        !divider->extent || (divider->flags & ~uint32_t(JUI_DIVIDER_AFTER | JUI_DIVIDER_BATCHED | JUI_DIVIDER_COLLAPSIBLE)) ||
        !std::isfinite(divider->minimum) || !std::isfinite(divider->maximum) || !std::isfinite(divider->reserve) ||
        divider->minimum < 0 || divider->reserve < 0 ||
        (divider->maximum > 0 && divider->maximum < divider->minimum)) {
        builder->valid = false;
        return;
    }
    try {
        auto &tree = builder->tree;
        tree.nodes[index].capacity = uint32_t(tree.dividers.size());
        tree.dividers.push_back({divider->extent, divider->minimum, divider->maximum, divider->reserve,
                                 divider->flags, nullptr});
    } catch (...) { builder->valid = false; }
}

void jui_divider_gesture(JuiClick begin, JuiClick end) {
    auto *node = last();
    if (!node || node->kind != Kind::divider) return;
    auto &divider = builder->tree.dividers[node->capacity];
    divider.gestureBegin = begin;
    divider.gestureEnd = end;
}

void jui_slot(void *childWindow, JuiSlotPlace place) {
    const auto index = append(Kind::slot);
    if (index == none) return;
    try {
        auto &tree = builder->tree;
        tree.nodes[index].capacity = uint32_t(tree.slots.size());
        tree.slots.push_back({childWindow, place});
    } catch (...) { builder->valid = false; }
}

static bool validExtent(float extent, float minimum, float reserve) noexcept {
    return dimension(extent, true) && dimension(minimum, true) && dimension(reserve, true) &&
           minimum <= extent;
}

// ---- jui_draw -----------------------------------------------------------
thread_local Index openDrawing = none; // The open jui_draw area; shapes go there.
void jui_draw_begin(float width, float height, const char *classes) {
    if (!builder || !builder->valid) return;
    if (!dimension(width) || !dimension(height) || width <= 0 || height <= 0) { builder->valid = false; return; }
    const auto parentFlow = builder->tree.nodes[builder->parent].flow;
    jui_slot(nullptr, nullptr);
    auto *node = last();
    if (!node || node->kind != Kind::slot) return;
    node->width = width;
    node->controlHeight = height;
    node->explicitStyle |= widthProperty | heightProperty;
    auto &slot = builder->tree.slots[node->capacity];
    const float extent = parentFlow == Flow::row ? width : height;
    slot.size = {extent, extent, 0};
    slot.shapeFirst = uint32_t(builder->tree.shapes.size());
    openDrawing = builder->previous;
    classesOf(openDrawing, classes);
}
void jui_draw_end(void) { openDrawing = none; }
static void shape(float x, float y, float w, float h, float radius, float stroke, uint32_t top, uint32_t bottom) {
    if (!builder || !builder->valid || openDrawing == none || openDrawing >= builder->tree.nodes.size()) return;
    if (!(w > 0 && h > 0) || !std::isfinite(x + y + w + h + radius + stroke)) return;
    try {
        auto &tree = builder->tree;
        auto &slot = tree.slots[tree.nodes[openDrawing].capacity];
        if (slot.shapeCount >= 65536) return;
        tree.shapes.push_back({x, y, w, h, std::max(0.f, radius), std::max(0.f, stroke), top, bottom});
        ++slot.shapeCount;
    } catch (...) { builder->valid = false; }
}
void jui_rect(float x, float y, float w, float h, uint32_t color) { shape(x, y, w, h, 0, 0, color, color); }
void jui_round_rect(float x, float y, float w, float h, float radius, uint32_t color) {
    shape(x, y, w, h, radius, 0, color, color);
}
void jui_circle(float cx, float cy, float r, uint32_t color) { shape(cx - r, cy - r, 2 * r, 2 * r, r, 0, color, color); }
void jui_ring(float cx, float cy, float r, float width, uint32_t color) {
    shape(cx - r, cy - r, 2 * r, 2 * r, r, width, color, color);
}
void jui_outline(float x, float y, float w, float h, float radius, float width, uint32_t color) {
    shape(x, y, w, h, radius, width, color, color);
}
void jui_gradient(float x, float y, float w, float h, float radius, uint32_t top, uint32_t bottom) {
    shape(x, y, w, h, radius, 0, top, bottom);
}
void jui_line(float x1, float y1, float x2, float y2, float width, uint32_t color) {
    // Straight lines as a row of round dots: exact for horizontal and
    // vertical lines, smooth enough for charts and sketches at any angle.
    const float dx = x2 - x1, dy = y2 - y1, length = std::sqrt(dx * dx + dy * dy);
    const float half = std::max(.5f, width * .5f);
    if (dx == 0 || dy == 0) {
        shape(std::min(x1, x2) - (dx == 0 ? half : 0), std::min(y1, y2) - (dy == 0 ? half : 0),
              dx == 0 ? 2 * half : std::abs(dx), dy == 0 ? 2 * half : std::abs(dy), half, 0, color, color);
        return;
    }
    const int steps = std::clamp(int(length / std::max(.75f, half * .5f)), 1, 4096);
    for (int i = 0; i <= steps; ++i) {
        const float t = float(i) / float(steps);
        shape(x1 + dx * t - half, y1 + dy * t - half, 2 * half, 2 * half, half, 0, color, color);
    }
}

void jui_slot_extent(float extent, float minimum, float reserve) {
    if (auto *node = last()) {
        if (node->kind != Kind::slot || !validExtent(extent, minimum, reserve)) {
            builder->valid = false;
            return;
        }
        builder->tree.slots[node->capacity].size = {extent, minimum, reserve};
    }
}

void jui_container_extent(float extent, float minimum, float reserve) {
    if (auto *node = last()) {
        if (node->kind != Kind::container || !validExtent(extent, minimum, reserve)) {
            builder->valid = false;
            return;
        }
        try {
            auto &extents = builder->tree.containerExtents;
            if (!node->capacity) {
                extents.push_back({});
                node->capacity = uint32_t(extents.size());
            }
            extents[node->capacity - 1] = {extent, minimum, reserve};
        } catch (...) { builder->valid = false; }
    }
}

void jui_table(const char *label, const JuiTableModel *model, uint32_t *selected, float *scroll) {
    if (!builder || !builder->valid) return;
    if (!model || model->size < sizeof(*model) || model->abi_version != JUI_ABI_VERSION ||
        !model->read || !model->columns || !model->column_count || model->column_count > maxColumns ||
        (model->stretch_column != JUI_NO_SELECTION && model->stretch_column >= model->column_count) ||
        (model->sorted_column != JUI_NO_SELECTION && model->sorted_column >= model->column_count)) {
        builder->valid = false;
        return;
    }
    const JuiListModel list{sizeof(list), JUI_ABI_VERSION, model->count, model->row_height,
        model->revision, model->state, nullptr, model->action, 0, model->horizontal_scroll, 0};
    auto *node = appendList(Kind::table, label, list, selected, scroll);
    if (!node) return;
    try {
        auto &tree = builder->tree;
        const auto first = uint32_t(tree.tableColumns.size());
        float total = 0;
        for (uint32_t i = 0; i < model->column_count; ++i) {
            const auto &column = model->columns[i];
            const auto width = column.resized ? *column.resized : column.width;
            const auto length = column.label ? strnlen(column.label, maxLabel) : maxLabel;
            if (length >= maxLabel || tree.text.size() + length + 1 > maxText ||
                !std::isfinite(width) || width < 24 || width > 8192 || total + width > 65536) {
                builder->valid = false;
                return;
            }
            tree.tableColumns.push_back({uint32_t(tree.text.size()), uint32_t(length), total, width, column.resized});
            tree.text.append(column.label, length + 1);
            total += width;
        }
        node->capacity = uint32_t(tree.tables.size());
        tree.tables.push_back({first, model->column_count, model->sorted_column,
            model->stretch_column, model->descending, model->read, model->sort});
        tree.models[node->options].content_width = total;
    } catch (...) { builder->valid = false; }
}
void jui_enabled(bool enabled) { if (auto *node = last()) node->enabled = enabled; }
void jui_tag(uintptr_t tag) { if (auto *node = last()) node->tag = tag; }
uintptr_t jui_event_tag(void) { return eventTag; }
void jui_section(const char *title, JuiView contents) { group(Kind::section, title, 1, contents); }
void jui_row(JuiView contents) { group(Kind::row, nullptr, 1, contents); }
void jui_column(JuiView contents) { group(Kind::column, nullptr, 1, contents); }
void jui::centeredStack(JuiView contents) {
    group(Kind::container, nullptr, 1, contents);
    if (auto *node = last()) {
        node->flow = Flow::stack;
        node->items = Items::center;
        node->explicitStyle |= layoutProperty | itemsProperty;
    }
}
void jui::markChoiceOption() {
    if (auto *node = last(); node && node->kind == Kind::button) node->options = Node::choiceOption;
}
void jui_scroll(JuiView contents) { group(Kind::scroll, nullptr, 1, contents); }
void jui_grid(uint32_t columns, JuiView contents) { group(Kind::grid, nullptr, columns, contents); }
void jui_span(uint32_t columns) {
    if (auto *node = last()) {
        const auto &parent = builder->tree.nodes[builder->parent];
        if (parent.kind == Kind::grid && columns && columns <= parent.columns) {
            node->span = uint8_t(columns);
            node->explicitStyle |= spanProperty;
        } else
            builder->valid = false;
    }
}
void *jui_state(void) { return userState; }

void jui_window_size(float width, float height) {
    if (!builder)
        return;
    if (builder->depth || !dimension(width) || !dimension(height))
        builder->valid = false;
    else
        builder->tree.opening = {width, height};
}

void jui_theme(const JuiTheme *theme) {
    if (builder && (builder->depth || !applyTheme(theme, builder->tree.palette)))
        builder->valid = false;
}

void jui_window_padding(float padding) {
    if (!builder)
        return;
    if (builder->depth || !dimension(padding, true))
        builder->valid = false;
    else
        builder->tree.padding = padding;
}

void jui_width(float width) {
    if (auto *node = last()) {
        if (dimension(width)) {
            node->width = width;
            node->explicitStyle |= widthProperty;
        } else
            builder->valid = false;
    }
}

void jui_height(float height) {
    if (auto *node = last()) {
        if (dimension(height) && !isGroup(node->kind)) {
            node->controlHeight = height;
            node->explicitStyle |= heightProperty;
        } else
            builder->valid = false;
    }
}

void jui_gap(float gap) {
    if (auto *node = last()) {
        if (dimension(gap, true) && isGroup(node->kind)) {
            node->gap = gap;
            node->explicitStyle |= gapProperty;
        } else
            builder->valid = false;
    }
}

void jui_fill(void) {
    if (auto *node = last()) {
        node->fill = true;
        node->explicitStyle |= fillProperty;
    }
}

void jui_align_right(void) {
    if (auto *node = last(); node && node->kind == Kind::row) {
        node->alignEnd = true;
        node->explicitStyle |= alignProperty;
    } else if (builder)
        builder->valid = false;
}

void jui_selected(bool selected) {
    if (auto *node = last(); node && node->kind == Kind::button)
        node->selected = selected;
    else if (builder)
        builder->valid = false;
}

void jui_scroll_position(float *position) {
    if (auto *node = last(); node && node->kind == Kind::scroll) {
        node->scrollPosition = position;
        if (position && std::isfinite(*position))
            node->scroll = *position;
    } else if (builder) {
        builder->valid = false;
    }
}

void jui_background(const char *color) {
    if (auto *node = last()) {
        node->explicitStyle |= backgroundProperty;
        node->background = 0;
        node->hasBackground = color != nullptr;
        if (color && !parseColor(color, node->background))
            builder->valid = false;
    }
}

void jui_text_color(const char *color) {
    if (auto *node = last()) {
        node->explicitStyle |= textProperty;
        node->textColor = 0;
        node->hasTextColor = color != nullptr;
        if ((isGroup(node->kind) && node->kind != Kind::section) ||
            (color && !parseColor(color, node->textColor)))
            builder->valid = false;
    }
}

// Metadata is copied into a bounded pool, never borrowed from application code.
static void styleName(const char *name, bool classes) {
    auto *node = last();
    if (!node)
        return;
    const auto length = name ? strnlen(name, 512) : 0;
    if (length == 512 || !jui::validStyleNames({name ? name : "", length}, classes) ||
        builder->tree.styleNames.size() + length + 1 > maxText) {
        builder->valid = false;
        return;
    }
    try {
        auto &pool = builder->tree.styleNames;
        const auto offset = uint32_t(pool.size());
        pool.append(name ? name : "", length);
        pool.push_back('\0');
        (classes ? node->classes : node->styleId) = offset;
        // `disabled` in a class list also disables the control, as the HTML
        // attribute does; JSS still matches it as a class and as :disabled.
        if (classes) {
            for (std::string_view rest(name, length); !rest.empty();) {
                const auto space = rest.find(' ');
                const auto word = rest.substr(0, space);
                if (word == "disabled") node->enabled = false;
                // A few words give the built-in look a meaning without any JSS.
                else if (word == "primary") node->tone = 1;
                else if (word == "danger") node->tone = 2;
                else if (word == "muted") node->tone = 3;
                else if (word == "success") node->tone = 4;
                else if (word == "grow") node->fill = true; // Take the free space of its row or column.
                if (space == std::string_view::npos) break;
                rest.remove_prefix(space + 1);
            }
        }
    } catch (...) { builder->valid = false; }
}

void jui_container(const char *classes) {
    if (!builder || !builder->valid) return;
    if (builder->depth == maxDepth) {
        builder->valid = false;
        return;
    }
    const auto at = append(Kind::container);
    if (at == none) return;
    if (classes && *classes) styleName(classes, true);
    builder->parent = at;
    builder->previous = none;
    ++builder->depth;
}

void jui_split_container(const char *classes, bool row, JuiSplitItem *items, size_t count, int32_t gap) {
    if (!builder || !builder->valid) return;
    if (!items || !count || count > maxNodes / 2 || gap < 0 || gap > 8192) {
        builder->valid = false;
        return;
    }
    jui_container(classes);
    if (!builder->valid) return;
    try {
        auto &tree = builder->tree;
        auto &node = tree.nodes[builder->parent];
        tree.splits.push_back({items, count, gap});
        node.options = uint32_t(tree.splits.size());
        node.flow = row ? Flow::row : Flow::column;
        node.explicitStyle |= layoutProperty | gapProperty;
        node.gap = 0; // The dividers supply the gaps.
    } catch (...) { builder->valid = false; }
}

void jui_split_divider(const char *label) {
    if (!builder || !builder->valid) return;
    if (!splitGroup(builder->tree, builder->tree.nodes[builder->parent])) {
        builder->valid = false;
        return;
    }
    const auto index = append(Kind::divider, label);
    if (index == none) return;
    try {
        auto &tree = builder->tree;
        tree.nodes[index].capacity = uint32_t(tree.dividers.size());
        tree.dividers.push_back({});
    } catch (...) { builder->valid = false; }
}

// Groups opened here close with jui_end, so braces can show their extent:
//   jui_row("toolbar") { ... }
static void beginGroup(Kind kind, Flow flow, uint32_t columns, const char *title, const char *classes) {
    if (!builder || !builder->valid) return;
    if (builder->depth == maxDepth || columns == 0 || columns > maxColumns) {
        builder->valid = false;
        return;
    }
    const auto at = append(kind, title);
    if (at == none) return;
    auto &node = builder->tree.nodes[at];
    node.paired = true;
    if (kind == Kind::container) {
        node.flow = flow;
        node.explicitStyle |= layoutProperty;
        if (flow == Flow::grid) {
            node.columns = uint8_t(columns);
            node.explicitStyle |= columnsProperty;
        }
    }
    classesOf(at, classes);
    builder->parent = at;
    builder->previous = none;
    ++builder->depth;
}
void jui_row_begin(const char *classes) { beginGroup(Kind::container, Flow::row, 1, nullptr, classes); }
void jui_column_begin(const char *classes) { beginGroup(Kind::container, Flow::column, 1, nullptr, classes); }
void jui_grid_begin(uint32_t columns, const char *classes) { beginGroup(Kind::container, Flow::grid, columns, nullptr, classes); }
void jui_stack_begin(const char *classes) { beginGroup(Kind::container, Flow::stack, 1, nullptr, classes); }
void jui_scroll_begin(const char *classes) { beginGroup(Kind::scroll, Flow::column, 1, nullptr, classes); }
void jui_section_begin(const char *title, const char *classes) { beginGroup(Kind::section, Flow::column, 1, title, classes); }

// Printf-style text. jui_format's result lives until the screen is declared
// again, so it can label any control.
const char *jui_format(const char *format, ...) {
    thread_local std::string pool[16];
    thread_local unsigned next = 0;
    auto &out = pool[next++ % 16];
    if (!format) return "";
    va_list args;
    va_start(args, format);
    va_list copy;
    va_copy(copy, args);
    const int length = std::vsnprintf(nullptr, 0, format, copy);
    va_end(copy);
    if (length < 0) { va_end(args); return ""; }
    try {
        out.resize(size_t(length) + 1);
        std::vsnprintf(out.data(), out.size(), format, args);
        out.resize(size_t(length));
    } catch (...) { out.clear(); }
    va_end(args);
    return out.c_str();
}
void jui_textf(const char *format, ...) {
    char small[512];
    va_list args;
    va_start(args, format);
    va_list copy;
    va_copy(copy, args);
    const int length = format ? std::vsnprintf(small, sizeof small, format, args) : -1;
    va_end(args);
    if (length < 0) { va_end(copy); if (builder) builder->valid = false; return; }
    if (size_t(length) < sizeof small) { va_end(copy); append(Kind::text, small); return; }
    try {
        std::string text(size_t(length) + 1, '\0');
        std::vsnprintf(text.data(), text.size(), format, copy);
        append(Kind::text, text.c_str());
    } catch (...) { if (builder) builder->valid = false; }
    va_end(copy);
}

void jui_end(void) {
    if (!builder || !builder->valid) return;
    const auto at = builder->parent;
    const auto &node = builder->tree.nodes[at];
    // A paired end can only pop its own container, never the implicit root
    // or a surrounding callback-owned section, scroll, row or grid.
    if (node.kind != Kind::container && !node.paired) {
        builder->valid = false;
        return;
    }
    if (const auto *split = splitGroup(builder->tree, node)) {
        size_t count = 0;
        for (auto id = node.first; id != none; id = builder->tree.nodes[id].next, ++count) {
            const auto &child = builder->tree.nodes[id];
            const bool divider = child.kind == Kind::divider;
            if (divider != bool(count % 2) || (divider && builder->tree.dividers[child.capacity].extent)) {
                builder->valid = false;
                return;
            }
            if (divider) builder->tree.dividers[child.capacity].boundary = uint32_t(count / 2 + 1);
        }
        if (count != split->count * 2 - 1) {
            builder->valid = false;
            return;
        }
    }
    builder->parent = node.parent;
    builder->previous = at;
    --builder->depth;
}

void jui_tooltip(const char *text) {
    auto *node = last();
    if (!node)
        return;
    const auto length = text ? strnlen(text, maxLabel) : 0;
    if (length == maxLabel || builder->tree.tips.size() + length > maxText) {
        builder->valid = false;
        return;
    }
    try {
        node->tip = uint32_t(builder->tree.tips.size());
        node->tipLength = uint32_t(length);
        builder->tree.tips.append(text ? text : "", length);
    } catch (...) { builder->valid = false; }
}
void jui_placeholder(const char *text) {
    auto *node = last();
    if (!node || node->kind != Kind::input || !text) return;
    const auto size = strnlen(text, maxLabel);
    if (size == maxLabel || builder->tree.text.size() + size > maxText) return;
    try {
        node->placeholder = uint32_t(builder->tree.text.size());
        node->placeholderLength = uint32_t(size);
        builder->tree.text.append(text, size);
    } catch (...) { builder->valid = false; }
}
void jui_tooltip_card(const char *text) {
    jui_tooltip(text);
    if (auto *node = last(); node && node->tipLength) node->tipCard = true;
}
void jui_icon(const char *svg, size_t bytes, uint32_t flags) {
    auto *node = last();
    const bool supported = node && (node->kind == Kind::button || (node->kind == Kind::text && (flags & JUI_ICON_ONLY)));
    if (!supported || !svg || !bytes || bytes > JUI_LIST_ICON_MAX_BYTES ||
        builder->tree.icons.size() + bytes > maxText) {
        if (builder) builder->valid = false;
        return;
    }
    try {
        node->icon = uint32_t(builder->tree.icons.size());
        node->iconLength = uint32_t(bytes);
        node->iconOnly = (flags & JUI_ICON_ONLY) != 0;
        builder->tree.icons.append(svg, bytes);
    } catch (...) { builder->valid = false; }
}
void jui_class(const char *classes) { styleName(classes, true); }
void jui_id(const char *id) { styleName(id, false); }
static void declareStyles(char kind, const char *text, size_t limit) {
    if (!builder || !text || !*text) return;
    const auto length = strnlen(text, limit);
    if (length == limit) { builder->valid = false; return; }
    try {
        auto &key = builder->tree.stylesheet;
        key += kind;
        key.append(text, length);
        key += '\0';
    } catch (...) { builder->valid = false; }
}
// Any number, anywhere: they apply in order while their line runs.
void jui_stylesheet(const char *path) { declareStyles('f', path, 4096); }
void jui_style(const char *source) { declareStyles('s', source, 262144); }
