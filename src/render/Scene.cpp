#include "Scene.h"
#include "layout/Layout.h"
#include "style/Stylesheet.h"
#include "JuiScene_ps.h"
#include "JuiSceneLcd_ps.h"
#include "JuiScene_vs.h"
#include "JuiCopy_ps.h"
#include "JuiBlurDown_ps.h"
#include "JuiBlurUp_ps.h"
#include "JuiGlass_ps.h"
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace jui {
namespace {
constexpr float pi = 3.14159265f;
Scene::Channels rgba(Color color) noexcept {
    return {uint8_t(color >> 24), uint8_t(color >> 16), uint8_t(color >> 8), uint8_t(color)};
}
// Clear values are premultiplied like everything else the scene blends; an
// opaque color is unchanged, a translucent window keeps its alpha.
JgeColor clearColor(Color color) noexcept {
    const auto c = rgba(color);
    const float a = c[3] / 255.f;
    return {c[0] / 255.f * a, c[1] / 255.f * a, c[2] / 255.f * a, a};
}
Rect intersect(Rect a, Rect b) noexcept {
    const auto x = std::max(a.x, b.x), y = std::max(a.y, b.y);
    return {x, y, std::min(a.x + a.width, b.x + b.width) - x,
                  std::min(a.y + a.height, b.y + b.height) - y};
}
// Opacity multiplies a color's alpha; an item's opacity covers its subtree.
Color fade(Color color, float opacity) noexcept {
    if (opacity >= 1) return color;
    return (color & ~Color(255)) | Color(std::lround(float(color & 255) * std::max(0.f, opacity)));
}
// Effect shape modes carried in Vertex::count (see Scene.hlsl).
constexpr float shapeMode = 0, checkMode = -1, shadowMode = -2, glassMode = -3;
}

Graphics::~Graphics() {
    for (auto *item : {pipeline, lcdPipeline, glassPipeline, downPipeline, upPipeline, copyPipeline, overPipeline})
        if (item) jge_pipeline_destroy(item);
    if (device)
        jge_device_release(device);
}

JgeStatus Graphics::open() noexcept {
    const JgeDeviceDesc deviceDesc{sizeof(deviceDesc), JGE_ABI_VERSION, JGE_BACKEND_AUTO, JGE_ADAPTER_HARDWARE};
    if (const auto result = jge_device_create(&deviceDesc, &device); result != JGE_OK)
        return result;
    using Vertex = Scene::Vertex;
    constexpr JgeVertexAttribute attributes[] = {
        {offsetof(Vertex, x), JGE_VERTEX_FLOAT2}, {offsetof(Vertex, u), JGE_VERTEX_FLOAT2},
        {offsetof(Vertex, color), JGE_VERTEX_UNORM8X4}, {offsetof(Vertex, border), JGE_VERTEX_UNORM8X4},
        {offsetof(Vertex, first), JGE_VERTEX_FLOAT2}, {offsetof(Vertex, halfWidth), JGE_VERTEX_FLOAT4},
        {offsetof(Vertex, color2), JGE_VERTEX_UNORM8X4}, {offsetof(Vertex, extraX), JGE_VERTEX_FLOAT2}};
    const JgePipelineDesc pipelineDesc{sizeof(pipelineDesc), JGE_ABI_VERSION,
        {jui_scene_vs, sizeof(jui_scene_vs), JGE_SHADER_DXBC}, {jui_scene_ps, sizeof(jui_scene_ps), JGE_SHADER_DXBC},
        attributes, uint32_t(std::size(attributes)), sizeof(Vertex), JGE_BLEND_PREMULTIPLIED, JGE_FILTER_NEAREST};
    if (FAILED(text.open()))
        return JGE_PLATFORM_ERROR;
    if (const auto result = jge_pipeline_create(device, &pipelineDesc, &pipeline); result != JGE_OK)
        return result;
    JgeDeviceInfo info{sizeof(info), JGE_ABI_VERSION};
    hardware = jge_device_info(device, &info) == JGE_OK && info.adapter == JGE_ADAPTER_HARDWARE;
    if (hardware) {
        // Same geometry; the pixel shader also writes per-channel coverage
        // to the second blend source. Without it the scene stays grayscale.
        auto lcd = pipelineDesc;
        lcd.fragment = {jui_scene_lcd_ps, sizeof(jui_scene_lcd_ps), JGE_SHADER_DXBC};
        lcd.blend = JGE_BLEND_LCD;
        if (jge_pipeline_create(device, &lcd, &lcdPipeline) != JGE_OK) lcdPipeline = nullptr;
    }
    // Effects share the vertex stage. A missing effect pipeline only turns
    // blur and glass into their flat tint; the scene still renders.
    const auto effect = [&](const void *code, size_t bytes, JgeBlendMode blend, JgeFilter filter, JgePipeline *&out) {
        auto desc = pipelineDesc;
        desc.fragment = {code, bytes, JGE_SHADER_DXBC};
        desc.blend = blend;
        desc.filter = filter;
        if (jge_pipeline_create(device, &desc, &out) != JGE_OK) out = nullptr;
    };
    effect(jui_copy_ps, sizeof(jui_copy_ps), JGE_BLEND_REPLACE, JGE_FILTER_NEAREST, copyPipeline);
    effect(jui_copy_ps, sizeof(jui_copy_ps), JGE_BLEND_PREMULTIPLIED, JGE_FILTER_NEAREST, overPipeline);
    effect(jui_blur_down_ps, sizeof(jui_blur_down_ps), JGE_BLEND_REPLACE, JGE_FILTER_LINEAR, downPipeline);
    effect(jui_blur_up_ps, sizeof(jui_blur_up_ps), JGE_BLEND_REPLACE, JGE_FILTER_LINEAR, upPipeline);
    effect(jui_glass_ps, sizeof(jui_glass_ps), JGE_BLEND_PREMULTIPLIED, JGE_FILTER_LINEAR, glassPipeline);
    if (!copyPipeline || !downPipeline || !upPipeline || !glassPipeline || !overPipeline) {
        for (auto **item : {&copyPipeline, &downPipeline, &upPipeline, &glassPipeline, &overPipeline})
            if (*item) { jge_pipeline_destroy(*item); *item = nullptr; }
    }
    return JGE_OK;
}

Scene::~Scene() {
    releaseTargets();
    if (buffer)
        jge_vertex_buffer_destroy(buffer);
}

void Scene::releaseTargets() noexcept {
    if (frameTarget) jge_texture_destroy(frameTarget);
    frameTarget = nullptr;
    if (sharpTarget) jge_texture_destroy(sharpTarget);
    sharpTarget = nullptr;
    for (auto &level : levels) {
        if (level) jge_texture_destroy(level);
        level = nullptr;
    }
    targetWidth = targetHeight = 0;
}

void Scene::textPolicy(const JuiTextRenderParams &text) noexcept {
    const bool finite = std::isfinite(text.grayscale_contrast) && std::isfinite(text.contrast) &&
        std::isfinite(text.cleartype_level) &&
        std::all_of(std::begin(text.gamma_ratios), std::end(text.gamma_ratios), [](float v) { return std::isfinite(v); });
    policy = finite ? text : JuiTextRenderParams{};
    // Opaque scene backgrounds make subpixel coverage valid, as in the painter.
    subpixel = gpu.lcdPipeline && !translucent && policy.cleartype_level > 0 &&
        (policy.pixel_geometry == 1 || policy.pixel_geometry == 2);
}

JgeStatus Scene::layout(Tree &tree, Size &preferred, Size available, float dpiScale, bool measure) {
    labels.setMode(dpiScale, subpixel);
    struct Measurement { Text &font; TextCache *cache; JgeStatus result = JGE_OK; } context{gpu.text, &labels};
    const Layout text{[](void *pointer, const char *value, uint32_t bytes, Font font, float wrapWidth) -> Size {
        auto &measure = *static_cast<Measurement *>(pointer);
        if (measure.result != JGE_OK)
            return {};
        const Label *label = nullptr;
        measure.result = measure.cache->get(measure.font, {value, bytes}, font, wrapWidth, label);
        return label ? label->size : Size{};
    }, &context};
    // A liquid window lays its content out inside the slab.
    struct Inset {
        Tree &tree; float saved;
        ~Inset() { tree.padding = saved; }
    } inset{tree, tree.padding};
    tree.padding += slabMargin;
    const auto place = [&](bool natural) {
        if (natural)
            preferred = measureTree(tree, text);
        if (available.width > 0 && context.result == JGE_OK)
            placeTree(tree, available, text);
        if (context.result == JGE_OK) {
            for (const auto &node : tree.nodes) {
                if ((node.kind == Kind::input && node.valueLength && !Tree::longInput(node)) ||
                    node.kind == Kind::choice)
                    text.measure(text.context, tree.inputText(node).data(), node.valueLength, fontOf(node), 0);
            }
        }
    };
    place(measure);
    if (context.result == JGE_LIMIT) {
        TextCache candidate;
        candidate.setMode(dpiScale, subpixel);
        context.cache = &candidate;
        context.result = JGE_OK;
        place(true);
        if (context.result == JGE_OK)
            labels.replaceEntries(candidate);
    }
    return context.result;
}

void Scene::quad(Rect clip, float x, float y, Channels color, float first, float count,
                 float halfWidth, float halfHeight, float radius, float localScale) {
    clip = intersect(clip, scissor);
    if (clip.width <= 0 || clip.height <= 0)
        return;
    const auto vertex = [&](float px, float py) -> Vertex {
        return {px * (2 * scale / float(width)) - 1, 1 - py * (2 * scale / float(height)),
                (px - x) * localScale, (py - y) * localScale, color, {}, first, count, halfWidth, halfHeight, radius, 0,
                color, 0, 0};
    };
    const auto a = vertex(clip.x, clip.y), b = vertex(clip.x + clip.width, clip.y);
    const auto c = vertex(clip.x, clip.y + clip.height), d = vertex(clip.x + clip.width, clip.y + clip.height);
    vertices.insert(vertices.end(), {a, b, c, c, b, d});
}

// A rounded fill with optional two-stop gradient and a border of any width.
void Scene::surface(Rect box, const Surface &look) {
    if (box.width <= 0 || box.height <= 0)
        return;
    const auto hw = box.width * .5f, hh = box.height * .5f;
    const auto aa = 1 / scale;
    const auto first = vertices.size();
    quad({box.x - aa, box.y - aa, box.width + 2 * aa, box.height + 2 * aa},
         box.x + hw, box.y + hh, rgba(look.fill), 0, shapeMode, hw, hh, std::min({look.radius, hw, hh}));
    if (first == vertices.size()) return;
    float gx = 0, gy = 0;
    if (look.gradient) {
        // CSS gradient line: through the center, long enough that the
        // corners reach the end stops. t = 0.5 + dot(local, g).
        const float angle = look.angle * pi / 180, sx = std::sin(angle), cy = -std::cos(angle);
        const float extent = 2 * (std::abs(hw * sx) + std::abs(hh * cy));
        if (extent > 0) { gx = sx / extent; gy = cy / extent; }
    }
    const auto border = rgba(look.border), second = rgba(look.gradient ? look.fill2 : look.fill);
    for (auto v = first; v < vertices.size(); ++v) {
        vertices[v].border = border;
        vertices[v].borderWidth = look.borderWidth;
        vertices[v].color2 = second;
        vertices[v].extraX = gx;
        vertices[v].extraY = gy;
    }
}

void Scene::rectangle(Rect box, Color color, float radius) {
    surface(box, {color, color, false, 180, 0, 0, radius});
}

// One CSS box shadow under the item: offset, spread and a Gaussian blur.
void Scene::shadow(Rect box, const Node &node, float radius, float opacity) {
    const auto color = fade(node.shadow, opacity);
    if (!(color & 255)) return;
    const float sigma = std::max(.5f, node.shadowBlur * .5f), spread = node.shadowSpread;
    const Rect cast{box.x + node.shadowX - spread, box.y + node.shadowY - spread,
                    box.width + 2 * spread, box.height + 2 * spread};
    if (cast.width <= 0 || cast.height <= 0) return;
    const float hw = cast.width * .5f, hh = cast.height * .5f, reach = 3 * sigma;
    const auto first = vertices.size();
    quad({cast.x - reach, cast.y - reach, cast.width + 2 * reach, cast.height + 2 * reach},
         cast.x + hw, cast.y + hh, rgba(color), 0, shadowMode, hw, hh, std::clamp(radius + spread, 0.f, std::min(hw, hh)));
    for (auto v = first; v < vertices.size(); ++v) {
        vertices[v].extraX = sigma;
        vertices[v].first = node.shadowX;   // Item offset, for the cut-out
        vertices[v].extraY = node.shadowY;  // under the item (Scene.hlsl).
        vertices[v].borderWidth = spread;
    }
}

// Blur or liquid glass: the backdrop is everything drawn before this item.
void Scene::glass(Rect box, const Node &node, float radius, float opacity) {
    const bool liquid = node.backdrop == Backdrop::glass;
    // Without effect pipelines, blur degrades to a translucent tint.
    const Color tint = node.hasBackground ? node.background : ((palette.window & ~Color(255)) | (liquid ? 0x30 : 0x60));
    if (!gpu.glassPipeline) {
        Surface look;
        look.fill = look.fill2 = fade(tint | 0xc0, opacity);
        look.radius = radius;
        surface(box, look);
        return;
    }
    const float hw = box.width * .5f, hh = box.height * .5f, aa = 1 / scale;
    if (hw <= 0 || hh <= 0) return;
    const auto first = Index(vertices.size());
    quad({box.x - aa, box.y - aa, box.width + 2 * aa, box.height + 2 * aa}, box.x + hw, box.y + hh,
         rgba(fade(tint, opacity)), 0, glassMode, hw, hh, std::min({radius, hw, hh}));
    if (first == vertices.size()) return;
    layers.push_back({first, node.backdropRadius, liquid && node.backdropRadius <= 0});
    const auto rim = rgba(liquid ? fade(0xffffff8cu, opacity) : 0u);
    const float shortest = std::min(hw, hh);
    for (auto v = first; v < vertices.size(); ++v) {
        vertices[v].border = rim;
        // A lens in proportion to the panel: the bevel is the rim band that
        // bends light, the thickness how far the bent rays travel.
        vertices[v].extraX = liquid ? std::min(26.f, shortest * .5f) : 0.f;   // glass thickness
        vertices[v].extraY = std::min(28.f, shortest * .55f);                 // bevel width
        vertices[v].color2 = {};                                              // no frost
    }
}

namespace {
// Process-wide liquid-glass tuning (jui_glass_tuning), read on the UI thread.
JuiGlassTuning glassTuning{sizeof(JuiGlassTuning), 1, 24, 1, 1};
}

// The liquid window's slab: a contact shadow, then clear glass over the whole
// window less its margin. Its middle is frosted and tinted just enough for
// dialog text to read over any workspace; its rim stays clear and bends what
// is behind the window. Everything the window draws sits on top of it.
void Scene::slab(Color tint) {
    const float wide = float(width) / scale, high = float(height) / scale;
    const Rect box{slabMargin, slabMargin, wide - 2 * slabMargin, high - 2 * slabMargin};
    if (box.width <= 0 || box.height <= 0) return;
    Node node{};
    node.shadowY = slabMargin * .35f;
    node.shadowBlur = slabMargin * .9f;
    node.shadow = 0x0000006b;
    shadow(box, node, slabRadius, 1);
    node.backdrop = Backdrop::glass;
    node.backdropRadius = 0;
    node.hasBackground = true;
    const float strength = std::clamp(float(tint & 255) * glassTuning.tint, 0.f, 255.f);
    node.background = (tint & ~Color(255)) | Color(std::lround(strength));
    const auto first = Index(vertices.size());
    glass(box, node, slabRadius, 1);
    if (!layers.empty() && layers.back().first == first) {
        layers.back().frosted = glassTuning.frost > 0;  // A blurred body under a clear rim.
        layers.back().radius = glassTuning.frost;
    }
    const auto light = uint8_t(std::clamp(140.f * glassTuning.light, 0.f, 255.f));
    for (auto v = first; v < vertices.size(); ++v) {
        vertices[v].border[3] = light;
        vertices[v].extraX = std::min(30.f, std::min(box.width, box.height) * .25f) * glassTuning.refraction;
        vertices[v].extraY = std::min(34.f, slabRadius * 1.3f);
    }
}

void Scene::checkMark(Rect box, Color color) {
    // A fixed check mark in logical coordinates. The pixel shader computes
    // the covered portion of each pixel as it does for the other shapes.
    quad(box, box.x, box.y, rgba(color), 0, checkMode, box.width, box.height, 0);
}

void Scene::drawLabel(const Label &label, Rect box, float x, float y, Color color) {
    x = std::round(x * scale) / scale;
    y = std::round(y * scale) / scale;
    for (const auto &run : label.runs) {
        const Rect cover{x + float(run.left) / scale, y + float(run.top) / scale,
                         float(run.width) / scale, float(run.height) / scale};
        // Keep the mask's pixel origin even when the control clips its ink.
        quad(intersect(cover, box), cover.x, cover.y, rgba(color), float(run.first),
             float(run.width), 0, 0, 0, scale);
    }
}

JgeStatus Scene::arrangeContents(const Tree &tree, uint32_t pixelsWide, uint32_t pixelsHigh, float dpiScale,
                         InputState input) {
    width = pixelsWide;
    height = pixelsHigh;
    scale = dpiScale;
    palette = tree.palette;
    themePalette(sheet, palette);
    // The window surface: the sheet's window background over a material,
    // otherwise the opaque window role.
    backdrop = clearOverride.value_or(
        translucent && sheet && sheet->hasWindowBackground ? sheet->windowBackground : palette.window);
    vertices.clear();
    layers.clear();
    fullscreen = none;
    if (slabRadius > 0) {
        // The slab replaces the window fill: outside it the window is clear.
        const Color tint = sheet && sheet->hasWindowBackground ? sheet->windowBackground : (palette.window & ~Color(255)) | 0x99;
        backdrop = 0;
        if (width && height) {
            scissor = {0, 0, float(width) / scale, float(height) / scale};
            slab(tint);
        }
    }
    controls.assign(tree.nodes.size(), {});
    alpha.assign(tree.nodes.size(), 1.f);
    changed = true;
    previous = {};
    clock = motionClock();
    ++arrangement;
    if (!width || !height || tree.nodes.empty()) {
        motions.clear();
        return JGE_OK;
    }
    alpha[0] = tree.nodes[0].opacity;
    const Rect window{0, 0, float(width) / scale, float(height) / scale};
    Node animated;
    for (Index i = 1; i < tree.nodes.size(); ++i) {
        // An item with a transition draws the look its motion has reached;
        // everything below reads that copy instead of the declared node.
        const Node *declared = &tree.nodes[i];
        if (declared->transition && !isList(declared->kind) && declared->kind != Kind::tabs) {
            auto *motion = motionOf(i);
            auto goal = target(*declared);
            if (!motion || motion->kind != declared->kind) {
                if (!motion) {
                    motions.push_back({});
                    motion = &motions.back();
                }
                *motion = {};
                motion->node = i;
                motion->kind = declared->kind;
                goal.shade = 0;
                goal.focus = i == state.focus ? 1.f : 0.f;
                motion->from = motion->to = goal; // First appearance does not animate.
            } else {
                goal.shade = motion->to.shade;    // Interaction owns these two.
                goal.focus = motion->to.focus;
            }
            motion->time = animate ? float(declared->transition) : 0.f;
            motion->curve = declared->easing;
            motion->seen = arrangement;
            motion->retarget(goal, clock);
            if (motion->running(clock)) {
                const auto look = motion->at(clock);
                animated = *declared;
                animated.hasBackground = declared->hasBackground || (look.fill & 255);
                animated.background = look.fill;
                animated.gradient = look.fill2;
                animated.hasGradient = declared->hasGradient || look.fill2 != look.fill;
                animated.border = look.border;
                animated.borderWidth = look.borderWidth;
                animated.radius = look.radius;
                animated.textColor = look.text;
                animated.hasTextColor = true;
                animated.shadow = look.shadow;
                animated.shadowX = look.shadowX;
                animated.shadowY = look.shadowY;
                animated.shadowBlur = look.shadowBlur;
                animated.shadowSpread = look.shadowSpread;
                animated.opacity = look.opacity;
                declared = &animated;
            }
        }
        const auto &node = *declared;
        const float a = alpha[i] = (node.parent < i ? alpha[node.parent] : 1.f) * node.opacity;
        if (node.clip.width <= 0 || node.clip.height <= 0 || a <= 0)
            continue;
        scissor = node.clip;
        // A group's fill draws before its children, which follow it in the
        // tree. Every fill uses the same geometry pipeline as buttons.
        const auto kind = node.kind;
        auto box = node.box;
        box.y = node.paintY;
        Index backgroundFirst = none;
        // Resolve JSS paint for this item over the control's own defaults,
        // then draw its shadow, backdrop and fill in that order.
        const auto look = [&](Color fill, float radius) {
            Surface result;
            result.fill = fade(fill, a);
            result.fill2 = fade(node.gradient, a);
            result.gradient = node.hasGradient;
            result.angle = node.angle;
            result.radius = node.radius >= 0 ? node.radius : radius;
            if (node.borderWidth >= 0) {
                result.borderWidth = node.borderWidth;
                result.border = fade(node.border, a);
            }
            return result;
        };
        const auto background = [&](Color color, float radius, bool filled = true) {
            const auto shape = look(color, radius);
            if (node.shadow & 255) {
                // A shadow falls outside the item, so it clips to the parent.
                scissor = node.parent < tree.nodes.size() ? tree.nodes[node.parent].clip : window;
                shadow(box, node, shape.radius, a);
                scissor = node.clip;
            }
            if (node.backdrop != Backdrop::none && isGroup(kind)) {
                glass(box, node, shape.radius, a);
                if (shape.borderWidth <= 0) return;
                auto ring = shape;
                ring.fill = ring.fill2 = 0;
                ring.gradient = false;
                surface(box, ring);
                return;
            }
            if (!filled && shape.borderWidth <= 0) return;
            auto drawn = shape;
            if (!filled) drawn.fill = drawn.fill2 = 0;
            const auto first = Index(vertices.size());
            surface(box, drawn);
            if (first != vertices.size()) backgroundFirst = first;
        };
        const bool decorated = node.hasBackground || node.borderWidth > 0 || (node.shadow & 255) ||
                               node.backdrop != Backdrop::none;
        // The built-in border of controls: one device pixel unless JSS sets one.
        const auto controlBorder = [&](Control &control) {
            // Filled (primary, danger) buttons blend their outline into the fill.
            const bool filled = kind == Kind::button && (node.tone == 1 || node.tone == 2) && !node.hasBackground;
            control.border = node.borderWidth >= 0 ? fade(node.border, a) : filled ? control.background : palette.border;
            control.borderWidth = node.borderWidth >= 0 ? node.borderWidth : 1 / scale;
            control.background2 = node.hasGradient ? fade(node.gradient, a) : control.background;
        };
        if (isList(kind)) {
            const auto status = listRows(tree, i);
            if (status != JGE_OK) return status;
            continue;
        }
        if (kind == Kind::tabs) {
            const auto status = tabStrip(tree, i);
            if (status != JGE_OK) return status;
            continue;
        }
        if (kind == Kind::slot) {
            // The child window covers the area; only a JSS fill shows behind it.
            if (decorated) background(node.background, 10, node.hasBackground);
            controls[i].backgroundFirst = backgroundFirst;
            const auto &slot = tree.slots[node.capacity];
            for (uint32_t s = 0; s < slot.shapeCount; ++s) {
                const auto &d = tree.shapes[slot.shapeFirst + s];
                Surface look;
                look.fill = d.stroke > 0 ? 0 : fade(d.top, a);
                look.fill2 = d.stroke > 0 ? 0 : fade(d.bottom, a);
                look.gradient = d.top != d.bottom && d.stroke <= 0;
                look.radius = std::min({d.radius, d.width * .5f, d.height * .5f});
                if (d.stroke > 0) { look.border = fade(d.top, a); look.borderWidth = d.stroke; }
                surface({box.x + d.x, box.y + d.y, d.width, d.height}, look);
            }
            continue;
        }
        if (kind == Kind::divider) {
            // A JSS fill (with :hover/:pressed/:focus states) or the built-in
            // hairline along the middle, in the focus color while focused.
            if (decorated) background(node.background, 0, node.hasBackground);
            controls[i].backgroundFirst = backgroundFirst;
            if (!decorated) {
                const bool across = dividerHorizontal(tree, node);
                const float line = 1 / scale;
                const Rect hairline = across ?
                    Rect{box.x, box.y + std::floor(box.height * .5f), box.width, line} :
                    Rect{box.x + std::floor(box.width * .5f), box.y, line, box.height};
                const auto ink = i == input.focus ? palette.focus : node.hasTextColor ? node.textColor : palette.border;
                rectangle(hairline, fade(ink, a), 0);
            }
            continue;
        }
        if (kind == Kind::scroll) {
            if (decorated) background(node.background, 10, node.hasBackground);
            if (node.contentHeight > box.height && box.height > 0) {
                const auto grip = scrollGrip(node);
                const auto fraction = node.scroll / (node.contentHeight - box.height);
                rectangle({box.x + box.width - 5, box.y + (box.height - grip) * fraction, 4, grip}, fade(palette.border, a), 2);
            }
            controls[i].backgroundFirst = backgroundFirst;
            continue;
        }
        if (isGroup(kind)) {
            if (decorated)
                background(node.background, 10, node.hasBackground);
            controls[i].backgroundFirst = backgroundFirst;
            if (kind != Kind::section || !node.length)
                continue;
        }
        const Label *label = nullptr;
        if (kind == Kind::text && node.iconOnly && node.iconLength) {
            const auto pixels = uint32_t(std::lround(16.f * scale));
            if (pixels && labels.icon(tree.iconOf(node), pixels, label) == JGE_OK)
                drawLabel(*label, box, box.x + (box.width - label->size.width) * .5f,
                    box.y + (box.height - label->size.height) * .5f,
                    fade(node.hasTextColor ? node.textColor : palette.text, a));
            continue;
        }
        // A choice without a selection shows its label, like an input placeholder.
        const auto text = (kind == Kind::input || kind == Kind::choice) && node.valueLength ? tree.inputText(node) :
            tree.displayLabel(node);
        TextViewport viewport;
        if (Tree::longInput(node) && node.valueLength) {
            const auto origin = box.x + inputInset - (i == input.focus ? input.offset : 0.f);
            const auto left = std::max(scissor.x, box.x + inputInset) - origin;
            const auto right = std::min(scissor.x + scissor.width, box.x + box.width - inputInset) - origin;
            // Round to a small span so moving the caret by a few pixels can
            // reuse the same coverage while the scene still clips precisely.
            constexpr float step = 64.f;
            viewport.left = std::floor(left / step) * step;
            viewport.right = std::max(viewport.left + step, std::ceil(right / step) * step);
            viewport.multiline = node.multiline;
        }
        if (const auto result = labels.get(gpu.text, text, fontOf(node), node.wrapWidth, label, viewport);
            result != JGE_OK)
            return result;
        auto color = palette.text;
        float x = box.x, y = box.y;
        if (kind == Kind::button) {
            const auto fill = node.hasBackground ? node.background : defaultFill(node);
            const bool filled = node.tone == 1 || node.tone == 2;
            background(fill, 8);
            if (backgroundFirst != none) {
                auto &control = controls[i];
                control = {backgroundFirst, fade(fill, a), filled && !node.hasBackground ? fade(fill, a) : palette.border,
                           node.interactive(), node.stateBackground};
                controlBorder(control);
                shade(i, {});
            }
            // A local color for the label also applies to a disabled button.
            color = labelColor(node);
            float iconWidth = 0;
            if (node.iconLength) {
                // The icon shares the label's color; a one-color SVG takes it.
                const auto side = std::clamp(box.height - 10, 12.f, 20.f);
                const auto pixels = uint32_t(std::lround(side * scale));
                const Label *icon = nullptr;
                if (pixels && labels.icon(tree.iconOf(node), pixels, icon) == JGE_OK) {
                    iconWidth = icon->size.width + (node.iconOnly ? 0.f : 6.f);
                    const auto content = node.iconOnly ? icon->size.width : iconWidth + label->size.width;
                    const auto left = box.x + (node.fill && !node.iconOnly ? 8.f : std::max(2.f, (box.width - content) * .5f));
                    drawLabel(*icon, box, left, box.y + (box.height - icon->size.height) * .5f,
                              fade(node.hasTextColor ? node.textColor : color, a));
                }
            }
            if (!iconWidth) x += node.fill ? 8.f : std::max(4.f, (box.width - label->size.width) * .5f);
            else x += node.fill ? 8.f + iconWidth : std::max(2.f, (box.width - iconWidth - label->size.width) * .5f) + iconWidth;
            y += (box.height - label->size.height) * .5f;
            if (node.options == Node::choiceOption && box.width >= 32.f) {
                if (node.selected)
                    checkMark({box.x + box.width - 23.f, box.y + (box.height - 15.f) * .5f, 15.f, 15.f},
                              fade(palette.focus, a));
                scissor.width = std::max(0.f, std::min(scissor.width, box.x + box.width - 27.f - scissor.x));
            }
        } else if (kind == Kind::checkbox) {
            if (decorated)
                background(node.background, 6, node.hasBackground);
            if (box.width >= checkboxSize + 3) {
                const Rect indicator{box.x + 2, box.y + (checkboxMinimumHeight - checkboxSize) / 2,
                                     checkboxSize, checkboxSize};
                const auto fill = fade(node.checked ? palette.focus : palette.value, a);
                const auto first = Index(vertices.size());
                rectangle(indicator, fill, 5);
                if (first != vertices.size()) {
                    controls[i] = {first, fill, node.checked ? palette.focus : palette.border, node.interactive()};
                    controls[i].background2 = fill;
                    controls[i].borderWidth = 1 / scale;
                    shade(i, {});
                }
                if (node.checked)
                    checkMark(indicator, palette.window);
            }
            color = node.interactive() ? palette.text : palette.disabledText;
            x += checkboxLabelInset;
            y += (box.height - label->size.height) * .5f;
        } else if (kind == Kind::input || kind == Kind::choice) {
            const auto fill = node.hasBackground ? node.background : palette.value;
            background(fill, 8);
            if (backgroundFirst != none) {
                auto &control = controls[i];
                control = {backgroundFirst, fade(fill, a), palette.border, node.interactive(), node.stateBackground};
                controlBorder(control);
                shade(i, {});
            }
            box.x += inputInset;
            box.width = std::max(0.f, box.width - 2 * inputInset);
            if (kind == Kind::choice) {
                // A compact chevron is geometry, independent of an icon font.
                const float center = box.x + box.width - 5, top = box.y + box.height / 2 - 2;
                for (unsigned step = 0; step < 4; ++step)
                    rectangle({center - 4 + step, top + step, 8.f - 2 * step, 1.5f},
                              fade(node.interactive() ? palette.text : palette.disabledText, a), 0);
                box.width = std::max(0.f, box.width - 18);
            }
            scissor = intersect(box, scissor);
            x = box.x;
            if (node.multiline) {
                // A text area starts at its top inset and scrolls with its caret.
                scissor = intersect({box.x, box.y + 2, box.width, std::max(0.f, box.height - 4)}, scissor);
                y = box.y + textAreaInset - (i == input.focus ? input.offsetY : 0.f);
            } else {
                y += (box.height - label->size.height) * .5f;
            }
            if (!node.valueLength)
                color = palette.sectionText;
            if (!node.interactive()) color = palette.disabledText;
            if (kind == Kind::input && i == input.focus && node.multiline) {
                x -= input.offset;
                const auto line = input.line;
                // Order the selection's ends by line, then by column.
                auto top = input.anchorY, bottom = input.caretY, from = input.anchor, to = input.caret;
                if (top > bottom || (top == bottom && from > to)) { std::swap(top, bottom); std::swap(from, to); }
                const auto selection = fade(palette.accent, a);
                if (top == bottom) {
                    if (from != to) rectangle({x + from, y + top, to - from, line}, selection, 0);
                } else {
                    const auto right = box.x + box.width;
                    rectangle({x + from, y + top, std::max(0.f, right - x - from), line}, selection, 0);
                    if (bottom - top > line)
                        rectangle({box.x, y + top + line, box.width, bottom - top - line}, selection, 0);
                    rectangle({box.x, y + bottom, std::max(0.f, x + to - box.x), line}, selection, 0);
                }
                rectangle({x + input.caret, y + input.caretY, 1 / scale, line}, palette.focus, 0);
            } else if (kind == Kind::input && i == input.focus) {
                x -= input.offset;
                if (input.caret != input.anchor) {
                    const auto left = std::min(input.caret, input.anchor);
                    rectangle({x + left, box.y + 5, std::abs(input.caret - input.anchor), box.height - 10},
                              fade(palette.accent, a), 0);
                }
                rectangle({x + input.caret, box.y + 5, 1 / scale, box.height - 10}, palette.focus, 0);
            }
        } else if (kind == Kind::value) {
            background(node.hasBackground ? node.background : palette.value, 5);
            x += std::max(12.f, box.width - label->size.width - 12);
            y += (box.height - label->size.height) * .5f;
        } else if (kind == Kind::section) {
            box.height = sectionHeader;
            color = palette.sectionText;
        } else {
            if (decorated)
                background(node.background, 0, node.hasBackground);
            // Text, titles and code lines inset their glyphs by their padding.
            x += node.padX;
            y += node.padY;
        }
        if (node.hasTextColor)
            color = node.textColor;
        controls[i].backgroundFirst = backgroundFirst;
        controls[i].textFirst = Index(vertices.size());
        if (!(kind == Kind::button && node.iconOnly && node.iconLength)) drawLabel(*label, box, x, y, fade(color, a));
        controls[i].textEnd = Index(vertices.size());
    }
    // Items that lost their transition or no longer exist stop moving.
    motions.erase(std::remove_if(motions.begin(), motions.end(),
        [&](const Motion &m) { return m.seen != arrangement; }), motions.end());
    if (!layers.empty()) {
        // One quad covering the whole target in clip space, for blur passes
        // and for copying the composed frame to the window.
        fullscreen = Index(vertices.size());
        const auto corner = [](float x, float y) {
            return Vertex{x, y, 0, 0, {}, {}, 0, shapeMode, 0, 0, 0, 0, {}, 0, 0};
        };
        vertices.insert(vertices.end(), {corner(-1, 1), corner(1, 1), corner(-1, -1), corner(-1, -1), corner(1, 1), corner(1, -1)});
    }
    return JGE_OK;
}

void Scene::shade(Index index, Interaction input) noexcept {
    if (index >= controls.size() || controls[index].first == none)
        return;
    const auto &style = controls[index];
    auto color = rgba(style.background), second = rgba(style.background2);
    // Built-in hover/pressed shading and the focus ring, or the point a
    // transition has reached between them.
    float level = style.enabled && !style.customState && index == input.hover ? (index == input.pressed ? -8.f : 13.f) : 0.f;
    float focus = index == input.focus ? 1.f : 0.f;
    if (const auto *motion = motionOf(index); motion && motion->running(clock)) {
        const auto look = motion->at(clock);
        level = look.shade;
        focus = look.focus;
    }
    if (level != 0) {
        const auto change = int(std::lround(level));
        for (size_t i = 0; i < 3; ++i) {
            color[i] = uint8_t(std::clamp(int(color[i]) + change, 0, 255));
            second[i] = uint8_t(std::clamp(int(second[i]) + change, 0, 255));
        }
    }
    const auto border = rgba(focus > 0 ? mixColor(style.border, palette.focus, focus) : style.border);
    for (auto i = style.first; i < style.first + 6 && i < vertices.size(); ++i) {
        vertices[i].color = color;
        vertices[i].color2 = second;
        vertices[i].border = border;
        vertices[i].borderWidth = std::max(style.borderWidth, focus / scale);
    }
}

bool Scene::repaint(const Tree &tree, const Index *nodes, size_t count) noexcept {
    for (size_t n = 0; n < count; ++n) {
        if (nodes[n] >= tree.nodes.size()) continue;
        const auto &node = tree.nodes[nodes[n]];
        if (isList(node.kind) || node.kind == Kind::tabs) return false;
        // Shapes, effects, inherited opacity and transitions are rebuilt, not patched.
        if (richPaint(node) || node.transition || node.kind == Kind::slot || (nodes[n] < alpha.size() && alpha[nodes[n]] < 1)) return false;
    }
    if (controls.size() != tree.nodes.size()) return false;
    for (size_t n = 0; n < count; ++n) {
        const auto i = nodes[n];
        const auto &node = tree.nodes[i];
        if (node.clip.width <= 0 || node.clip.height <= 0) continue;
        if (node.hasBackground && controls[i].backgroundFirst == none) return false;
    }
    for (size_t n = 0; n < count; ++n) {
        const auto i = nodes[n];
        const auto &node = tree.nodes[i];
        auto &control = controls[i];
        if (node.clip.width <= 0 || node.clip.height <= 0) continue;
        const Color fill = node.hasBackground ? node.background : defaultFill(node);
        if (control.backgroundFirst != none)
            for (auto v = control.backgroundFirst; v < control.backgroundFirst + 6; ++v)
                vertices[v].color = vertices[v].color2 = rgba(fill);
        if (node.kind == Kind::button || node.kind == Kind::input || node.kind == Kind::choice) {
            control.background = control.background2 = fill;
            control.customState = node.stateBackground;
            shade(i, previous);
        }
        const auto text = labelColor(node);
        for (auto v = control.textFirst; v < control.textEnd; ++v) vertices[v].color = rgba(text);
    }
    if (count) changed = true;
    return true;
}

bool Scene::interact(Interaction input) noexcept {
    if (input.hover == previous.hover && input.pressed == previous.pressed && input.focus == previous.focus)
        return false;
    const Index affected[] = {previous.hover, previous.pressed, previous.focus, input.hover, input.pressed, input.focus};
    state = input;
    clock = motionClock();
    for (size_t i = 0; i < std::size(affected); ++i)
        if (std::find(affected, affected + i, affected[i]) == affected + i) {
            if (auto *motion = motionOf(affected[i])) {
                auto goal = motion->to;
                goal.shade = shadeTarget(affected[i]);
                goal.focus = affected[i] == input.focus ? 1.f : 0.f;
                motion->retarget(goal, clock);
            }
            shade(affected[i], input);
        }
    previous = input;
    changed = true;
    return true;
}

Motion *Scene::motionOf(Index index) noexcept {
    if (index == none) return nullptr;
    for (auto &motion : motions)
        if (motion.node == index) return &motion;
    return nullptr;
}

bool Scene::moving() const noexcept {
    // The last frame was built at `clock`; one more is due if any motion
    // had not reached its end by then.
    return std::any_of(motions.begin(), motions.end(), [&](const Motion &m) { return m.running(clock); });
}

// Fills JUI gives a control that JSS does not color.
Color Scene::defaultFill(const Node &node) const noexcept {
    if (node.kind == Kind::button) {
        if (node.tone == 1 || node.tone == 2) {
            const Color tone = node.tone == 1 ? palette.accent : 0xdc3c3cffu;
            return node.interactive() ? tone : mixColor(tone, palette.window, .55f);
        }
        return node.selected ? palette.accent : palette.button;
    }
    if (node.kind == Kind::value || node.kind == Kind::input || node.kind == Kind::choice) return palette.value;
    return 0;
}

Color Scene::labelColor(const Node &node) const noexcept {
    if (node.hasTextColor) return node.textColor;
    const bool control = node.kind == Kind::button || node.kind == Kind::checkbox ||
                         node.kind == Kind::input || node.kind == Kind::choice;
    if (node.kind == Kind::button && (node.tone == 1 || node.tone == 2))
        return node.interactive() ? 0xffffffffu : 0xffffff80u;
    if (control && !node.interactive()) return palette.disabledText;
    if (node.tone == 3) return palette.sectionText;
    if (node.tone == 2) return 0xf87171ffu;
    if (node.tone == 4) return 0x4ade80ffu;
    if (node.kind == Kind::section || ((node.kind == Kind::input || node.kind == Kind::choice) && !node.valueLength))
        return palette.sectionText;
    return palette.text;
}

Paint Scene::target(const Node &node) const noexcept {
    Paint look;
    look.fill = node.hasBackground ? node.background : defaultFill(node);
    look.fill2 = node.hasGradient ? node.gradient : look.fill;
    const bool control = node.kind == Kind::button || node.kind == Kind::input || node.kind == Kind::choice;
    if (node.borderWidth >= 0) {
        look.border = node.border;
        look.borderWidth = node.borderWidth;
    } else if (node.kind == Kind::button && (node.tone == 1 || node.tone == 2)) {
        look.border = look.fill; // Filled buttons need no outline.
        look.borderWidth = 0;
    } else if (control) {
        look.border = palette.border;
        look.borderWidth = 1 / scale;
    }
    float radius = 0;
    switch (node.kind) {
    case Kind::button: case Kind::value: case Kind::input: case Kind::choice: radius = 8; break;
    case Kind::checkbox: radius = 6; break;
    default: radius = isGroup(node.kind) ? 10.f : 0.f;
    }
    look.radius = node.radius >= 0 ? node.radius : radius;
    look.text = labelColor(node);
    look.shadow = node.shadow;
    look.shadowX = node.shadowX;
    look.shadowY = node.shadowY;
    look.shadowBlur = node.shadowBlur;
    look.shadowSpread = node.shadowSpread;
    look.opacity = node.opacity;
    return look;
}

// The built-in shading an interaction asks of a control; matches shade().
float Scene::shadeTarget(Index index) const noexcept {
    if (index >= controls.size() || controls[index].first == none) return 0;
    const auto &style = controls[index];
    if (!style.enabled || style.customState || index != state.hover) return 0;
    return index == state.pressed ? -8.f : 13.f;
}

// Composition targets exist only while backdrop layers do. The frame target
// matches the window; each blur level halves the previous one.
JgeStatus Scene::composeTargets() noexcept {
    if (frameTarget && targetWidth == width && targetHeight == height) return JGE_OK;
    releaseTargets();
    const auto create = [&](uint32_t w, uint32_t h, JgeTexture *&out) {
        const JgeTextureDesc desc{sizeof(desc), JGE_ABI_VERSION, std::max(1u, w), std::max(1u, h), JGE_TEXTURE_BGRA8_UNORM};
        return jge_target_create(gpu.device, &desc, &out);
    };
    if (const auto status = create(width, height, frameTarget); status != JGE_OK) return status;
    for (size_t k = 0; k < levels.size(); ++k)
        if (const auto status = create(width >> (k + 1), height >> (k + 1), levels[k]); status != JGE_OK) {
            releaseTargets();
            return status;
        }
    targetWidth = width;
    targetHeight = height;
    return JGE_OK;
}

// Dual-filter blur of input (default: the frame target) into levels[0], at
// half resolution.
// Each level roughly doubles the radius; the count follows the JSS radius.
JgeStatus Scene::blur(float radius, const JgeTexture *input) noexcept {
    const auto steps = size_t(std::clamp(std::lround(std::log2(std::max(2.f, radius * scale) / 1.5f)), 1l, long(levels.size())));
    const auto size = [&](size_t level) {
        return std::pair<uint32_t, uint32_t>{std::max(1u, width >> (level + 1)), std::max(1u, height >> (level + 1))};
    };
    const auto pass = [&](JgeTexture *target, JgePipeline *pipeline, const JgeTexture *from,
                          std::pair<uint32_t, uint32_t> to, std::pair<uint32_t, uint32_t> source) {
        const JgeDraw draw{pipeline, from, fullscreen, 6, {0, 0, to.first, to.second}};
        const std::array<float, 12> constants{policy.gamma_ratios[0], policy.gamma_ratios[1], policy.gamma_ratios[2],
            policy.gamma_ratios[3], 0, 0, 0, 0, float(to.first), float(to.second),
            1.f / float(source.first), 1.f / float(source.second)};
        const JgeRenderPass work{sizeof(work), JGE_ABI_VERSION, buffer, &draw, 1, {0, 0, 0, 0},
                                 constants.data(), uint32_t(sizeof(constants))};
        return jge_target_render(target, &work, JGE_LOAD_CLEAR);
    };
    std::pair<uint32_t, uint32_t> from{width, height};
    const JgeTexture *source = input ? input : frameTarget;
    for (size_t k = 0; k < steps; ++k) {
        if (const auto status = pass(levels[k], gpu.downPipeline, source, size(k), from); status != JGE_OK) return status;
        source = levels[k];
        from = size(k);
    }
    for (size_t k = steps - 1; k-- > 0;) {
        if (const auto status = pass(levels[k], gpu.upPipeline, levels[k + 1], size(k), size(k + 1)); status != JGE_OK)
            return status;
    }
    return JGE_OK;
}

JgeStatus Scene::render(JgeSurface *surface) noexcept {
    if (const auto result = jge_surface_ready(surface, gpu.device); result != JGE_OK)
        return result;
    if (const auto result = labels.upload(gpu.device); result != JGE_OK)
        return result;
    if (changed && !vertices.empty()) {
        const auto bytes = uint32_t(vertices.size() * sizeof(Vertex));
        if (bytes > capacity) {
            auto rounded = std::max(4096u, capacity);
            while (rounded < bytes)
                rounded *= 2;
            const JgeVertexBufferDesc description{sizeof(description), JGE_ABI_VERSION, rounded};
            JgeVertexBuffer *replacement = nullptr;
            if (const auto result = jge_vertex_buffer_create(gpu.device, &description, &replacement); result != JGE_OK)
                return result;
            if (buffer)
                jge_vertex_buffer_destroy(buffer);
            buffer = replacement;
            capacity = rounded;
        }
        if (const auto result = jge_vertex_buffer_write(buffer, vertices.data(), bytes); result != JGE_OK)
            return result;
        changed = false;
    }
    if (vertices.empty())
        return jge_surface_clear(surface, clearColor(backdrop));
    // The cache's coverage format decides the pipeline, so masks and
    // blending agree even if the monitor policy changed since layout.
    const bool lcd = labels.subpixel() && gpu.lcdPipeline;
    const auto *main = lcd ? gpu.lcdPipeline : gpu.pipeline;
    // Same constant layout as the painter's TextPolicy: gamma ratios, then
    // grayscale contrast, ClearType contrast, ClearType level, BGR order;
    // then the frame (target size; blur passes add the source texel size).
    const std::array<float, 12> constants{policy.gamma_ratios[0], policy.gamma_ratios[1], policy.gamma_ratios[2],
        policy.gamma_ratios[3], std::max(0.f, policy.grayscale_contrast), std::max(0.f, policy.contrast),
        std::clamp(policy.cleartype_level, 0.f, 1.f), policy.pixel_geometry == 2 ? 1.f : 0.f,
        float(width), float(height), 0, 0};
    const JgeRect full{0, 0, width, height};
    const auto passOf = [&](const JgeDraw *draws, uint32_t count) {
        return JgeRenderPass{sizeof(JgeRenderPass), JGE_ABI_VERSION, buffer, draws, count, clearColor(backdrop),
                             constants.data(), uint32_t(sizeof(constants))};
    };
    if (layers.empty() || !gpu.glassPipeline) {
        releaseTargets();
        const JgeDraw draw{main, labels.texture(), 0, fullscreen == none ? uint32_t(vertices.size()) : fullscreen, full};
        const auto pass = passOf(&draw, 1);
        return jge_surface_render(surface, &pass);
    }
    // Backdrop composition: draw into the frame target in segments. Before
    // each blur or glass item, blur what is there and draw the item from it.
    if (const auto status = composeTargets(); status != JGE_OK) return status;
    Index start = 0;
    bool cleared = false;
    const auto segment = [&](Index end) -> JgeStatus {
        const JgeDraw draw{main, labels.texture(), start, end - start, full};
        const auto pass = passOf(&draw, end > start ? 1 : 0);
        const auto status = jge_target_render(frameTarget, &pass, cleared ? JGE_LOAD_PRESERVE : JGE_LOAD_CLEAR);
        cleared = true;
        return status;
    };
    for (const auto &layer : layers) {
        if (const auto status = segment(layer.first); status != JGE_OK) return status;
        const JgeTexture *source = levels[0];
        if (layer.clear) {
            // Clear glass refracts the sharp backdrop: copy it out of the
            // frame target, which cannot be read while it is being drawn.
            if (!sharpTarget) {
                const JgeTextureDesc desc{sizeof(desc), JGE_ABI_VERSION, width, height, JGE_TEXTURE_BGRA8_UNORM};
                if (const auto status = jge_target_create(gpu.device, &desc, &sharpTarget); status != JGE_OK) return status;
            }
            // In a liquid window, what lies behind the window comes first and
            // the window's own drawing goes over it.
            if (behind) {
                const JgeDraw under{gpu.copyPipeline, behind, fullscreen, 6, full};
                const auto pass = passOf(&under, 1);
                if (const auto status = jge_target_render(sharpTarget, &pass, JGE_LOAD_CLEAR); status != JGE_OK) return status;
            }
            const JgeDraw copy{behind ? gpu.overPipeline : gpu.copyPipeline, frameTarget, fullscreen, 6, full};
            const auto pass = passOf(&copy, 1);
            if (const auto status = jge_target_render(sharpTarget, &pass, behind ? JGE_LOAD_PRESERVE : JGE_LOAD_CLEAR);
                status != JGE_OK) return status;
            source = sharpTarget;
        } else if (const auto status = blur(layer.radius); status != JGE_OK) return status;
        // Per-draw pass selector for Effects.hlsl (b1): whole lens, or a
        // frosted slab's blurred body followed by its clear rim.
        static constexpr std::array<float, 4> whole{0, 0, 0, 0}, body{1, 0, 0, 0}, rim{2, 0, 0, 0};
        const auto drawGlass = [&](const JgeTexture *from, const std::array<float, 4> &kind) {
            JgeDraw draw{gpu.glassPipeline, from, layer.first, 6, full};
            draw.parameters = kind.data();
            draw.parameter_bytes = uint32_t(sizeof(kind));
            const auto pass = passOf(&draw, 1);
            return jge_target_render(frameTarget, &pass, JGE_LOAD_PRESERVE);
        };
        if (layer.frosted && layer.clear) {
            if (const auto status = blur(layer.radius, sharpTarget); status != JGE_OK) return status;
            if (const auto status = drawGlass(levels[0], body); status != JGE_OK) return status;
            if (const auto status = drawGlass(sharpTarget, rim); status != JGE_OK) return status;
        } else if (const auto status = drawGlass(source, whole); status != JGE_OK) return status;
        start = layer.first + 6;
    }
    if (const auto status = segment(fullscreen); status != JGE_OK) return status;
    const JgeDraw copy{gpu.copyPipeline, frameTarget, fullscreen, 6, full};
    const auto present = passOf(&copy, 1);
    return jge_surface_render(surface, &present);
}
}

void jui_glass_tuning(const JuiGlassTuning *tuning) {
    if (!tuning || tuning->size < sizeof(JuiGlassTuning)) return;
    auto &t = jui::glassTuning;
    t.tint = std::clamp(tuning->tint, 0.f, 2.f);
    t.frost = std::clamp(tuning->frost, 0.f, 64.f);
    t.refraction = std::clamp(tuning->refraction, 0.f, 2.f);
    t.light = std::clamp(tuning->light, 0.f, 2.f);
}
