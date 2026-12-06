#pragma once
#include "host/Window.h"

namespace jui {
struct ListTarget { Index index=none; uint32_t row=0, column=none; };
// Virtual child IDs extend the existing flat MSAA tree. No provider or Node
// allocation is required per model row, including offscreen rows.
bool listTarget(const JuiWindow *, VARIANT, ListTarget &) noexcept;
LONG listChildId(const JuiWindow &, Index list, uint32_t row, uint32_t column = none) noexcept;
LONG accessibleCount(const JuiWindow *) noexcept;
HRESULT listName(const JuiWindow &, ListTarget, BSTR *) noexcept;
LONG listRole(const JuiWindow &, ListTarget) noexcept;
LONG listState(const JuiWindow &, ListTarget) noexcept;
Rect listBounds(const JuiWindow &, ListTarget) noexcept;
}
