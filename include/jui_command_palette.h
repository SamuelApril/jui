#pragma once
// A searchable command palette (Ctrl+K style): a text field over a list of
// commands that narrows as you type. Matching is case-insensitive and fuzzy
// (the typed letters in order; consecutive letters and word starts rank
// higher, then the caller's order). Up/Down move, Enter runs, Escape closes.
// The popup sits centred near the top of the anchor's top-level window.
// Commands run through Dispatch after the popup has closed and focus is back,
// like jui::CommandMenu.
#include <jui.h>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace jui {
class CommandPalette final {
public:
    using Action = std::function<void()>;
    using Dispatch = std::function<void(Action)>;
    struct Item {
        std::string label;  // what is searched and shown
        std::string detail; // shown dimmed after the label: a shortcut or group
        Action run;
        bool enabled = true;
    };
    static std::shared_ptr<CommandPalette> open(void *anchor, const char *title, std::vector<Item>, Dispatch,
                                                Action closed = {}, uint32_t width = 560);
    ~CommandPalette();
    CommandPalette(const CommandPalette &) = delete;
    CommandPalette &operator=(const CommandPalette &) = delete;
    void close();
    void dismiss();
    // The visible (filtered) rows, for automation and tests.
    size_t count() const { return matches_.size(); }
    const Item *item(uint32_t row) const;
    void filter(std::string_view query);
    void choose(uint32_t row);
    // Fuzzy score of query against text; negative when it does not match.
    static int score(std::string_view query, std::string_view text);
private:
    CommandPalette(std::vector<Item>, Dispatch, Action);
    bool show(void *anchor, const char *title, uint32_t width);
    void finish();
    static void view();
    static int row(void *, uint32_t, JuiListRow *);
    static void action(void *, uint32_t, uint32_t);
    static bool key(void *, JuiInputPort *, const JuiInputEvent *);
    static int event(void *, uint32_t);
    std::vector<Item> items_;
    std::vector<uint32_t> matches_;
    std::string rowText_;
    Dispatch afterClose_;
    Action command_, closed_;
    char query_[256]{};
    uint32_t selected_ = 0;
    float scroll_ = 0;
    uint64_t revision_ = 0;
    JuiWindow *window_ = nullptr;
    JuiInputPort *input_ = nullptr;
};
}
