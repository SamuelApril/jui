#include "Choice.h"
#include "ListAccessibility.h"
#include "layout/Layout.h"
#include "layout/core/Tabs.h"
#include <algorithm>
#include <cstring>

namespace {
jui::ChoicePopup &popup() { return *static_cast<jui::ChoicePopup *>(jui_state()); }
void choose() {
    auto &p = popup();
    p.choose(uint32_t(jui_event_tag()));
}
void options() {
    auto &p = popup();
    for (uint32_t i = 0; i < p.offsets.size(); ++i) {
        jui_button(p.labels.c_str() + p.offsets[i], choose);
        jui_tag(i);
        jui_selected(i == p.selected);
        jui::markChoiceOption();
        jui_class("choice-option");
        jui_fill();
    }
}
void searchResults() {
    auto &p = popup();
    jui_input("Find an option", p.query, sizeof(p.query));
    jui_on_change([] { popup().filter(); });
    jui_on_submit([] {
        auto &p = popup();
        if (p.hit < p.matches.size()) p.choose(p.matches[p.hit]);
    });
    const JuiListModel model{sizeof(model), JUI_ABI_VERSION, uint32_t(p.matches.size()), 27,
        p.revision, &p,
        [](void *state, uint32_t row, JuiListRow *out) -> int {
            const auto &p = *static_cast<const jui::ChoicePopup *>(state);
            if (row >= p.matches.size()) return 0;
            const auto index = p.matches[row];
            if (!p.source.read(p.source.state, index, out)) return 0;
            out->flags = (out->flags & JUI_ROW_DISABLED) | (p.selected == index ? uint32_t(JUI_ROW_CURRENT) : 0u);
            return 1;
        },
        [](void *state, uint32_t row, uint32_t action) {
            auto &p = *static_cast<jui::ChoicePopup *>(state);
            if (action == JUI_LIST_ACTIVATE && row < p.matches.size()) p.choose(p.matches[row]);
        }};
    jui_list("Matching options", &model, &p.hit, &p.scroll);
    jui_class("choice-results grow");
    if (p.matches.empty()) { jui_text("No matching options."); jui_class("muted"); }
}

void popupScreen() {
    auto &p = popup();
    jui_window_padding(0);
    jui_container("choice-popup");
    if (p.source.read) searchResults();
    else {
        jui_scroll(options);
        jui_gap(1);
        jui_scroll_position(&p.scroll);
        jui_fill();
    }
    jui_end();
    jui_fill();
}
}

void jui::ChoicePopup::choose(uint32_t option) {
    const auto selection = indices.empty() ? option : indices[option];
    if (source.read) {
        JuiListRow row{};
        if (!source.read(source.state, selection, &row) || (row.flags & JUI_ROW_DISABLED)) return;
    }
    const auto owner = parent->handle;
    parent->selectChoice(control, selection);
    if (IsWindow(owner)) SetFocus(owner);
}

void jui::ChoicePopup::filter() {
    const auto needle = jui::text::fold(jui::text::trimmed(query));
    matches.clear();
    hit = JUI_NO_SELECTION;
    scroll = 0;
    for (uint32_t index = 0; index < source.count; ++index) {
        JuiListRow row{};
        if (!source.read(source.state, index, &row) || !row.text || row.bytes >= maxLabel) continue;
        if (!needle.empty() && jui::text::fold({row.text, row.bytes}).find(needle) == std::string::npos) continue;
        if (!(row.flags & JUI_ROW_DISABLED) && (hit == JUI_NO_SELECTION || (needle.empty() && selected == index)))
            hit = uint32_t(matches.size());
        matches.push_back(index);
    }
    ++revision;
}

void JuiWindow::closeChoice() noexcept {
    if (choicePopup && choicePopup->window && choicePopup->window->handle) {
        choicePopup->window->yieldActivation();
        DestroyWindow(choicePopup->window->handle);
    }
}

void JuiWindow::selectChoice(jui::Index index, uint32_t selected) noexcept {
    if (inCallback || index >= view.nodes.size()) return;
    const auto node = view.nodes[index];
    const bool tabs = node.kind == jui::Kind::tabs;
    if ((!tabs && node.kind != jui::Kind::choice) || !node.interactive() || selected >= node.optionCount ||
        (tabs && !jui::tabEnabled(view, node, selected))) return;
    closeChoice();
    if (tabs) focused = index;
    if (*node.choice == selected) return;
    *node.choice = selected;
    focused = index;
    editChanged(node.click, node.tag); // Same state/tag, lifetime and refresh contract as text input.
    if (tabs && handle && index < view.nodes.size() && view.nodes[index].kind == jui::Kind::tabs) {
        const auto &current = view.nodes[index];
        if (current.value < current.optionCount) {
            const auto child = jui::Index(jui::listChildId(*this, index, current.value));
            accessibilityEvent(EVENT_OBJECT_SELECTION, child);
            if (keyboardFocus) accessibilityEvent(EVENT_OBJECT_FOCUS, child);
        }
    }
}

void JuiWindow::openChoice(jui::Index index) noexcept {
    if (!handle || index >= view.nodes.size()) return;
    closeChoice();
    try {
        const auto &node = view.nodes[index];
        const bool tabs = node.kind == jui::Kind::tabs;
        if (!node.interactive() || (!tabs && (node.kind != jui::Kind::choice ||
            (*node.choice >= node.optionCount && *node.choice != JUI_NO_SELECTION)))) return;
        const auto trigger = tabs ? jui::tabLayout(view, node).overflow :
            jui::Rect{node.box.x, node.paintY, node.box.width, node.box.height};
        if (tabs && !trigger.width) return;
        auto p = std::make_unique<jui::ChoicePopup>();
        p->parent = this;
        p->control = index;
        p->selected = tabs ? jui::none : *node.choice;
        const bool searchable = !tabs && node.capacity;
        if (searchable) {
            p->source = view.models[node.options];
            p->filter();
        }
        auto at = node.options;
        for (uint32_t i = 0; !searchable && i < node.optionCount; ++i) {
            const char *label;
            if (tabs) {
                if (!jui::tabEnabled(view, node, i)) continue;
                label = view.text.c_str() + jui::tabItem(view, node, i).label;
                if (*node.choice == i) p->selected = uint32_t(p->offsets.size());
                p->indices.push_back(i);
            } else label = view.text.c_str() + at;
            const auto length = std::strlen(label) + 1;
            p->offsets.push_back(uint32_t(p->labels.size()));
            p->labels.append(label, length);
            if (!tabs) at += uint32_t(length);
        }
        if (!searchable && p->offsets.empty()) return;
        p->window = std::make_unique<JuiWindow>();
        auto &window = *p->window;
        window.popup = true;
        window.choiceOwner = p.get();
        window.topOwner = handle;
        window.screen = popupScreen;
        window.state = p.get();
        POINT origin{LONG(trigger.x * scale), LONG(trigger.y * scale)};
        if (!ClientToScreen(handle, &origin)) return;
        const LONG bottom = origin.y + LONG(trigger.height * scale);
        MONITORINFO monitor{sizeof(monitor)};
        if (!GetMonitorInfoW(MonitorFromPoint(origin, MONITOR_DEFAULTTONEAREST), &monitor)) return;
        const auto &work = monitor.rcWork;
        // Wide enough for the longest option: row padding and the check mark
        // take about 56 px beside the label.
        const float fit = tabs || searchable ? 0.f : node.optionsWidth + 56.f;
        const LONG w = std::min(LONG(std::max({searchable ? 380.f : 200.f, trigger.width, fit}) * scale),
                                work.right - work.left);
        const float rowsHeight = searchable ? std::clamp(float(p->matches.size()) * 27.f, 81.f, 260.f) + 50.f
                                            : std::min(270.f, float(p->offsets.size()) * 29.f + 10.f);
        const LONG desired = std::min(LONG(rowsHeight * scale), work.bottom - work.top);
        const LONG gap = std::max(1L, LONG(4.f * scale));
        const LONG below = std::max(0L, work.bottom - std::max(work.top, bottom + gap));
        const LONG above = std::max(0L, std::min(work.bottom, origin.y - gap) - work.top);
        const bool opensBelow = below >= desired || below >= above;
        const LONG room = opensBelow ? below : above;
        // Overlap the trigger only if neither side can show one usable row.
        const LONG h = room >= LONG((searchable ? 100.f : 38.f) * scale) ? std::min(desired, room) : desired;
        const LONG x = std::clamp(origin.x, work.left, work.right - w);
        const LONG y = std::clamp(opensBelow ? bottom + gap : origin.y - gap - h, work.top, work.bottom - h);
        window.popupBounds = {x, y, x + w, y + h};
        choicePopup = std::move(p);
        if (window.open(tabs ? L"Tabs" : L"Choose an option") != JUI_OK) { closeChoice(); return; }
        if (auto *theme = jui_theme_get(); theme && jui_win32_set_stylesheet(&window, theme) != JUI_OK) {
            closeChoice();
            return;
        }
        // Reveal the committed value, including in a shortened popup.
        if (searchable) {
            jui_win32_focus(&window, 0);
            if (choicePopup->hit < choicePopup->matches.size()) window.revealRow(3, choicePopup->hit);
        } else {
            const auto first = jui::ChoicePopup::firstOption;
            window.focused = first + (choicePopup->selected < choicePopup->offsets.size() ? choicePopup->selected : 0);
            SetFocus(window.handle);
            window.focusChanged();
        }
    } catch (...) { closeChoice(); }
}

bool JuiWindow::choiceInput(const JuiInputEvent &event) noexcept {
    if (event.kind == JUI_INPUT_TEXT) {
        const auto &value = event.data.text;
        return value.bytes && uint8_t(value.utf8[0]) >= 32 && value.utf8[0] != 127 &&
               searchChoice({value.utf8, value.bytes});
    }
    if (event.kind != JUI_INPUT_KEY_DOWN) return false;
    const auto word = event.data.key.key;
    const bool system = (event.data.key.flags & JUI_KEY_SYSTEM) != 0;
    if (popup && !system) {
        if (word == VK_ESCAPE || word == VK_F4) {
            PostMessageW(handle, WM_CLOSE, 0, 0);
            if (choiceOwner) SetFocus(topOwner);
            return true;
        }
        if (word == VK_TAB && choiceOwner) {
            // Leave the list as one control in its parent's tab order.
            const auto parentWindow = choiceOwner->parent;
            parentWindow->closeChoice();
            SetFocus(parentWindow->handle);
            parentWindow->tab((event.modifiers & JUI_MOD_SHIFT) != 0);
            return true;
        }
        if (choiceOwner && choiceOwner->source.read) {
            // Arrow navigation enters the result list without consuming Home
            // and End while the search field is being edited.
            if ((word == VK_UP || word == VK_DOWN) && !choiceOwner->matches.empty()) {
                focused = 3;
                focusChanged();
                return listInput(event);
            }
            return false;
        }
        if (word == VK_UP || word == VK_DOWN || word == VK_HOME || word == VK_END) {
            focused = (word == VK_HOME || word == VK_END) ? jui::nextControl(view, jui::none, word == VK_END)
                                                        : jui::nextControl(view, focused, word == VK_UP);
            focusChanged();
            return true;
        }
    }
    if (focused >= view.nodes.size()) return false;
    const auto &node = view.nodes[focused];
    if (node.kind != jui::Kind::choice || !node.interactive()) return false;
    if ((!system && word == VK_F4) || (system && word == VK_DOWN && (event.modifiers & JUI_MOD_ALT))) {
        openChoice(focused);
        return true;
    }
    if (!system && (word == VK_UP || word == VK_DOWN || word == VK_HOME || word == VK_END)) {
        // Without a selection either arrow starts at the first option.
        const bool none = *node.choice >= node.optionCount;
        const auto selection = word == VK_HOME || none ? 0u : word == VK_END ? node.optionCount - 1
            : word == VK_UP ? (*node.choice ? *node.choice - 1 : 0) : std::min(*node.choice + 1, node.optionCount - 1);
        selectChoice(focused, selection);
        return true;
    }
    return false;
}
