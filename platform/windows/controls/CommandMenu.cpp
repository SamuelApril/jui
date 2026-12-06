#include "host/Window.h"
#include "layout/Layout.h"
#include <algorithm>
#include <cmath>
#include <memory>

namespace jui {
namespace {
constexpr int rowHeight = 25;
constexpr int paneGap = 4;
constexpr char rootId[] = "command-root", flyoutId[] = "command-flyout";
int popupHeight(size_t count) { return int(std::min<size_t>(count, 18)) * rowHeight + 8; }
int menuRow(const CommandMenu::Item &entry, JuiListRow *out) {
    size_t bytes = std::min<size_t>(entry.label.size(), 4095);
    while (bytes && bytes < entry.label.size() && (uint8_t(entry.label[bytes]) & 0xc0) == 0x80) --bytes;
    uint32_t flags = entry.enabled && !entry.separator ? 0u : uint32_t(JUI_ROW_DISABLED);
    if (entry.separator) flags |= JUI_ROW_SEPARATOR;
    if (entry.check != CommandMenu::Check::none) flags |= JUI_ROW_CHECKABLE;
    if (entry.check == CommandMenu::Check::checked) flags |= JUI_ROW_CHECKED;
    if (entry.current) flags |= JUI_ROW_CURRENT;
    *out = {entry.label.data(), uint32_t(bytes), flags};
    out->tooltip = entry.tooltip.data();
    out->tooltip_bytes = uint32_t(std::min<size_t>(entry.tooltip.size(), 4095));
    if (entry.icon) {
        out->icon = entry.icon->data;
        out->icon_bytes = uint32_t(entry.icon->size);
    }
    return 1;
}
void labelGroups(std::vector<CommandMenu::Item>& items) {
    for (auto &entry:items) if (!entry.children.empty()) {
        entry.label += "  \xe2\x80\xba";
        labelGroups(entry.children);
    }
}
}
CommandMenu::CommandMenu(std::vector<Item> items, Dispatch dispatch, Action closed)
    : root_(std::move(items)), afterClose_(std::move(dispatch)), closed_(std::move(closed)) {
    labelGroups(root_);
    pages_.push_back({&root_,0});
}
CommandMenu::~CommandMenu() {
    jui_timer_destroy(flyoutTimer_);
    jui_input_unbind(input_);
    jui_win32_window_events(window_,nullptr,nullptr);
    jui_win32_destroy(window_);
}
std::shared_ptr<CommandMenu> CommandMenu::open(void *anchor, jui::drawing::Point local, const char *title,
        std::vector<Item> items, Dispatch dispatch, Action closed, uint32_t width) {
    int32_t x = 0, y = 0;
    if (jui_win32_to_screen(anchor, local.x(), local.y(), &x, &y) != JUI_OK) return {};
    return openAtScreen(anchor, {x, y}, title, std::move(items), std::move(dispatch), std::move(closed), width);
}
std::shared_ptr<CommandMenu> CommandMenu::openAtScreen(void *anchor, jui::drawing::Point screen, const char *title,
        std::vector<Item> items, Dispatch dispatch, Action closed, uint32_t width) {
    if (!anchor || items.empty() || !dispatch) return {};
    std::shared_ptr<CommandMenu> menu(new CommandMenu(std::move(items), std::move(dispatch), std::move(closed)));
    return menu->show(anchor, screen, title, width) ? menu : nullptr;
}
std::shared_ptr<CommandMenu> CommandMenu::openForControl(JuiWindow *view, const char *id, ControlEdge edge,
        const char *title, std::vector<Item> items, Dispatch dispatch, Action closed, uint32_t width) {
    const auto native = jui_win32_hwnd(view);
    if (!native || !id || !*id || items.empty() || !width || width > 8192) return {};
    const auto &tree = view->view;
    const auto trigger = std::find_if(tree.nodes.begin(), tree.nodes.end(), [&](const auto &node) {
        return node.clip.width > 0 && node.clip.height > 0 &&
            std::string_view(tree.styleNames.c_str() + node.styleId) == id;
    });
    if (trigger == tree.nodes.end()) return {};
    const bool above = edge == ControlEdge::above;
    int32_t x = 0, y = 0;
    const auto right = int32_t(std::lround(trigger->box.x + trigger->box.width));
    const auto vertical = int32_t(std::lround(trigger->paintY + (above ? 0.f : trigger->box.height)));
    if (jui_win32_to_screen(native, right, vertical, &x, &y) != JUI_OK) return {};
    // Offset the physical anchor by the menu extent and the same gap as a short choice.
    const auto dpi = int(GetDpiForWindow(static_cast<HWND>(native)));
    x -= MulDiv(int(width), dpi, 96);
    y += MulDiv(above ? -popupHeight(items.size()) - 4 : 4, dpi, 96);
    return openAtScreen(native, {x, y}, title, std::move(items), std::move(dispatch), std::move(closed), width);
}
bool CommandMenu::show(void *anchor, jui::drawing::Point screen, const char *title, uint32_t width) {
    const auto parent = jui_win32_root(anchor);
    if (!parent) return false;
    width_ = width;
    const auto height = uint32_t(popupHeight(count()));
    const JuiWin32Popup desc{sizeof(desc),JUI_ABI_VERSION,parent,screen.x(),screen.y(),width,height,title,view,this};
    if (jui_win32_open_popup(&desc,&window_)!=JUI_OK) return false;
    RECT initial{};
    if (!GetWindowRect(static_cast<HWND>(jui_win32_hwnd(window_)), &initial)) return false;
    rootX_ = initial.left;
    rootY_ = initial.top;
    rootWidth_ = initial.right - initial.left;
    rootHeight_ = initial.bottom - initial.top;
    if (auto *theme = jui_theme_get(); theme && jui_win32_set_stylesheet(window_, theme) != JUI_OK) return false;
    if (jui_win32_window_events(window_,event,this)!=JUI_OK) return false;
    const JuiInputPortDesc port{sizeof(port),JUI_ABI_VERSION,jui_win32_hwnd(window_),key,this,JUI_PORT_KEYS | JUI_PORT_POINTER,JUI_INPUT_TEXT_OFF};
    if (jui_win32_input_bind(&port,&input_) != JGE_OK) return false;
    jui_win32_focus(window_,0);
    return true;
}
void CommandMenu::close() { if (window_) jui_win32_close(window_); }
void CommandMenu::dismiss() {
    // A replacement popup can destroy this HWND before its posted close runs.
    // Hand its completion to the owner exactly once in either order.
    close();
    finish();
}
size_t CommandMenu::count() const { return pages_.back().items->size()+size_t(pages_.size()>1); }
const CommandMenu::Item *CommandMenu::item(uint32_t row) const {
    const size_t offset=pages_.size()>1?1:0;
    return row>=offset && row<count()?&(*pages_.back().items)[row-offset]:nullptr;
}
void CommandMenu::back() {
    if (pages_.size()==1) return;
    selected_=pages_.back().parentRow;
    pages_.pop_back(); scroll_=0; ++revision_;
}
void CommandMenu::choose(uint32_t row) {
    if (row==0 && pages_.size()>1) { back(); return; }
    const auto *entry=item(row);
    if (!entry || !entry->enabled || entry->separator) return;
    if (!entry->children.empty()) {
        queueFlyout(row, true, 0);
    } else if (entry->run) {
        command_=entry->run;
        close();
    }
}
void CommandMenu::queueFlyout(uint32_t parent, bool focus, uint32_t delay) {
    if (requestedParent_ == parent && focusRequest_ == focus && jui_timer_pending(flyoutTimer_)) return;
    requestedParent_ = parent;
    focusRequest_ = focus;
    jui_win32_after(jui_win32_hwnd(window_), &flyoutTimer_, std::max(1u, delay), [](void *context) {
        auto &menu = *static_cast<CommandMenu *>(context);
        menu.showFlyout(menu.requestedParent_, menu.focusRequest_);
    }, this);
}
void CommandMenu::showFlyout(uint32_t parent, bool focus) {
    const auto hwnd = static_cast<HWND>(jui_win32_hwnd(window_));
    if (!hwnd || pages_.empty()) return;
    if (parent == flyoutParent_) {
        if (focus && parent != JUI_NO_SELECTION) {
            flyoutFocused_ = true;
            jui_win32_focus_id(window_, flyoutId);
        }
        return;
    }
    const auto *entry = parent == JUI_NO_SELECTION ? nullptr : item(parent);
    if (entry && (!entry->enabled || entry->children.empty())) return;
    const POINT anchor{rootX_, rootY_};
    MONITORINFO monitor{sizeof(monitor)};
    if (!GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &monitor)) return;
    const auto work = monitor.rcWork;
    const auto dpi = int(GetDpiForWindow(hwnd));
    const int extraWidth = MulDiv(int(width_ + paneGap), dpi, 96);
    int x = rootX_, y = rootY_, width = rootWidth_, height = rootHeight_;
    if (entry) {
        const bool fitsRight = rootX_ + rootWidth_ + extraWidth <= work.right;
        const bool fitsLeft = rootX_ - extraWidth >= work.left;
        // Keep the parent under the pointer. Very narrow monitors retain
        // keyboard/click navigation within the original popup.
        const bool deeper = std::any_of(entry->children.begin(), entry->children.end(),
            [](const Item &child) { return !child.children.empty(); });
        if ((!fitsRight && !fitsLeft) || deeper) {
            if (focus) {
                if (flyoutParent_ != JUI_NO_SELECTION) showFlyout(JUI_NO_SELECTION, false);
                pages_.push_back({&entry->children, parent});
                selected_ = 0;
                scroll_ = 0;
                ++revision_;
                jui_win32_refresh(window_);
            }
            return;
        }
        flyoutLeft_ = !fitsRight;
        if (flyoutLeft_) x -= extraWidth;
        width += extraWidth;
        height = std::min<int>(work.bottom - work.top,
            std::max(rootHeight_, MulDiv(popupHeight(entry->children.size()), dpi, 96)));
        y = std::min<int>(y, work.bottom - height);
        selected_ = parent;
        flyoutSelected_ = focus ? 0u : JUI_NO_SELECTION;
        flyoutScroll_ = 0;
    }
    const bool restoreRoot = !entry && flyoutFocused_;
    flyoutParent_ = parent;
    flyoutFocused_ = entry && focus;
    ++revision_;
    SetWindowPos(hwnd, nullptr, x, y, width, height, SWP_NOACTIVATE | SWP_NOZORDER);
    jui_win32_refresh(window_);
    if (flyoutFocused_) jui_win32_focus_id(window_, flyoutId);
    else if (restoreRoot) jui_win32_focus_id(window_, rootId);
}
bool CommandMenu::hover(const JuiInputEvent &ev) {
    if (ev.kind == JUI_INPUT_POINTER_LEAVE) {
        jui_timer_cancel(flyoutTimer_);
        return false;
    }
    if (ev.kind != JUI_INPUT_POINTER_MOVE || ev.data.pointer.buttons || pages_.empty() || flyoutFocused_)
        return false;
    const auto dpi = GetDpiForWindow(static_cast<HWND>(jui_win32_hwnd(window_)));
    if (!dpi) return false;
    const float x = ev.data.pointer.x * (96.f / dpi), y = ev.data.pointer.y * (96.f / dpi);
    for (const auto &node : window_->view.nodes) {
        if (std::string_view(window_->view.styleNames.c_str() + node.styleId) != rootId) continue;
        const auto box = jui::listBody(window_->view, node);
        if (x >= box.x && x < box.x + box.width && y >= box.y && y < box.y + box.height) {
            const auto index = jui::listRowAt(window_->view, node, y);
            const auto *entry = index == jui::none ? nullptr : item(index);
            const auto target = entry && entry->enabled && !entry->children.empty() ? index : JUI_NO_SELECTION;
            if (target != flyoutParent_) queueFlyout(target, false, target == JUI_NO_SELECTION ? 210 : 160);
            else jui_timer_cancel(flyoutTimer_);
            return false;
        }
        break;
    }
    jui_timer_cancel(flyoutTimer_);
    return false;
}
void CommandMenu::rootList() {
    const JuiListModel model{sizeof(model), JUI_ABI_VERSION, uint32_t(count()), rowHeight,
        revision_, this, row, action, JUI_LIST_MENU};
    jui_list("Commands", &model, &selected_, &scroll_);
    jui_id(rootId);
    jui_class("command-rows");
    if (flyoutParent_ != JUI_NO_SELECTION) jui_width(float(width_ - 10));
    jui_fill();
}
void CommandMenu::flyoutList() {
    const auto *entry = item(flyoutParent_);
    if (!entry) return;
    const JuiListModel model{sizeof(model), JUI_ABI_VERSION, uint32_t(entry->children.size()), rowHeight,
        revision_, this, flyoutRow, flyoutAction, JUI_LIST_MENU};
    jui_list(entry->label.c_str(), &model, &flyoutSelected_, &flyoutScroll_);
    jui_id(flyoutId);
    jui_class("command-rows");
    jui_fill();
}
void CommandMenu::view() {
    auto &self = *static_cast<CommandMenu *>(jui_state());
    jui_window_padding(0);
    jui_container("command-popup");
    if (self.flyoutParent_ == JUI_NO_SELECTION) self.rootList();
    else {
        jui_row([] {
            auto &menu = *static_cast<CommandMenu *>(jui_state());
            if (menu.flyoutLeft_) menu.flyoutList();
            menu.rootList();
            if (!menu.flyoutLeft_) menu.flyoutList();
        });
        jui_gap(paneGap);
        jui_fill();
    }
    jui_end();
    jui_fill();
}
int CommandMenu::row(void *context,uint32_t index,JuiListRow *out) {
    const auto &self = *static_cast<CommandMenu *>(context);
    static constexpr char previous[] = "\xe2\x80\xb9 Back";
    if (index==0 && self.pages_.size()>1) { *out={previous,sizeof(previous)-1,0}; return 1; }
    const auto *entry = self.item(index);
    return entry ? menuRow(*entry, out) : 0;
}
int CommandMenu::flyoutRow(void *context, uint32_t index, JuiListRow *out) {
    const auto &self = *static_cast<CommandMenu *>(context);
    const auto *parent = self.item(self.flyoutParent_);
    return parent && index < parent->children.size() ? menuRow(parent->children[index], out) : 0;
}
void CommandMenu::action(void *context,uint32_t row,uint32_t action) {
    // Checkable rows use the list's toggle action for mouse, keys and MSAA.
    if (action==JUI_LIST_ACTIVATE || action==JUI_LIST_TOGGLE) static_cast<CommandMenu *>(context)->choose(row);
}
void CommandMenu::flyoutAction(void *context, uint32_t row, uint32_t action) {
    if (action != JUI_LIST_ACTIVATE && action != JUI_LIST_TOGGLE) return;
    auto &self = *static_cast<CommandMenu *>(context);
    const auto *parent = self.item(self.flyoutParent_);
    if (!parent || row >= parent->children.size()) return;
    const auto &entry = parent->children[row];
    if (!entry.enabled || entry.separator) return;
    if (entry.run) {
        self.command_ = entry.run;
        self.close();
    }
}
bool CommandMenu::key(void *context,JuiInputPort *,const JuiInputEvent *event) {
    auto &self = *static_cast<CommandMenu *>(context);
    if (event->kind == JUI_INPUT_POINTER_MOVE || event->kind == JUI_INPUT_POINTER_LEAVE)
        return self.hover(*event);
    if (event->kind != JUI_INPUT_KEY_DOWN || event->modifiers) return false;
    const auto code = event->data.key.key;
    if ((code == JUI_KEY_LEFT || code == JUI_KEY_ESCAPE) && self.flyoutParent_ != JUI_NO_SELECTION) {
        jui_timer_cancel(self.flyoutTimer_);
        self.showFlyout(JUI_NO_SELECTION, false);
        return true;
    }
    if ((code == JUI_KEY_LEFT || code == JUI_KEY_ESCAPE) && self.pages_.size() > 1) {
        self.back();
        jui_win32_refresh(self.window_);
        return true;
    }
    if (code == JUI_KEY_RIGHT && !self.flyoutFocused_) {
        const auto *entry = self.item(self.selected_);
        if (entry && !entry->children.empty()) {
            self.choose(self.selected_);
            return true;
        }
    }
    return false;
}
int CommandMenu::event(void *context,uint32_t event) {
    if (event!=JUI_WINDOW_CLOSED) return 1;
    auto &menu = *static_cast<CommandMenu *>(context);
    // The native host has detached the list and accessibility provider.
    // Release command data even when the caller keeps the closed handle.
    jui_timer_cancel(menu.flyoutTimer_);
    menu.pages_.clear();
    std::vector<Item>().swap(menu.root_);
    menu.finish();
    return 1;
}
void CommandMenu::finish() {
    if (!afterClose_) return;
    auto dispatch = std::move(afterClose_);
    // Deferral lets the native popup finish restoring focus before a command
    // changes the document or destroys the editor that opened it.
    dispatch([run=std::move(command_), closed=std::move(closed_)] {
        if (run) run();
        if (closed) closed();
    });
}
}
