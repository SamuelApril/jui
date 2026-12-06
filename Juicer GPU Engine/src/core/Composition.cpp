#include "Resources.h"

JgeStatus jge_target_render(JgeTexture *target, const JgeRenderPass *pass, JgeLoadOp load) {
    if (!jge::validPass(pass) || load > JGE_LOAD_PRESERVE ||
        (load == JGE_LOAD_CLEAR && !jge::normalized(pass->clear)))
        return JGE_INVALID_ARGUMENT;
    const auto status = jge::childOwner(target);
    if (status != JGE_OK)
        return status;
    if (!target->renderable)
        return JGE_INVALID_ARGUMENT;
    // Validate every draw before a clear; failed admission must preserve content.
    const auto validated = jge::validateDraws(target->device, target->width, target->height, *pass, target);
    return validated == JGE_OK ? target->device->ops.renderTarget(*target, *pass, load) : validated;
}
