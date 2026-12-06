#include <jui.h>

/* Exercise the public recorder from a C caller, including an affine transform. */
JgeStatus recordPainterScene(JuiPainter *painter, const JgeTexture *mask, const JgeTexture *image) {
    JuiPaintQuad q = {0};
    JgeStatus status;
    q.size = sizeof q;
    q.abi_version = JUI_ABI_VERSION;
    q.transform.xx = q.transform.yy = 1;
    q.clip.width = q.clip.height = 64;
    q.x = q.y = 4;
    q.width = q.height = 20;
    q.radius = 6;
    q.top.r = q.bottom.r = q.top.a = q.bottom.a = 1;
    status = jui_painter_quad(painter, &q);
    if (status != JGE_OK) return status;
    q.x = 32; q.radius = 0; q.stroke = 3;
    q.top.r = q.bottom.r = 0;
    q.top.g = q.bottom.g = 1;
    status = jui_painter_quad(painter, &q);
    if (status != JGE_OK) return status;
    q.x = 4; q.y = 32; q.stroke = 0;
    q.top.g = 0; q.top.b = 1;
    status = jui_painter_quad(painter, &q);
    if (status != JGE_OK) return status;
    q.x = 32; q.width = q.height = 8;
    q.top.r = q.top.g = q.top.b = 1;
    q.bottom = q.top;
    q.kind = JUI_PAINT_MASK; q.texture = mask;
    q.u0 = q.u1 = q.v0 = q.v1 = .5f;
    status = jui_painter_quad(painter, &q);
    if (status != JGE_OK) return status;
    q.kind = JUI_PAINT_IMAGE; q.texture = image;
    q.transform.tx = 12;
    return jui_painter_quad(painter, &q);
}
