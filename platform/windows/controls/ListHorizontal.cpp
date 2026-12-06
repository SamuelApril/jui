#include "host/Window.h"
#include <algorithm>
#include <cmath>

bool JuiWindow::scrollHorizontal(jui::Index index,float offset) noexcept {
    if(index>=view.nodes.size() || !jui::isList(view.nodes[index].kind)) return false;
    const auto &node=view.nodes[index];const auto &model=jui::listModel(view,node);
    if(!model.horizontal_scroll) return false;
    if(!std::isfinite(offset)) offset=0;
    offset=std::clamp(offset,0.f,std::max(0.f,model.content_width-node.box.width+9));
    if(*model.horizontal_scroll==offset) return false;
    *model.horizontal_scroll=offset;redraw();return true;
}
bool JuiWindow::listHorizontal(const JuiInputEvent &event) noexcept {
    const auto kind = event.kind;
    if (kind == JUI_INPUT_CAPTURE_LOST) {
        if (!event.data.pointer.id) horizontalDrag = jui::none;
        return false;
    }
    const bool down = kind == JUI_INPUT_POINTER_DOWN || kind == JUI_INPUT_POINTER_DOUBLE_CLICK;
    if (!down && kind != JUI_INPUT_POINTER_MOVE && kind != JUI_INPUT_POINTER_UP && kind != JUI_INPUT_WHEEL)
        return false;
    const auto &pointer = event.data.pointer;
    if(horizontalDrag<view.nodes.size()) {
        if(kind==JUI_INPUT_POINTER_MOVE) {
            const auto &n=view.nodes[horizontalDrag];const auto &m=jui::listModel(view,n);
            const auto track=std::max(1.f,n.box.width-9);
            const auto grip=std::min(track,std::max(14.f,track*track/m.content_width));
            if(track>grip) scrollHorizontal(horizontalDrag,horizontalStart+(float(pointer.x)/scale-horizontalPointer)*(m.content_width-track)/(track-grip));
            return true;
        }
        if(kind==JUI_INPUT_POINTER_UP && pointer.button==JUI_BUTTON_LEFT) {horizontalDrag=jui::none;ReleaseCapture();return true;}
    }
    const bool wheel = kind == JUI_INPUT_WHEEL;
    if (!wheel && (!down || pointer.button != JUI_BUTTON_LEFT)) return false;
    const float detents = pointer.wheel_x ? pointer.wheel_x : (event.modifiers & JUI_MOD_SHIFT) ? -pointer.wheel_y : 0;
    if (wheel && !detents) return false;
    const auto x=float(pointer.x)/scale,y=float(pointer.y)/scale;
    for(jui::Index i=1;i<view.nodes.size();++i) {
        const auto &n=view.nodes[i];
        if(!jui::isList(n.kind) || !n.interactive() || !jui::contains(n.clip,x,y)) continue;
        const auto &m=jui::listModel(view,n);
        if(!m.horizontal_scroll || m.content_width<=n.box.width-9) continue;
        if(wheel) {
            scrollHorizontal(i,*m.horizontal_scroll+detents*60.f);return true;
        }
        if(y<n.paintY+n.box.height-10) return false;
        const auto track=std::max(1.f,n.box.width-9),grip=std::min(track,std::max(14.f,track*track/m.content_width));
        const auto left=n.box.x+(track-grip)*(*m.horizontal_scroll)/(m.content_width-track);
        if(x<left || x>=left+grip) scrollHorizontal(i,*m.horizontal_scroll+(x<left?-track:track));
        focused=i;horizontalDrag=i;horizontalStart=*m.horizontal_scroll;horizontalPointer=x;
        SetFocus(handle);SetCapture(handle);return true;
    }
    return false;
}
