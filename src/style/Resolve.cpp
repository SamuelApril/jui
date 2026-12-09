#include "Stylesheet.h"
#include <algorithm>

namespace jui {
namespace {
bool hasClass(std::string_view list, std::string_view name) noexcept {
    while (!list.empty()) {
        const auto start = list.find_first_not_of(" \t\r\n\f");
        if (start == std::string_view::npos) return false;
        list.remove_prefix(start);
        const auto end = list.find_first_of(" \t\r\n\f");
        if (list.substr(0, end) == name) return true;
        if (end == std::string_view::npos) return false;
        list.remove_prefix(end);
    }
    return false;
}
bool matches(const Tree &tree, Index index, const Selector &selector, uint16_t state, bool ignoreDynamic) noexcept {
    const auto &node = tree.nodes[index];
    const int element = node.multiline ? textAreaElement : int(node.kind);
    if (selector.kind >= 0 && selector.kind != element) return false;
    if (!selector.id.empty() && selector.id != tree.styleNames.c_str() + node.styleId) return false;
    const std::string_view classes(tree.styleNames.c_str() + node.classes);
    for (unsigned i = 0; i < selector.classCount; ++i)
        if (!hasClass(classes, selector.classes[i])) return false;
    const auto required = ignoreDynamic ? selector.states & ~dynamicStates : selector.states;
    return (state & required) == required;
}
uint16_t states(const Node &node, Index index, StyleInteraction input) noexcept {
    uint16_t result = 0;
    if (node.kind == Kind::button || node.kind == Kind::checkbox || node.kind == Kind::input ||
        node.kind == Kind::choice || node.kind == Kind::tabs || node.kind == Kind::divider ||
        isList(node.kind)) {
        result = node.interactive() ? enabledState : disabledState;
        if (node.interactive()) {
            if (index == input.hover) result |= hoverState;
            if (index == input.pressed) result |= pressedState;
            if (index == input.focus) {
                result |= focusState;
                if (input.focusVisible) result |= focusVisibleState;
            }
        }
    }
    if (node.kind == Kind::checkbox) result |= node.checked ? checkedState : uncheckedState;
    if (node.selected) result |= selectedState;
    return result;
}
StyleValues values(const Node &node) noexcept {
    return {static_cast<const LayoutStyle &>(node), static_cast<const PaintStyle &>(node), node.background,
            node.textColor, node.explicitStyle, node.hasBackground, node.hasTextColor, node.stateBackground};
}
void apply(Node &node, const StyleValues &style) noexcept {
    static_cast<LayoutStyle &>(node) = style;
    static_cast<PaintStyle &>(node) = style;
    node.background = style.background;
    node.textColor = style.text;
    node.hasBackground = style.hasBackground;
    node.hasTextColor = style.hasText;
    node.stateBackground = style.stateBackground;
}
bool owns(Kind kind, unsigned property) noexcept {
    const bool textual = !isGroup(kind) || kind == Kind::section;
    switch (property) {
    case textProperty: case fontSizeProperty: case fontWeightProperty: case fontProperty: return textual;
    case gapProperty: return isGroup(kind);
    // Height sizes one control (a compact toolbar button or field), never a group.
    case heightProperty: return !isGroup(kind);
    case layoutProperty: case columnsProperty: return kind == Kind::container;
    // Containers inset their children; text labels inset their own glyphs.
    case paddingProperty: return kind == Kind::container || kind == Kind::text || kind == Kind::title || kind == Kind::code;
    case alignProperty: case itemsProperty: return kind == Kind::container || kind == Kind::row;
    case backdropProperty: return isGroup(kind) && kind != Kind::scroll;
    default: return true;
    }
}
StyleValues resolve(const Tree &tree, Index index, const JuiStylesheet *sheet, uint16_t state) noexcept {
    auto result = tree.styleBase[index];
    const auto &node = tree.nodes[index];
    uint16_t winning[stylePropertyCount]{};
    if (!sheet) return result;
    for (const auto &rule : sheet->rules) {
        if (!matches(tree, index, rule.selector, state, false)) continue;
        for (size_t slot = 0; slot < stylePropertyCount; ++slot) {
            const auto property = 1u << slot;
            if (!(rule.values.mask & property) || (node.explicitStyle & property) || rule.selector.specificity < winning[slot]) continue;
            // Generic rules apply only to properties their matched control owns.
            if (!owns(node.kind, property)) continue;
            winning[slot] = rule.selector.specificity;
            switch (property) {
            case backgroundProperty:
                result.background = rule.values.background;
                result.gradient = rule.values.gradient;
                result.angle = rule.values.angle;
                result.hasGradient = rule.values.hasGradient;
                result.hasBackground = true;
                result.stateBackground = (rule.selector.states & dynamicStates) != 0;
                break;
            case textProperty: result.text = rule.values.text; result.hasText = true; break;
            case widthProperty: result.width = rule.values.width; break;
            case heightProperty: result.controlHeight = rule.values.controlHeight; break;
            case gapProperty: result.gap = rule.values.gap; break;
            case layoutProperty: result.flow = rule.values.flow; break;
            case paddingProperty: result.padY = rule.values.padY; result.padX = rule.values.padX; break;
            case itemsProperty: result.items = rule.values.items; break;
            case radiusProperty: result.radius = rule.values.radius; break;
            case borderProperty: result.borderWidth = rule.values.borderWidth; result.border = rule.values.border; break;
            case shadowProperty:
                result.shadowX = rule.values.shadowX; result.shadowY = rule.values.shadowY;
                result.shadowBlur = rule.values.shadowBlur; result.shadowSpread = rule.values.shadowSpread;
                result.shadow = rule.values.shadow;
                break;
            case opacityProperty: result.opacity = rule.values.opacity; break;
            case backdropProperty: result.backdrop = rule.values.backdrop; result.backdropRadius = rule.values.backdropRadius; break;
            case fontSizeProperty: result.fontSize = rule.values.fontSize; break;
            case fontWeightProperty: result.fontWeight = rule.values.fontWeight; break;
            case fontProperty: result.fontFamily = rule.values.fontFamily; break;
            case transitionProperty: result.transition = rule.values.transition; result.easing = rule.values.easing; break;
            case fillProperty: result.fill = rule.values.fill; break;
            case alignProperty: result.alignEnd = rule.values.alignEnd; break;
            case columnsProperty: result.columns = rule.values.columns; break;
            case spanProperty: result.span = rule.values.span; break;
            }
        }
    }
    return result;
}
void restyle(Tree &tree, Index index, const JuiStylesheet *sheet, uint16_t state, StyleChanges &changes) noexcept {
    auto &node = tree.nodes[index];
    const auto before = values(node), after = resolve(tree, index, sheet, state);
    ++changes.restyled;
    if (before == after) return;
    if (!sameLayout(before, after)) ++changes.layout;
    else ++changes.paint;
    changes.nodes.push_back(index); // Capacity is reserved before any mutation.
    apply(node, after);
}
}

void styleCapture(Tree &tree) {
    tree.styleBase.resize(tree.nodes.size());
    for (size_t i = 0; i < tree.nodes.size(); ++i) tree.styleBase[i] = values(tree.nodes[i]);
}

void styleRefresh(Tree &next, const Tree &current, const JuiStylesheet *sheet,
                  StyleInteraction before, StyleInteraction after) {
    styleCapture(next);
    // Typing changes text, not selectors. Reuse resolved values unless a style
    // input changed; never run the whole cascade for each unchanged control.
    for (Index i = 1; i < next.nodes.size(); ++i) {
        auto &node = next.nodes[i];
        const auto state = states(node, i, after);
        bool reuse = i < current.nodes.size() && i < current.styleBase.size();
        if (reuse) {
            const auto &old = current.nodes[i];
            reuse = node.kind == old.kind && states(old, i, before) == state &&
                next.styleBase[i] == current.styleBase[i] &&
                std::string_view(next.styleNames.c_str() + node.classes) == current.styleNames.c_str() + old.classes &&
                std::string_view(next.styleNames.c_str() + node.styleId) == current.styleNames.c_str() + old.styleId;
        }
        const auto resolved = reuse ? values(current.nodes[i]) : resolve(next, i, sheet, state);
        apply(node, resolved);
    }
}

StyleChanges styleApply(Tree &tree, const JuiStylesheet *sheet, const JuiStylesheet *previous,
                        StyleInteraction input, bool all) {
    StyleChanges changes;
    // A bounded selector diff avoids full cascade resolution for unaffected
    // controls. Source-order shifts conservatively dirty the shifted selectors.
    std::array<const Selector *, maxStyleRules * 2> affected{};
    size_t count = 0;
    const auto oldSize = previous ? previous->rules.size() : 0, newSize = sheet ? sheet->rules.size() : 0;
    if (!all) {
        for (size_t i = 0; i < std::max(oldSize, newSize); ++i) {
            if (i < oldSize && i < newSize && previous->rules[i] == sheet->rules[i]) continue;
            if (i < oldSize) affected[count++] = &previous->rules[i].selector;
            if (i < newSize) affected[count++] = &sheet->rules[i].selector;
        }
        if (!count) return changes;
    }
    changes.nodes.reserve(tree.nodes.size());
    for (Index i = 1; i < tree.nodes.size(); ++i) {
        ++changes.examined;
        const auto state = states(tree.nodes[i], i, input);
        bool dirty = all;
        for (size_t j = 0; !dirty && j < count; ++j) dirty = matches(tree, i, *affected[j], state, true);
        if (dirty) restyle(tree, i, sheet, state, changes);
    }
    return changes;
}

StyleChanges styleInteract(Tree &tree, const JuiStylesheet *sheet, StyleInteraction before, StyleInteraction after) {
    StyleChanges changes;
    if (!sheet || !sheet->dynamic || (before.hover == after.hover && before.pressed == after.pressed &&
        before.focus == after.focus && before.focusVisible == after.focusVisible)) return changes;
    changes.nodes.reserve(6);
    const Index affected[] = {before.hover, before.pressed, before.focus, after.hover, after.pressed, after.focus};
    for (size_t i = 0; i < std::size(affected); ++i) {
        const auto node = affected[i];
        if (!node || node >= tree.nodes.size() || std::find(affected, affected + i, node) != affected + i) continue;
        ++changes.examined;
        restyle(tree, node, sheet, states(tree.nodes[node], node, after), changes);
    }
    return changes;
}
}
