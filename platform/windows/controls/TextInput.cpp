#include "host/Window.h"
#include "layout/Layout.h"
#include <algorithm>
#include <cstring>

using jui::none;

namespace {
bool beginsScalar(unsigned char byte) noexcept { return (byte & 0xc0) != 0x80; }

uint32_t displayPosition(const jui::Node &node, uint32_t offset) noexcept {
    return node.secret ? uint32_t(std::count_if(node.input, node.input + offset, beginsScalar)) : offset;
}

uint32_t bufferPosition(const jui::Node &node, uint32_t offset) noexcept {
    if (!node.secret) return offset;
    // Find the start byte of the requested mask character.
    for (uint32_t i = 0; i < node.inputBytes; ++i) {
        if (!beginsScalar(node.input[i])) continue;
        if (offset == 0) return i;
        --offset;
    }
    return node.inputBytes;
}

uint32_t boundary(std::string_view value, uint32_t at, bool forward) noexcept {
    size_t result = at;
    if (jui_text_grapheme(value.data(), value.size(), at, forward, &result) == JUI_OK)
        return uint32_t(result);
    // Scalar movement remains safe if the system Unicode provider fails.
    if (forward ? at < value.size() : at != 0) {
        do { at = forward ? at + 1 : at - 1; }
        while (at && at < value.size() && (uint8_t(value[at]) & 0xc0) == 0x80);
    }
    return at;
}

void syncEdit(JuiWindow &window, const jui::Node &node) noexcept {
    if (window.editing != node.input) {
        window.editing = node.input;
        window.caret = window.anchor = node.inputBytes;
        window.editOffset = window.editOffsetY = 0;
        window.editColumn = -1;
    }
    const auto clamp = [&](uint32_t at) {
        at = std::min(at, node.inputBytes);
        while (at && at < node.inputBytes && !beginsScalar(node.input[at])) --at;
        return at;
    };
    window.caret = clamp(window.caret);
    window.anchor = clamp(window.anchor);
}

void replace(JuiWindow &window, const jui::Node &node, std::string_view insertion, uint32_t repeats = 1) noexcept {
    auto first = std::min(window.caret, window.anchor);
    const auto last = std::max(window.caret, window.anchor);
    if (first == last && insertion.empty())
        return;
    const auto remaining = node.inputBytes - (last - first);
    const auto available = node.capacity - 1 - remaining;
    if (!repeats || insertion.size() > available / repeats)
        return;
    const auto inserted = insertion.size() * repeats;
    auto *buffer = node.input;
    std::memmove(buffer + first + inserted, buffer + last, node.inputBytes + 1 - last);
    // Native key repeats edit the live buffer once, without a second copy of
    // the repeated text or a redraw for every reported keystroke.
    if (!insertion.empty())
        for (uint32_t i = 0; i < repeats; ++i)
            std::memcpy(buffer + first + i * insertion.size(), insertion.data(), insertion.size());
    if (node.secret && remaining + inserted < node.inputBytes)
        SecureZeroMemory(buffer + remaining + inserted + 1, node.inputBytes - remaining - inserted);
    window.caret = window.anchor = first + uint32_t(inserted);
    window.editChanged(node.click, node.tag);
}

void insert(JuiWindow &window, const jui::Node &node, std::string_view text, uint32_t repeats = 1) noexcept {
    // Text stops at the first control character; a text area also keeps '\n'.
    const auto end = std::find_if(text.begin(), text.end(), [&](unsigned char byte) {
        return (byte < 32 && !(byte == '\n' && node.multiline)) || byte == 127;
    });
    text = text.substr(0, size_t(end - text.begin()));
    if (!text.empty()) replace(window, node, text, repeats);
    window.editColumn = -1;
}

// Pasted text: a text area takes its lines with "\r\n" and "\r" as '\n'.
void insertPasted(JuiWindow &window, const jui::Node &node, std::string_view text) noexcept {
    if (!node.multiline || text.find('\r') == text.npos) { insert(window, node, text); return; }
    std::string lines;
    try {
        lines.reserve(text.size());
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] != '\r') { lines.push_back(text[i]); continue; }
            lines.push_back('\n');
            if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
        }
    } catch (...) { return; }
    insert(window, node, lines);
}

// The start and end of the line holding a byte position in a text area.
uint32_t lineStart(std::string_view value, uint32_t at) noexcept {
    const auto found = at ? value.rfind('\n', at - 1) : value.npos;
    return found == value.npos ? 0 : uint32_t(found + 1);
}
uint32_t lineEnd(std::string_view value, uint32_t at) noexcept {
    const auto found = value.find('\n', at);
    return found == value.npos ? uint32_t(value.size()) : uint32_t(found);
}

bool copy(JuiWindow &window, const jui::Node &node) noexcept {
    if (node.secret) return false;
    const auto start = std::min(window.caret, window.anchor);
    const auto selection = window.view.inputText(node).substr(start, std::max(window.caret, window.anchor) - start);
    return !selection.empty() && jui_clipboard_write_text(window.handle, selection.data(), selection.size()) == JUI_OK;
}
}

const jui::Node *JuiWindow::editNode() const noexcept {
    return focused < view.nodes.size() && view.nodes[focused].kind == jui::Kind::input && view.nodes[focused].interactive()
        ? &view.nodes[focused] : nullptr;
}

jui::Scene::InputState JuiWindow::editState() noexcept {
    const auto *node = editNode();
    if (!node || !keyboardFocus || !graphics)
        return {};
    syncEdit(*this, *node);
    const auto value = view.inputText(*node);
    const auto font = jui::fontOf(*node);
    if (node->multiline) {
        // Keep the caret's column and line inside the area.
        const auto at = graphics->text.caretPoint(value, caret, font);
        const auto from = caret == anchor ? at : graphics->text.caretPoint(value, anchor, font);
        const auto areaWidth = std::max(0.f, node->box.width - 2 * jui::inputInset - 2);
        const auto areaHeight = std::max(0.f, node->box.height - 2 * jui::textAreaInset);
        editOffset = std::clamp(editOffset, std::max(0.f, at.x - areaWidth), at.x);
        editOffsetY = std::clamp(editOffsetY, std::max(0.f, at.y + at.height - areaHeight), at.y);
        return {focused, at.x, from.x, editOffset, at.y, from.y, at.height, editOffsetY};
    }
    const bool extended = jui::Tree::longInput(*node);
    const auto x = graphics->text.caret(value, displayPosition(*node, caret), font, extended);
    const auto available = std::max(0.f, node->box.width - 2 * jui::inputInset - 2);
    editOffset = std::clamp(editOffset, std::max(0.f, x - available), x);
    return {focused, x, caret == anchor ? x :
        graphics->text.caret(value, displayPosition(*node, anchor), font, extended), editOffset};
}

void JuiWindow::editClick(float x, float y, bool extend) noexcept {
    if (const auto *node = editNode(); node && graphics) {
        editState();
        editColumn = -1;
        const auto left = x - node->box.x - jui::inputInset + editOffset;
        const auto position = node->multiline ?
            graphics->text.position(view.inputText(*node), left, y - node->paintY - jui::textAreaInset + editOffsetY,
                                    jui::fontOf(*node)) :
            graphics->text.position(view.inputText(*node), left, jui::fontOf(*node), jui::Tree::longInput(*node));
        caret = bufferPosition(*node, position);
        if (!extend)
            anchor = caret;
        if (inputState.composing) editImeCaret();
        redraw();
    }
}

bool JuiWindow::editScroll(float x, float y, float delta) noexcept {
    // The wheel scrolls the focused text area under the pointer.
    const auto *node = editNode();
    if (!node || !node->multiline || !graphics || !jui::contains({node->box.x, node->paintY, node->box.width,
                                                                  node->box.height}, x, y))
        return false;
    UINT lines = 3;
    SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    const auto value = view.inputText(*node);
    const auto font = jui::fontOf(*node);
    const auto end = graphics->text.caretPoint(value, uint32_t(value.size()), font);
    const auto limit = std::max(0.f, end.y + end.height - (node->box.height - 2 * jui::textAreaInset));
    editOffsetY = std::clamp(editOffsetY - delta * float(lines == WHEEL_PAGESCROLL ? 5 : lines) * end.height, 0.f, limit);
    // Keep the caret visible by moving it into the scrolled view.
    const auto at = graphics->text.caretPoint(value, caret, font);
    if (at.y < editOffsetY || at.y + at.height > editOffsetY + node->box.height - 2 * jui::textAreaInset) {
        const auto row = at.y < editOffsetY ? editOffsetY : editOffsetY + node->box.height - 2 * jui::textAreaInset - at.height;
        caret = anchor = graphics->text.position(value, at.x, std::max(0.f, row + at.height * .5f), font);
    }
    redraw();
    return true;
}

void JuiWindow::editImeCaret() noexcept {
    const auto *node = editNode();
    if (!node || !graphics) return;
    const auto edit = editState();
    if (node->multiline) {
        const auto x = (node->box.x + jui::inputInset + edit.caret - edit.offset) * scale;
        const auto y = (node->paintY + jui::textAreaInset + edit.caretY - edit.offsetY) * scale;
        jui_win32_input_caret(handle, int32_t(x), int32_t(y), 1, int32_t(edit.line * scale));
        return;
    }
    const auto x = (node->box.x + jui::inputInset + edit.caret - edit.offset) * scale;
    jui_win32_input_caret(handle, int32_t(x), int32_t(node->paintY * scale), 1, int32_t(node->box.height * scale));
}

bool JuiWindow::selectEditText() noexcept {
    const auto *node = editNode();
    if (!keyboardFocus || !node) return false;
    syncEdit(*this, *node);
    anchor = 0;
    caret = node->inputBytes;
    redraw();
    return true;
}

bool JuiWindow::editInput(const JuiInputEvent &event) noexcept {
    if (event.kind != JUI_INPUT_TEXT && event.kind != JUI_INPUT_COMPOSITION_START &&
        event.kind != JUI_INPUT_KEY_DOWN && event.kind != JUI_INPUT_KEY_UP) return false;
    const auto *node = editNode();
    if (!node || !node->input) return false;
    syncEdit(*this, *node);
    if (event.kind == JUI_INPUT_TEXT) {
        const auto &value = event.data.text;
        if (value.bytes) insert(*this, *node, {value.utf8, value.bytes}, value.repeat_count);
        return true;
    }
    if (event.kind == JUI_INPUT_COMPOSITION_START) {
        editImeCaret();
        return false;
    }
    if (event.data.key.flags & JUI_KEY_SYSTEM) return false;
    const auto word = event.data.key.key;
    if (event.kind == JUI_INPUT_KEY_UP) return word == VK_RETURN || word == VK_SPACE;
    if (word == VK_RETURN && node->multiline && !(event.modifiers & (JUI_MOD_CONTROL | JUI_MOD_ALT | JUI_MOD_META))) {
        // Enter starts a new line in a text area; composition commits first.
        if (!inputState.composing) insert(*this, *node, "\n", std::max<uint32_t>(1, event.data.key.repeat_count));
        return true;
    }
    if (word == VK_RETURN && node->submit && !event.modifiers) {
        if (!(event.data.key.flags & JUI_KEY_REPEAT) && !inputState.composing) {
            // Submit without changing the field or sending a value-change event.
            jui::noteSubmit(focused);
            editChanged(node->submit, node->tag, false);
        }
        return true;
    }
    const std::string_view value(node->input, node->inputBytes);
    const bool ctrl = (event.modifiers & (JUI_MOD_CONTROL | JUI_MOD_ALT | JUI_MOD_META)) == JUI_MOD_CONTROL;
    const bool shift = (event.modifiers & JUI_MOD_SHIFT) != 0;
    if (ctrl && (word == 'C' || word == 'X')) {
        if (copy(*this, *node) && word == 'X')
            replace(*this, *node, {});
        return true;
    }
    if (ctrl && word == 'V') {
        const auto paste = [](void *context, const char *utf8, size_t bytes) {
            auto &window = *static_cast<JuiWindow *>(context);
            const auto *target = window.editNode();
            if (!target || !bytes) return false;
            syncEdit(window, *target);
            insertPasted(window, *target, {utf8, bytes});
            return true;
        };
        jui_clipboard_read_text(handle, node->capacity - 1, !node->multiline, paste, this);
        return true;
    }
    if (ctrl && word == 'A') return selectEditText();
    if (node->multiline && graphics && (word == VK_UP || word == VK_DOWN)) {
        // Move by line, keeping the column across shorter lines.
        const auto text = view.inputText(*node);
        const auto font = jui::fontOf(*node);
        const auto at = graphics->text.caretPoint(text, caret, font);
        if (editColumn < 0) editColumn = at.x;
        const auto y = word == VK_UP ? at.y - at.height * .5f : at.y + at.height * 1.5f;
        caret = y < 0 ? 0 : graphics->text.position(text, editColumn, y, font);
        if (!shift) anchor = caret;
        if (inputState.composing) editImeCaret();
        redraw();
        return true;
    }
    if (word == VK_LEFT || word == VK_RIGHT || word == VK_HOME || word == VK_END) {
        editColumn = -1;
        if (node->multiline && (word == VK_HOME || word == VK_END) && !ctrl) {
            // Home and End stay on the caret's line; Ctrl moves to either end.
            caret = word == VK_HOME ? lineStart(value, caret) : lineEnd(value, caret);
        } else if (word == VK_HOME || word == VK_END) {
            caret = word == VK_HOME ? 0 : node->inputBytes;
        } else if (!shift && caret != anchor) {
            caret = word == VK_LEFT ? std::min(caret, anchor) : std::max(caret, anchor);
        } else {
            caret = boundary(value, caret, word == VK_RIGHT);
        }
        if (!shift)
            anchor = caret;
    } else if (word == VK_BACK || word == VK_DELETE) {
        if (caret == anchor)
            anchor = boundary(value, caret, word == VK_DELETE);
        replace(*this, *node, {});
        return true;
    } else {
        return word == VK_RETURN || word == VK_SPACE;
    }
    if (inputState.composing) editImeCaret();
    redraw();
    return true;
}
