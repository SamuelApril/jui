#pragma once
#include "OwnerCapture.h"

#include <windows.h>
#include <oleacc.h>
#include <jui.h>
#include <memory>
#include <chrono>
#include "frames/FrameSchedule.h"
#include "render/Scene.h"
#include "styles/Styles.h"

namespace jui { struct ChoicePopup; HWND eventWindow() noexcept; bool enabledWindow(HWND) noexcept;
// DirectWrite gamma, contrast and ClearType settings for a window's monitor.
JuiTextRenderParams monitorText(HWND window) noexcept;
bool systemAnimations() noexcept;
int openOwnerOverlay(const JuiWin32Window &desc, Color scrim, JuiWindow **out); }

struct JuiWindow {
    std::shared_ptr<jui::Graphics> graphics;
    std::unique_ptr<jui::Scene> scene;
    JgeSurface *surface = nullptr;
    jui::FrameSchedule frameSchedule;
    jui::Tree view, next;
    bool presented = false; // A frame has reached the swapchain; erase no longer paints.
    std::unique_ptr<jui::WindowStyles> styles;
    std::unique_ptr<jui::ChoicePopup> choicePopup;
    JuiWindowEvent windowEvent = nullptr;
    JuiWindowCommand command = nullptr;
    uintptr_t commandTicket = 0;
    void *windowEventState = nullptr;
    JuiWindowTraverse traverse = nullptr;
    void *traverseState = nullptr;
    std::wstring choicePrefix;
    ULONGLONG choicePrefixTime = 0;
    std::vector<HWND> modalOwners;
    jui::Index horizontalDrag=jui::none;
    float horizontalStart=0,horizontalPointer=0;
    bool popup = false;
    std::optional<jui::Color> overlayScrim;
    // An in-window dialog: a captionless card centered over the owner's client
    // area that follows the owner, instead of a separate captioned window.
    bool ownerDialog = false;
    bool dialogBounds(RECT &out) const noexcept;
    void fitOwnerOverlay() noexcept;
    jui::ChoicePopup *choiceOwner = nullptr;
    RECT popupBounds{};
    jui::Size preferred{};
    jui::Size minimum{};
    std::wstring caption;
    JuiView screen = nullptr;
    void *state = nullptr;
    HWND handle = nullptr;
    HWND parent = nullptr;
    HWND topOwner = nullptr;
    HWND popupFocus = nullptr; // Restore only after a focused popup closes.
    DWORD owner = GetCurrentThreadId();
    float scale = 1;
    uint32_t width = 0, height = 0;
    // Client geometry can advance ahead of the GPU target.
    uint32_t targetWidth = 0, targetHeight = 0;
    // A failed resize can release the target even when its old size is retained.
    bool targetValid = true, targetRetryIssued = false;
    bool deviceRecoveryPending = false, deviceRecoveryIssued = false;
    float arrangedScale = 0;
    jui::Index hovered = jui::none, focused = jui::none;
    JuiTooltip *tooltip = nullptr;
    jui::Index tipNode = jui::none; // Item whose jui_tooltip text is registered.
    uint32_t tipRow = jui::none, tipColumn = jui::none;
    jui::Index mouseDown = jui::none, keyDown = jui::none;
    WPARAM actionKey = 0;
    int status = JUI_OK;
    bool keyboardFocus = false, focusByKeyboard = true;
    jui::Index visibleFocus() const noexcept {
        return keyboardFocus && (focusByKeyboard || editNode()) ? focused : jui::none;
    }
    bool dirty = true, prepared = false, ownsLoop = false, inCallback = false;
    // A top-level window whose sheet asks for a system material opens with a
    // transparent composition surface (Backdrop.cpp).
    bool transparent = false;
    jui::WindowBackdrop material = jui::WindowBackdrop::none;
    IAccessible *accessible = nullptr;
    char *editing = nullptr;
    uint32_t caret = 0, anchor = 0;
    JuiWin32Input inputState{sizeof(inputState), JUI_ABI_VERSION, JUI_INPUT_TEXT_OFF, 0, false, false};
    jui::Index inputFocus = jui::none;
    float editOffset = 0;
    // Text areas: vertical scroll of the focused area, and the column that
    // Up/Down keep while moving across shorter lines (negative: none).
    float editOffsetY = 0, editColumn = -1;
    jui::Index draggingScroll = jui::none;
    float dragY = 0, dragScroll = 0;
    struct TablePress {
        jui::Index table = jui::none;
        uint32_t column = jui::none;
        uint32_t *selection = nullptr;
        float x = 0;
        bool resizing = false;
    } tablePress;
    bool tableDoubleClick = false;
    uint32_t pressedTab = jui::none;
    float tabPressX = 0;
    // Divider drag: the divider, the pointer coordinate along its axis and
    // the extent when the drag began (restored by Escape).
    jui::Index dividerDrag = jui::none, pendingDividerLayout = jui::none;
    void flushDividerLayout() noexcept;
    // A JUI_DIVIDER_BATCHED drag keeps its capture across app refreshes.
    bool batchedDivider() const noexcept;
    float pendingDividerExtent = 0;
    float dividerPointer = 0, dividerStart = 0;
    std::vector<int32_t> dividerWeights; // Prior weighted shares for Escape.
    // Scrubby label (jui_scrub) drag. The callback, state and tag are copied
    // at the press, so a refresh during the drag cannot retarget it.
    struct ScrubPress {
        JuiScrubChange change = nullptr;
        void *state = nullptr;
        uintptr_t tag = 0;
        float x = 0;
        bool active = false;
    } scrubPress;
    bool scrubHover = false;
    // Child windows and callbacks placed by jui_slot after the last layout.
    // Kept so a dropped slot is hidden and unchanged rectangles are skipped.
    struct PlacedSlot {
        HWND window;
        JuiSlotPlace place;
        uintptr_t tag;
        RECT area;
        UINT positionFlags = 0; // Pending native placement for this pass; zero is a no-op.
    };
    std::vector<PlacedSlot> placedSlots;
    std::vector<PlacedSlot> slotScratch; // Reuse storage across layout passes.
    // A slot callback may synchronously resize this host through native placement.
    // Do not re-enter layout while the committed slot buffers are being delivered.
    bool placingSlots = false, resizingClient = false;
    bool resizePending = false, showSlotsPending = false, resizeNoticePending = false;
    bool geometryWakePosted = false;
    bool sizingLoop = false; // Between WM_ENTERSIZEMOVE and WM_EXITSIZEMOVE.
    static constexpr UINT geometryWake = WM_APP + 0x94;
    // Liquid glass (`window { backdrop: liquid; }` on an in-window dialog):
    // a live capture of the owner and the client-sized copy of what lies
    // under this window, which the scene's glass slab refracts.
    std::unique_ptr<jui::OwnerCapture> ownerCapture;
    JgeTexture *behind = nullptr;
    uint32_t behindWidth = 0, behindHeight = 0;
    static constexpr UINT captureWake = WM_APP + 0x95;
    bool liquid = false;
    // Where the user dragged a liquid dialog, from its centered position
    // over the owner, in physical pixels; it follows the owner from there.
    POINT dialogOffset{};
    // A drag of the glass in progress: the pointer's screen position and the
    // window's top-left when it started.
    bool movingDialog = false;
    POINT moveGrab{}, moveOrigin{};
    void beginDialogMove() noexcept;
    void moveDialog() noexcept;
    void endDialogMove() noexcept;
    void updateBehind() noexcept;
    void releaseBehind() noexcept;

    ~JuiWindow();
    int open(const wchar_t *title, const JgeRect *region = nullptr) noexcept;
    int refresh(bool *redrawn=nullptr, bool geometryChanged=false) noexcept;
    void prepareStyles(jui::Tree &tree);
    int publishStyles(JuiStylesheet *sheet) noexcept;
    void syncStyles(const std::string &key) noexcept;
    void useStyles(JuiStylesheet *sheet) noexcept;
    void startStyleWatch() noexcept;
    void receiveStyles() noexcept;
    void interactStyles() noexcept;
    void fit() noexcept;
    void invalidate() noexcept;
    void interaction() noexcept;
    void applyBackdrop() noexcept;
    // Theme window colour beneath the top-level window's composition tree.
    void applyRootFill() noexcept;
    uint64_t rootFill = ~0ull; // Last colour sent; ~0 before the first.
    void hoverTip(float x, float y, int32_t pixelX, int32_t pixelY) noexcept;
    void hideTip() noexcept;
    void focus(bool backwards) noexcept;
    void tab(bool backwards) noexcept;
    void focusChanged() noexcept;
    void redraw() noexcept;
    void revealFocus() noexcept;
    bool scroll(jui::Index index, float offset) noexcept;
    jui::Scene::InputState editState() noexcept;
    bool editInput(const JuiInputEvent &event) noexcept;
    void editImeCaret() noexcept;
    void editClick(float x, float y, bool extend) noexcept;
    bool editScroll(float x, float y, float delta) noexcept;
    const jui::Node *editNode() const noexcept;
    LRESULT accessibility(WPARAM word) noexcept;
    void detachAccessibility() noexcept;
    void accessibilityEvent(DWORD event, jui::Index node = jui::none) noexcept;
    void action(jui::Index index) noexcept;
    void openChoice(jui::Index index) noexcept;
    void closeChoice() noexcept;
    void selectChoice(jui::Index index, uint32_t selected) noexcept;
    bool choiceInput(const JuiInputEvent &event) noexcept;
    bool listInput(const JuiInputEvent &event) noexcept;
    bool listHorizontal(const JuiInputEvent &event) noexcept;
    bool scrollHorizontal(jui::Index index,float offset) noexcept;
    void restoreModal() noexcept;
    // Before an active owned window disappears, activate its owner so Windows
    // does not hand the foreground to another application.
    void yieldActivation() noexcept;
    void listAction(jui::Index index, uint32_t row, uint32_t action) noexcept;
    void listCallback(const JuiListModel &, uint32_t, uint32_t, uintptr_t) noexcept;
    bool treeInput(const JuiInputEvent &) noexcept;
    struct TreePress {
        jui::Index node = jui::none;
        uint32_t row = jui::none;
        uint64_t revision = 0;
        float x = 0, y = 0;
        bool dragging = false;
    } treePress;
    void listPointer(jui::Index index, float x, float y, bool activate) noexcept;
    bool tableInput(const JuiInputEvent &) noexcept;
    void tableSort(jui::Index index, uint32_t column) noexcept;
    uint32_t tabPart(jui::Index, float x, float y) const noexcept;
    bool moveTab(jui::Index, uint32_t source, float x, float y) noexcept;
    void hoverTree(jui::Index, float x, float y) noexcept;
    void activateTabPart(jui::Index, uint32_t part) noexcept;
    void closeTab(jui::Index, uint32_t tab) noexcept;
    bool tabsInput(const JuiInputEvent &) noexcept;
    bool dividerInput(const JuiInputEvent &) noexcept;
    bool dividerCursor() noexcept;
    bool scrubInput(const JuiInputEvent &) noexcept;
    bool scrubCursor() noexcept;
    jui::Index scrubAt(float x, float y) const noexcept;
    void moveDivider(jui::Index index, float extent, bool aligned = false) noexcept;
    void dividerChanged(jui::Index index) noexcept;
    void dividerGesture(jui::Index index, bool begin) noexcept;
    // Lay out the current tree again (no describe) and place slot windows.
    void relayout() noexcept;
    void placeSlots(bool showing = false) noexcept;
    void revealRow(jui::Index index, uint32_t row) noexcept;
    bool searchChoice(std::string_view utf8) noexcept;
    int notify(uint32_t event) noexcept;
    void editChanged(JuiClick callback, uintptr_t tag = 0, bool valueChanged = true) noexcept;
    bool selectEditText() noexcept;
    bool queueDeviceRecovery() noexcept;
    void restoreDevice() noexcept;
    bool syncTarget(uint32_t w, uint32_t h) noexcept;
    void resize(bool showing = false) noexcept;
    void resizeClient(bool showing) noexcept;
    void paint() noexcept;
    void geometryFrame() noexcept;
    bool input(UINT message, WPARAM word, LPARAM param, LRESULT &result) noexcept;
    bool routeInput(const JuiInputEvent &event) noexcept;
    static LRESULT CALLBACK procedure(HWND handle, UINT message, WPARAM word, LPARAM param) noexcept;
};
