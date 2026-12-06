// jui::CommandPalette: a search field over a fuzzy-filtered command list in a
// JUI popup. See include/jui_command_palette.h.
#include <jui_command_palette.h>
#include <windows.h>
#include <algorithm>
#include <cctype>

namespace jui {
namespace {
constexpr int rowHeight = 28, visibleRows = 12, fieldHeight = 40;
char lower(char c) { return char(std::tolower(static_cast<unsigned char>(c))); }
bool wordStart(std::string_view text, size_t at) {
    return at == 0 || text[at - 1] == ' ' || text[at - 1] == '-' || text[at - 1] == '_' || text[at - 1] == '/' ||
        (std::isupper(static_cast<unsigned char>(text[at])) && std::islower(static_cast<unsigned char>(text[at - 1])));
}
}

int CommandPalette::score(std::string_view query, std::string_view text) {
    int total = 0;
    size_t at = 0, last = std::string_view::npos;
    for (const char wanted : query) {
        if (wanted == ' ') continue;
        while (at < text.size() && lower(text[at]) != lower(wanted)) ++at;
        if (at == text.size()) return -1;
        total += 1;
        if (last != std::string_view::npos && at == last + 1) total += 4; // consecutive letters
        if (wordStart(text, at)) total += 6;                              // start of a word
        last = at++;
    }
    return total;
}

CommandPalette::CommandPalette(std::vector<Item> items, Dispatch dispatch, Action closed)
    : items_(std::move(items)), afterClose_(std::move(dispatch)), closed_(std::move(closed)) {
    filter({});
}
CommandPalette::~CommandPalette() {
    jui_input_unbind(input_);
    jui_win32_window_events(window_, nullptr, nullptr);
    jui_win32_destroy(window_);
}
std::shared_ptr<CommandPalette> CommandPalette::open(void *anchor, const char *title, std::vector<Item> items,
                                                     Dispatch dispatch, Action closed, uint32_t width) {
    if (!anchor || items.empty() || !dispatch || !width || width > 2048) return {};
    std::shared_ptr<CommandPalette> palette(new CommandPalette(std::move(items), std::move(dispatch), std::move(closed)));
    return palette->show(anchor, title, width) ? palette : nullptr;
}
bool CommandPalette::show(void *anchor, const char *title, uint32_t width) {
    const auto parent = jui_win32_root(anchor);
    if (!parent) return false;
    // Centred horizontally, a little below the top of the main window.
    RECT frame{};
    if (!GetWindowRect(static_cast<HWND>(parent), &frame)) return false;
    const auto dpi = int(GetDpiForWindow(static_cast<HWND>(parent)));
    const int physicalWidth = MulDiv(int(width), dpi, 96);
    const int x = frame.left + std::max(0, int(frame.right - frame.left - physicalWidth) / 2);
    const int y = frame.top + MulDiv(72, dpi, 96);
    const auto height = uint32_t(fieldHeight + visibleRows * rowHeight + 12);
    const JuiWin32Popup desc{sizeof(desc), JUI_ABI_VERSION, parent, x, y, width, height, title, view, this};
    if (jui_win32_open_popup(&desc, &window_) != JUI_OK) return false;
    if (auto *theme = jui_theme_get(); theme && jui_win32_set_stylesheet(window_, theme) != JUI_OK) return false;
    if (jui_win32_window_events(window_, event, this) != JUI_OK) return false;
    // The port sees keys before the field: it owns Up, Down, Enter and Escape
    // and passes typing through to the field.
    const JuiInputPortDesc port{sizeof(port), JUI_ABI_VERSION, jui_win32_hwnd(window_), key, this,
        JUI_PORT_KEYS, JUI_INPUT_TEXT_OFF};
    if (jui_win32_input_bind(&port, &input_) != JGE_OK) return false;
    jui_win32_focus_id(window_, "command-palette-query");
    return true;
}
void CommandPalette::close() { if (window_) jui_win32_close(window_); }
void CommandPalette::dismiss() { close(); finish(); }
const CommandPalette::Item *CommandPalette::item(uint32_t row) const {
    return row < matches_.size() ? &items_[matches_[row]] : nullptr;
}
void CommandPalette::filter(std::string_view query) {
    std::vector<std::pair<int, uint32_t>> ranked;
    for (uint32_t i = 0; i < items_.size(); ++i) {
        const auto s = query.empty() ? 0 : score(query, items_[i].label);
        if (s >= 0) ranked.emplace_back(s, i);
    }
    // Best score first; equal scores keep the caller's order (recent first).
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    matches_.clear();
    for (const auto &[s, index] : ranked) matches_.push_back(index);
    selected_ = matches_.empty() ? JUI_NO_SELECTION : 0;
    scroll_ = 0;
    ++revision_;
}
void CommandPalette::choose(uint32_t row) {
    const auto *entry = item(row);
    if (!entry || !entry->enabled || !entry->run) return;
    command_ = entry->run;
    close();
}
void CommandPalette::view() {
    auto &self = *static_cast<CommandPalette *>(jui_state());
    jui_window_padding(0);
    jui_container("command-popup command-palette");
    jui_input("Type a command\xe2\x80\xa6", self.query_, sizeof(self.query_));
    jui_id("command-palette-query");
    jui_on_change([] {
        auto &palette = *static_cast<CommandPalette *>(jui_state());
        palette.filter(palette.query_);
    });
    jui_on_submit([] {
        auto &palette = *static_cast<CommandPalette *>(jui_state());
        palette.choose(palette.selected_);
    });
    if (self.matches_.empty()) {
        jui_text("No matching command"); jui_class("muted");
    } else {
        const JuiListModel model{sizeof(model), JUI_ABI_VERSION, uint32_t(self.matches_.size()), rowHeight,
            self.revision_, &self, row, action, JUI_LIST_MENU};
        jui_list("Commands", &model, &self.selected_, &self.scroll_);
        jui_id("command-palette-rows");
        jui_class("command-rows");
    }
    jui_fill();
    jui_end();
    jui_fill();
}
int CommandPalette::row(void *context, uint32_t index, JuiListRow *out) {
    auto &self = *static_cast<CommandPalette *>(context);
    const auto *entry = self.item(index);
    if (!entry) return 0;
    // Label, then the detail after a gap (a shortcut or a group name).
    self.rowText_ = entry->detail.empty() ? entry->label : entry->label + "    " + entry->detail;
    const auto bytes = uint32_t(std::min<size_t>(self.rowText_.size(), 4095));
    *out = {self.rowText_.data(), bytes, entry->enabled ? 0u : uint32_t(JUI_ROW_DISABLED)};
    return 1;
}
void CommandPalette::action(void *context, uint32_t row, uint32_t action) {
    if (action == JUI_LIST_ACTIVATE) static_cast<CommandPalette *>(context)->choose(row);
}
bool CommandPalette::key(void *context, JuiInputPort *, const JuiInputEvent *event) {
    auto &self = *static_cast<CommandPalette *>(context);
    if (event->kind != JUI_INPUT_KEY_DOWN || (event->modifiers & ~JUI_MOD_SHIFT)) return false;
    const auto code = event->data.key.key;
    const auto rows = uint32_t(self.matches_.size());
    if (code == JUI_KEY_ESCAPE) { self.close(); return true; }
    if (code == JUI_KEY_ENTER) { self.choose(self.selected_); return true; }
    if ((code == JUI_KEY_DOWN_ARROW || code == JUI_KEY_UP_ARROW) && rows) {
        const auto current = self.selected_ == JUI_NO_SELECTION ? 0u : self.selected_;
        self.selected_ = code == JUI_KEY_DOWN_ARROW ? (current + 1) % rows : (current + rows - 1) % rows;
        // Keep the chosen row visible.
        const float top = float(self.selected_) * rowHeight, bottom = top + rowHeight;
        const float view = float(visibleRows) * rowHeight;
        if (top < self.scroll_) self.scroll_ = top;
        else if (bottom > self.scroll_ + view) self.scroll_ = bottom - view;
        ++self.revision_;
        jui_win32_refresh(self.window_);
        return true;
    }
    return false;
}
int CommandPalette::event(void *context, uint32_t event) {
    if (event != JUI_WINDOW_CLOSED) return 1;
    auto &self = *static_cast<CommandPalette *>(context);
    self.matches_.clear();
    self.finish();
    return 1;
}
void CommandPalette::finish() {
    if (!afterClose_) return;
    auto dispatch = std::move(afterClose_);
    dispatch([run = std::move(command_), closed = std::move(closed_)] {
        if (run) run();
        if (closed) closed();
    });
}
}
