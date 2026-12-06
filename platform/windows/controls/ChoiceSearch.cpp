#include "Choice.h"
#include <cstring>
#include <limits>

bool JuiWindow::searchChoice(std::string_view utf8) noexcept {
    if (choiceOwner && choiceOwner->source.read) return false;
    if (!choiceOwner && (focused >= view.nodes.size() || view.nodes[focused].kind != jui::Kind::choice ||
        view.nodes[focused].capacity || !view.nodes[focused].interactive())) return false;
    try {
        wchar_t input[63];
        if (utf8.size() > 3 * std::size(input)) return true;
        const auto units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                                               int(utf8.size()), input, int(std::size(input)));
        if (!units) return true;
        const auto now = GetTickCount64();
        const bool repeated = int(choicePrefix.size()) == units &&
            CompareStringOrdinal(choicePrefix.data(), units, input, units, TRUE) == CSTR_EQUAL;
        if (now - choicePrefixTime > 1000 || repeated) choicePrefix.clear();
        choicePrefixTime = now;
        const bool first = choicePrefix.empty();
        if (choicePrefix.size() + size_t(units) <= std::size(input)) choicePrefix.append(input, size_t(units));
        const auto *list = choiceOwner;
        const auto count = list ? uint32_t(list->offsets.size()) : view.nodes[focused].optionCount;
        const auto firstOption = jui::ChoicePopup::firstOption;
        const auto selected = list ? (focused >= firstOption ? focused - firstOption : 0) : *view.nodes[focused].choice;
        if (!count || selected >= count) return true;
        const char *text = list ? list->labels.c_str() : view.text.c_str() + view.nodes[focused].options;
        const auto start = first ? (selected + 1) % count : selected;
        uint32_t best = count, distance = count;
        // Search the packed bounded pool without per-option allocations or
        // retained wide copies. Windows supplies ordinal Unicode case matching.
        wchar_t wide[jui::maxLabel];
        for (uint32_t i = 0; i < count; ++i) {
            const auto bytes = int(std::strlen(text));
            const auto length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, bytes, wide, int(jui::maxLabel));
            const auto order = (i + count - start) % count;
            if (length >= int(choicePrefix.size()) && order < distance &&
                CompareStringOrdinal(wide, int(choicePrefix.size()), choicePrefix.data(), int(choicePrefix.size()), TRUE) == CSTR_EQUAL) {
                best = i; distance = order;
            }
            text += bytes + 1;
        }
        if (best != count) {
            if (list) { focused = firstOption + best; focusChanged(); }
            else selectChoice(focused, best);
        }
    } catch (...) { choicePrefix.clear(); }
    return true;
}
