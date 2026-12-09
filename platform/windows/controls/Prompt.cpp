#include <jui.h>
#include "host/Window.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace jui {
namespace {
constexpr std::size_t labelLimit = 4095;
constexpr std::size_t messageLimit = 64 * 1024;
constexpr std::size_t dropdownBudget = 8 * 1024;

std::size_t utf8Prefix(std::string_view text, std::size_t limit) {
    auto length = std::min(text.size(), limit);
    while (length && length < text.size() && (uint8_t(text[length]) & 0xc0) == 0x80) --length;
    return length;
}
}

PromptOptions PromptOptions::workspaceConfirmation(std::string title, std::string message,
        std::string path, std::string detail, std::string accept) {
    auto options = confirm(std::move(title), std::move(message), std::move(accept));
    options.workspace.emplace(WorkspaceContext{std::move(path), std::move(detail)});
    return options;
}

std::unique_ptr<Prompt> Prompt::open(void *owner, PromptOptions options, Finish finish, JuiDispatch *dispatch) {
    if (!owner || options.buttons.empty() || options.buttons.size() > 3 ||
        (finish && !jui_win32_dispatch_window(dispatch)) ||
        options.title.size() > labelLimit || options.field.size() > labelLimit ||
        (options.input && (options.input->size() >= options.inputCapacity ||
                           options.inputCapacity > size_t(JUI_INPUT_MAX_BYTES) + 1 ||
                           !options.choices.empty())) ||
        options.choices.size() > 4194304) return {};
    for (const auto& button : options.buttons)
        if (button.label.empty() || button.label.size() > labelLimit) return {};

    auto form = std::unique_ptr<Prompt>(new Prompt());
    form->options_ = std::move(options);
    form->finish_ = std::move(finish);
    form->dispatch_ = jui_dispatch_retain(dispatch);
    auto& config = form->options_;
    if (config.workspace) {
        if (!config.modal || !config.cancel || config.input || !config.choices.empty() || config.buttons.size() != 1)
            return {};
        auto &context = *config.workspace;
        context.path.resize(utf8Prefix(context.path, labelLimit));
        context.detail.resize(utf8Prefix(context.detail, labelLimit));
    }
    if (config.input) {
        form->input_.resize(config.inputCapacity);
        std::copy(config.input->begin(), config.input->end(), form->input_.begin());
        config.input.reset();
    }
    std::size_t labels = 0;
    for (auto& choice : config.choices) {
        choice.resize(utf8Prefix(choice, labelLimit));
        labels += choice.size() + 1;
    }
    if (!config.choices.empty()) {
        config.selected = std::min(config.selected, std::uint32_t(config.choices.size() - 1));
        if (config.choices.size() <= 256 && labels <= dropdownBudget)
            for (const auto& label : config.choices) form->choiceLabels_.push_back(label.c_str());
    }
    // Split long details without breaking a UTF-8 code point or the view's label limit.
    const std::string_view message(config.message.data(), utf8Prefix(config.message, messageLimit));
    form->virtualMessage_ = message.size() > 8 * 1024;
    for (std::size_t offset = 0; offset < message.size();) {
        const auto remaining = message.substr(offset);
        auto length = utf8Prefix(remaining, labelLimit);
        if (form->virtualMessage_) {
            const auto line = remaining.substr(0, length).find('\n');
            if (line != std::string_view::npos) length = line;
            form->messageRows_.emplace_back(remaining.substr(0, length));
            form->messageWidth_ = std::max(form->messageWidth_, float(length * 14 + 20));
            offset += length + std::size_t(line != std::string_view::npos);
            continue;
        } else if (length < remaining.size()) {
            const auto line = remaining.substr(0, length).rfind('\n');
            if (line != std::string_view::npos && line > 0) length = line + 1;
        }
        if (!length) break;
        form->messageRows_.emplace_back(remaining.substr(0, length));
        offset += length;
    }
    if (config.message.size() > message.size()) form->messageRows_.emplace_back("Additional details omitted.");
    std::string{}.swap(config.message);

    const JuiWin32Window window{sizeof(window), JUI_ABI_VERSION, owner,
        config.title.c_str(), config.workspace ? workspaceView : view, form.get(), 280, 152};
    if (config.workspace) {
        uint32_t scrim = 0x0b0d0fa8;
        jui_theme_color("--workspace-scrim", &scrim);
        if (jui_win32_open_overlay(&window, scrim, &form->window_) != JUI_OK) return {};
    } else if (jui_win32_open_dialog(&window, &form->window_) != JUI_OK) return {};
    if (auto *theme = jui_theme_get(); theme && jui_win32_set_stylesheet(form->window_, theme) != JUI_OK) return {};
    if ((config.modal && jui_win32_modal(form->window_, 1) != JUI_OK) ||
        jui_win32_window_events(form->window_, lifecycle, form.get()) != JUI_OK) return {};
    jui_win32_focus(form->window_, !config.workspace && config.primaryFocus ? 1 : 0);
    return form;
}

std::optional<PromptResult> Prompt::run(void *owner, PromptOptions options) {
    // Keep synchronous callers inside JUI's owner-thread modal loop.
    options.modal = true;
    auto prompt = open(owner, std::move(options), {}, nullptr);
    if (!prompt || jui_win32_wait_modal(prompt->window_) != JUI_OK) return std::nullopt;
    return prompt->result();
}

std::optional<PromptResult> Prompt::result() const {
    if (!accepted_) return std::nullopt;
    return PromptResult{*accepted_, input_.empty() ? std::string{} : std::string(input_.data()), options_.selected};
}

Prompt::~Prompt() {
    if (window_) {
        jui_win32_window_events(window_, nullptr, nullptr);
        jui_win32_destroy(window_);
    }
    jui_dispatch_release(dispatch_);
}

bool Prompt::isOpen() const { return jui_win32_hwnd(window_) != nullptr; }

Prompt& Prompt::self() { return *static_cast<Prompt *>(jui_state()); }
void Prompt::accept() { self().accepted_ = jui_event_tag(); jui_close(); }
void Prompt::submit() { self().accepted_ = 0; jui_close(); }

void Prompt::content() {
    auto& form = self();
    if (form.virtualMessage_) {
        const JuiListModel model{sizeof(model), JUI_ABI_VERSION,
            std::uint32_t(form.messageRows_.size()), 24, 1, &form,
            [](void *state, std::uint32_t row, JuiListRow *out) -> int {
                const auto& rows = static_cast<Prompt *>(state)->messageRows_;
                if (row >= rows.size()) return 0;
                *out = {rows[row].c_str(), std::uint32_t(rows[row].size()), 0};
                return 1;
            }, nullptr, 0, &form.messageX_, form.messageWidth_};
        jui_list("Message details", &model, &form.messageSelection_, &form.messageScroll_);
    } else {
        for (const auto& row : form.messageRows_) jui_text(row.c_str());
    }
    if (!form.input_.empty()) {
        jui_input(form.options_.field.c_str(), form.input_.data(), form.input_.size());
        jui_on_submit(submit);
    } else if (!form.choiceLabels_.empty()) {
        jui_choice(form.options_.field.c_str(), form.choiceLabels_.data(),
                   std::uint32_t(form.choiceLabels_.size()), &form.options_.selected);
    } else if (!form.options_.choices.empty()) {
        const JuiListModel model{sizeof(model), JUI_ABI_VERSION,
            std::uint32_t(form.options_.choices.size()), 26, 1, &form,
            [](void *state, std::uint32_t row, JuiListRow *out) -> int {
                const auto& items = static_cast<Prompt *>(state)->options_.choices;
                if (row >= items.size()) return 0;
                *out = {items[row].c_str(), std::uint32_t(items[row].size()), 0};
                return 1;
            }, nullptr};
        jui_list(form.options_.field.c_str(), &model, &form.options_.selected, &form.choiceScroll_);
    }
}

void Prompt::view() {
    auto& form = self();
    const bool detail = form.messageRows_.size() > 1 ||
        (!form.messageRows_.empty() && form.messageRows_.front().size() > 420);
    const bool list = !form.options_.choices.empty() && form.choiceLabels_.empty();
    const bool input = !form.input_.empty() || !form.options_.choices.empty();
    jui_window_size(detail || list || form.options_.buttons.size() > 1 ? 510.f : 382.f,
        detail || list ? 360.f : input ? 200.f : 182.f);
    jui_window_padding(14);
    jui_title(form.options_.title.c_str());
    if (detail || list) {
        jui_scroll(content);
        jui_scroll_position(&form.bodyScroll_);
        jui_fill();
    } else content();
    jui_row(actions);
    jui_align_right();
}

void Prompt::workspaceBody() {
    auto &form = self();
    content();
    const auto &context = *form.options_.workspace;
    if (!context.path.empty()) {
        jui_text(context.path.c_str());
        jui_class("workspace-decision-path");
        jui_fill();
    }
    if (!context.detail.empty()) {
        jui_text(context.detail.c_str());
        jui_class("workspace-decision-detail");
    }
}

void Prompt::workspaceCard() {
    auto &form = self();
    jui_container("workspace-decision");
    jui_title(form.options_.title.c_str());
    jui_class("workspace-decision-title");
    jui_scroll(workspaceBody);
    jui_class("workspace-decision-body");
    jui_scroll_position(&form.bodyScroll_);
    jui_fill();
    jui_row(actions);
    jui_class("workspace-decision-actions");
    jui_align_right();
    jui_end();
    if (!jui_theme_token("--workspace-scrim")) jui_background("#1b1d21");
    jui_width(478);
}

void Prompt::workspaceView() {
    jui_window_padding(12);
    centeredStack(workspaceCard);
    jui_fill();
}

void Prompt::actions() {
    auto &form = self();
    if (form.options_.cancel) {
        jui_button("Cancel", [] { jui_close(); });
        if (form.options_.workspace) jui_class("workspace-decision-cancel");
    }
    for (std::size_t i = form.options_.buttons.size(); i-- > 0;) {
        const auto& button = form.options_.buttons[i];
        jui_button(button.label.c_str(), accept);
        jui_tag(i);
        if (button.destructive) jui_class("danger");
        else if (form.options_.workspace) jui_class("workspace-decision-approve");
        else if (i == 0) jui_class("primary");
    }
}

int Prompt::lifecycle(void *context, std::uint32_t event) {
    if (event != JUI_WINDOW_CLOSED) return 1;
    auto& form = *static_cast<Prompt *>(context);
    // Resume the caller after the native modal restores its owner's focus.
    if (!form.finish_) return 1;
    struct Completion { Finish finish; std::optional<PromptResult> value; };
    auto completion = std::make_unique<Completion>(Completion{std::move(form.finish_), form.result()});
    if (jui_dispatch_post(form.dispatch_, [](void *state) {
            auto &completion = *static_cast<Completion *>(state);
            completion.finish(std::move(completion.value));
        }, completion.get(), [](void *state) { delete static_cast<Completion *>(state); }) == JGE_OK)
        completion.release();
    return 1;
}
}
