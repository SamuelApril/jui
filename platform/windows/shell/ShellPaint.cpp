#include "Shell.h"
#include <algorithm>
#include <cmath>

void JuiShell::paint() noexcept {
    if (!surface || !width || !captionHeight || IsIconic(window)) return;
    JgeStatus result = JGE_OK;
    if (!captionPrepared && captionDirty) {
        result = drawCaption();
        if (result == JGE_OK) {
            captionDirty = false;
            captionPrepared = true;
        }
    }
    if (captionPrepared && result == JGE_OK) {
        result = jge_surface_present(surface);
        captionPrepared = result == JGE_NOT_READY;
        if (result == JGE_OK) ++presentedFrames;
    }
    if (result == JGE_NOT_READY) {
        if (const auto wake = frameSchedule.retry(caption, surface); wake != JGE_OK)
            result = wake;
    } else if (result == JGE_OK && captionDirty) {
        frameSchedule.invalidate(caption);
    }
    if (result == JGE_OCCLUDED) captionDirty = true;
    graphicsStatus = result;
}

JgeStatus JuiShell::drawCaption() noexcept {
    // Acquire the surface permit before preparing or uploading caption quads.
    auto result = jge_surface_ready(surface, device);
    if (result != JGE_OK) return result;
    const float scale = dpi / 96.f;
    result = jui_painter_begin(painter, width, captionHeight);
    auto quad = [&](float x, float y, float w, float h, JgeColor color, float radius = 0.f, float stroke = 0.f,
                    float angle = 0.f) {
        if (result != JGE_OK) return;
        JuiPaintQuad q{}; q.size = sizeof q; q.abi_version = JUI_ABI_VERSION;
        q.width = w * scale; q.height = h * scale; q.radius = radius * scale; q.stroke = stroke * scale;
        q.transform = {std::cos(angle), -std::sin(angle), std::sin(angle), std::cos(angle), x * scale, y * scale};
        q.clip = {0, 0, width, captionHeight}; q.top = q.bottom = color;
        result = jui_painter_quad(painter, &q);
    };
    const bool enabled = IsWindowEnabled(window) != FALSE;
    const JgeColor ink{165/255.f, 170/255.f, 181/255.f, enabled ? 1.f : .45f};
    for (int i = 0; i < 3; ++i) {
        const auto r = button(i);
        const float x = r.left / scale, y = r.top / scale;
        if (hovered == i && enabled) {
            const JgeColor fill = i == 2 ? JgeColor{107/255.f,48/255.f,53/255.f,1} :
                pressed == i ? JgeColor{52/255.f,70/255.f,76/255.f,1} : JgeColor{48/255.f,52/255.f,58/255.f,1};
            quad(x+1,y+1,31,25,fill,7);
        }
        const float cx = x + 17, cy = y + 14;
        if (i == 0) quad(cx-5,cy+2.3f,10,1.4f,ink);
        else if (i == 1) {
            if (IsZoomed(window)) {
                quad(cx-3,cy-6,9,9,ink,0,1.4f);
                quad(cx-6,cy-3,9,9,{17/255.f,18/255.f,20/255.f,1});
                quad(cx-6,cy-3,9,9,ink,0,1.4f);
            } else quad(cx-5,cy-5,10,10,ink,0,1.4f);
        } else {
            constexpr float diagonal = 14.1421356f, quarter = .78539816f;
            quad(cx-4.5f,cy-5.5f,diagonal,1.4f,ink,0,0,quarter);
            quad(cx-5.5f,cy+4.5f,diagonal,1.4f,ink,0,0,-quarter);
        }
    }
    if (artwork && result == JGE_OK) {
        const float room = std::max(0.f, width / scale - 2 * (8+3*34+8));
        const float factor = std::min(1.f, room / artWidth);
        if (factor > 0) {
            JuiPaintQuad q{}; q.size = sizeof q; q.abi_version = JUI_ABI_VERSION;
            q.kind = JUI_PAINT_IMAGE; q.texture = artwork;
            q.width = artWidth*scale*factor; q.height = artHeight*scale*factor;
            q.x = (width-q.width)/2; q.y = (captionHeight-q.height)/2;
            q.transform.xx = q.transform.yy = 1; q.clip = {0,0,width,captionHeight};
            q.top = q.bottom = {1,1,1,1}; q.u1 = q.v1 = 1;
            result = jui_painter_quad(painter,&q);
        }
    }
    return result == JGE_OK ? jui_painter_surface(painter, surface, {17/255.f,18/255.f,20/255.f,1}) : result;
}
