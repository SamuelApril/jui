#pragma once
#include "View.h"

namespace jui {
inline constexpr float tabHeight = 32;
inline constexpr float tabOverflowWidth = 30;
inline constexpr float tabCloseWidth = 22;
inline constexpr float tabPadding = 10;
inline constexpr float tabIconSize = 16;
inline constexpr float tabIconGap = 4;
inline constexpr float tabDetailGap = 4;

struct TabLayout {
    uint32_t first = 0, end = 0;
    float usable = 0, scale = 1;
    Rect overflow{};
};

const TabItem &tabItem(const Tree &, const Node &, uint32_t) noexcept;
bool tabEnabled(const Tree &, const Node &, uint32_t) noexcept;
bool tabClosable(const Tree &, const Node &, uint32_t) noexcept;
TabLayout tabLayout(const Tree &, const Node &) noexcept;
Rect tabBounds(const Tree &, const Node &, const TabLayout &, uint32_t) noexcept;
Rect tabCloseBounds(Rect) noexcept;
uint32_t tabAt(const Tree &, const Node &, const TabLayout &, float, float) noexcept;
}
