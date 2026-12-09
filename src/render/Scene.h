#pragma once

#include "TextCache.h"
#include "Motion.h"
#include <array>

struct JuiStylesheet;

namespace jui {
class Graphics {
public:
    JgeDevice *device = nullptr;
    JgePipeline *pipeline = nullptr;
    JgePipeline *lcdPipeline = nullptr; // Dual-source subpixel text; hardware only.
    // Backdrop effects (Effects.hlsl). Created with the device; used only by
    // scenes that declare blur or glass, which then render through a target.
    JgePipeline *glassPipeline = nullptr, *downPipeline = nullptr, *upPipeline = nullptr, *copyPipeline = nullptr;
    JgePipeline *overPipeline = nullptr;  // Copy with premultiplied blending.
    bool hardware = false;
    Text text;

    Graphics() = default;
    Graphics(const Graphics &) = delete;
    ~Graphics();
    JgeStatus open() noexcept;
};

struct Interaction {
    Index hover = none, pressed = none, focus = none;
};

class Scene {
public:
    using Channels = std::array<uint8_t, 4>;
    struct InputState;
    struct Vertex {
        float x, y, u, v;
        Channels color, border;
        float first, count;                  // Text atlas range, or a shape mode (<= 0).
        float halfWidth, halfHeight, radius, borderWidth;
        Channels color2;                     // Second gradient stop.
        float extraX, extraY;                // Gradient vector, shadow sigma, glass depth/bevel.
    };
    // How a filled rounded shape looks: what JSS paint properties resolve to.
    struct Surface {
        Color fill = 0, fill2 = 0;
        bool gradient = false;
        float angle = 180;
        Color border = 0;
        float borderWidth = 0, radius = 0;
    };
private:
    struct Control {
        Index first = none;
        Color background = 0, border = 0;
        bool enabled = false, customState = false;
        // Retained ranges permit color edits without rebuilding text/geometry.
        Index backgroundFirst = none, textFirst = 0, textEnd = 0;
        Color background2 = 0;  // Gradient end, shaded with the start on hover.
        float borderWidth = 0;  // Logical ring width kept through focus changes.
    };
    // A blur or glass item: everything drawn before it is its backdrop.
    // clear: liquid glass with no frost refracts a sharp copy of the backdrop.
    // frosted: a clear slab with a blurred body (the liquid window).
    struct Layer { Index first; float radius; bool clear; bool frosted = false; };
    TextCache labels;
    std::vector<Vertex> vertices;
    std::vector<Control> controls;
    std::vector<float> alpha;   // Effective opacity per node (inherited).
    std::vector<Layer> layers;
    Index fullscreen = none;    // Six vertices covering the target, for effect passes.
    Graphics &gpu;
    JuiTextRenderParams policy{};
    bool subpixel = false;
    JgeVertexBuffer *buffer = nullptr;
    uint32_t capacity = 0;
    // Composition targets, allocated only while a scene has backdrop layers.
    JgeTexture *frameTarget = nullptr;
    JgeTexture *sharpTarget = nullptr;  // Only while a clear glass layer exists.
    std::array<JgeTexture *, 6> levels{};
    uint32_t targetWidth = 0, targetHeight = 0;
    Interaction previous{};
    uint32_t width = 0, height = 0;
    Rect scissor{};
    float scale = 1;
    bool changed = true;
    Palette palette{};
    const JuiStylesheet *sheet = nullptr;
    // Transitions: one Motion per item that declares one, kept across
    // arrangements so a changed look starts from the one on screen.
    std::vector<Motion> motions;
    Interaction state{};        // Latest interaction; survives arrangement.
    double clock = 0;           // Motion time of the frame being built.
    uint32_t arrangement = 0;
    bool animate = true;        // The system's client-area animation setting.
    bool translucent = false;   // Window pixels blend over a system backdrop.
    float slabRadius = 0, slabMargin = 0;
    const JgeTexture *behind = nullptr;
    void slab(Color tint);
    std::optional<Color> clearOverride; // Owner overlays supply a composited scrim.
    Color backdrop = 0;         // What the frame clears to: the window surface.

    void quad(Rect clip, float x, float y, Channels color, float first, float count,
              float halfWidth, float halfHeight, float radius, float localScale = 1);
    void rectangle(Rect box, Color color, float radius);
    void surface(Rect box, const Surface &look);
    void shadow(Rect box, const Node &node, float radius, float opacity);
    void glass(Rect box, const Node &node, float radius, float opacity);
    void checkMark(Rect box, Color color);
    void drawLabel(const Label &label, Rect box, float x, float y, Color color);
    void shade(Index index, Interaction input) noexcept;
    Motion *motionOf(Index index) noexcept;
    // The look an item's state asks for, after the control's defaults.
    Paint target(const Node &node) const noexcept;
    float shadeTarget(Index index) const noexcept;
    Color defaultFill(const Node &node) const noexcept;
    Color labelColor(const Node &node) const noexcept;
    JgeStatus listRows(const Tree &tree, Index index);
    JgeStatus tableRows(const Tree &tree, const Node &node, Rect body, Color fill);
    JgeStatus tabStrip(const Tree &, Index);
    JgeStatus fitLabel(std::string_view, float room, Font, bool middle, bool truncated, const Label *&);
    JgeStatus arrangeContents(const Tree &, uint32_t, uint32_t, float, struct InputState);
    JgeStatus composeTargets() noexcept;
    JgeStatus blur(float radius, const JgeTexture *input = nullptr) noexcept;
    void releaseTargets() noexcept;
public:
    explicit Scene(Graphics &graphics) noexcept : gpu(graphics) {}
    // The monitor's text policy. Call before layout; subpixel coverage is
    // chosen here so rasterization and blending always agree.
    void textPolicy(const JuiTextRenderParams &text) noexcept;
    // The window's active stylesheet; its palette tokens theme built-in
    // controls. The window keeps the sheet alive while it is set.
    void theme(const JuiStylesheet *styles) noexcept { sheet = styles; }
    // Off when Windows "Animation effects" is off: transitions then jump.
    void animations(bool enabled) noexcept { animate = enabled; }
    // A transparent surface keeps alpha and draws grayscale text, since
    // subpixel coverage needs a known opaque background.
    void transparent(bool enabled) noexcept { translucent = enabled; }
    // A liquid window: the whole window is one floating glass slab with this
    // corner radius, inset by margin (dp) for its shadow; 0 turns it off.
    // behind is what lies under the window (the captured owner), the size of
    // the target; glass refracts it under everything the window draws.
    void liquidWindow(float radius, float margin) noexcept { slabRadius = radius; slabMargin = radius > 0 ? margin : 0; }
    void behindWindow(const JgeTexture *texture) noexcept { behind = texture; }
    float liquidMargin() const noexcept { return slabMargin; }
    void clearWith(std::optional<Color> color) noexcept { clearOverride = color; }
    // True while a transition still needs another frame. The window then
    // re-arranges and renders each display frame until it settles.
    bool moving() const noexcept;
    ~Scene();
    struct InputState {
        Index focus = none;
        float caret = 0, anchor = 0, offset = 0;
        // Text areas: caret and anchor line tops, line height and vertical offset.
        float caretY = 0, anchorY = 0, line = 0, offsetY = 0;
    };
    JgeStatus layout(Tree &tree, Size &preferred, Size available, float dpiScale, bool measure);
    JgeStatus arrange(const Tree &tree, uint32_t pixelsWide, uint32_t pixelsHigh, float dpiScale,
                      InputState input);
    bool interact(Interaction input) noexcept;
    // False requests a geometry rebuild when a previously absent fill is added.
    bool repaint(const Tree &tree, const Index *nodes, size_t count) noexcept;
    // Text policy comes from jui_win32_text_parameters for the window's monitor.
    JgeStatus render(JgeSurface *surface) noexcept;
};
}
