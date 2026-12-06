#include <jui.h>
#include "layout/core/TreeRows.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace jui::drawing {
namespace {
constexpr int rail = 9, padding = 4;
constexpr auto text = Color::rgb(0xd9dce2), quiet = Color::rgb(0x8d94a1);
constexpr auto hoverColor = Color::rgb(0x25282d), selection = Color::rgb(0x2b405b);
constexpr auto accent = Color::rgb(0x8ab4e0);
}
void Tree::layout(Box bounds, int rows, int rowHeight) {
    if (bounds_.width() != bounds.width()) invalidate();
    bounds_ = bounds;
    stride_ = std::clamp(rowHeight,16,128);
    rows_ = std::clamp(rows,0,std::numeric_limits<int>::max()/stride_);
    jui_scrollbar_range(&scroll_,std::max(0,rows_*stride_-bounds.height()),bounds.height(),bounds.height(),24);
}
void Tree::setFont(const char *family, float em) { font_.setFont(family,em); invalidate(); }
void Tree::invalidate() {
    for (auto &cached : labels_) { cached.row = -1; cached.label = {}; }
}
void Tree::clear() {
    invalidate();
    scroll_ = {};
    wheel_ = 0;
}
Box Tree::track() const { return {bounds_.right()-rail,bounds_.y(),rail,bounds_.height()}; }
int Tree::indent(uint32_t depth) const {
    return treeRowIndent(float(bounds_.width()), depth);
}
Box Tree::rowBox(int row) const {
    return {bounds_.x()+padding,bounds_.y()+row*stride_-scroll_.value,
        std::max(0,bounds_.width()-padding*2-(scroll_.maximum?rail:0)),stride_};
}
Box Tree::branchBox(int row, uint32_t depth) const {
    const auto box = rowBox(row);
    return {box.x()+indent(depth),box.y(),treeIndentStep,box.height()};
}
int Tree::hit(Point at) const {
    if (!bounds_.contains(at) || (scroll_.maximum && track().contains(at))) return -1;
    const auto row = (at.y()-bounds_.y()+scroll_.value)/stride_;
    return row < rows_ ? row : -1;
}
void Tree::position(int where) { jui_scrollbar_value(&scroll_,where); }
void Tree::reveal(int row) {
    if (row < 0 || row >= rows_) return;
    const int y = row*stride_, page = bounds_.height();
    if (y < scroll_.value) position(y);
    else if (y+stride_ > scroll_.value+page) position(y+stride_-page);
}
uint32_t Tree::scroll(const JuiInputEvent &event, Point at) {
    if (event.kind == JUI_INPUT_CAPTURE_LOST || event.kind == JUI_INPUT_CANCEL)
        return jui_scrollbar_pointer(&scroll_,event.kind,0,false,0);
    if (event.kind < JUI_INPUT_POINTER_MOVE || event.kind > JUI_INPUT_WHEEL) return 0;
    if (event.kind == JUI_INPUT_WHEEL && bounds_.contains(at) && scroll_.maximum) {
        const int units = jui_input_wheel_units(false);
        wheel_ -= double(event.data.pointer.wheel_y) * (units < 0 ? bounds_.height() : units*stride_);
        const int whole = int(wheel_);
        wheel_ -= whole;
        return JUI_SCROLL_HANDLED | (jui_scrollbar_value(&scroll_,int64_t(scroll_.value)+whole)
            ? JUI_SCROLL_CHANGED | JUI_SCROLL_REDRAW : 0u);
    }
    return jui_scrollbar_pointer(&scroll_,event.kind,at.y()-bounds_.y(),
        scroll_.maximum && track().contains(at),event.data.pointer.button);
}
TreeNavigation Tree::key(uint32_t key, int caret) const {
    if (!rows_) return {};
    int row = caret;
    const int page = std::max(1,bounds_.height()/stride_-1);
    switch (key) {
    case JUI_KEY_UP_ARROW: --row; break;
    case JUI_KEY_DOWN_ARROW: ++row; break;
    case JUI_KEY_HOME: row = 0; break;
    case JUI_KEY_END: row = rows_-1; break;
    case JUI_KEY_PAGE_UP: row -= page; break;
    case JUI_KEY_PAGE_DOWN: row += page; break;
    case JUI_KEY_ENTER: case JUI_KEY_SPACE: return {TreeAction::activate,caret};
    case JUI_KEY_RIGHT: return {TreeAction::openBranch,caret};
    case JUI_KEY_LEFT: return {TreeAction::closeBranch,caret};
    default: return {};
    }
    return {TreeAction::select,std::clamp(row,0,rows_-1)};
}
void Tree::draw(Paint &paint, const TreeModel &model, int hover, int caret, int drop, bool focused) {
    if (bounds_.empty() || !model.read) return;
    paint.save();
    paint.clipRect(bounds_);
    // The row accessor and DirectWrite shaping never visit offscreen rows.
    const int first = scroll_.value / stride_;
    const int last = std::min(rows_, (scroll_.value+bounds_.height()+stride_-1)/stride_);
    for (int row = first; row < last; ++row) {
        TreeRow item;
        if (!model.read(model.state,row,item)) continue;
        const auto box = rowBox(row);
        if (item.selected || hover == row || drop == row)
            paint.fillRect(box,item.selected?selection:hoverColor,4);
        if (drop == row || (focused && caret == row))
            paint.fillRect(box,accent,4,1);
        const auto branch = branchBox(row,item.depth);
        const auto middle = branch.center();
        // The folder icon already shows branch state in icon-based trees.
        if (item.branch && !model.icon) {
            const auto x = double(middle.x()), y = double(middle.y());
            if (item.expanded) {
                paint.line({x-3,y-1},{x,y+2},quiet,1.4);
                paint.line({x,y+2},{x+3,y-1},quiet,1.4);
            } else {
                paint.line({x-1,y-3},{x+2,y},quiet,1.4);
                paint.line({x+2,y},{x-1,y+3},quiet,1.4);
            }
        }
        const int leading = model.icon ? branch.left() : branch.right();
        const int iconWidth = model.icon ? 18 : 0;
        if (model.icon) model.icon(model.state,row,paint,{leading,box.y(),iconWidth,stride_});
        const int x = leading+iconWidth+2, space = box.right()-x-5;
        auto &cached = labels_[row%labelSlots];
        if (cached.row != row || cached.width != space) {
            cached = {row,space,font_.elide(item.text,float(space))};
        }
        if (cached.label.layout)
            paint.text(cached.label.layout.get(),{double(x),box.y()+(box.height()-cached.label.info.height)*.5},
                item.muted?quiet:text);
    }
    if (scroll_.maximum) {
        float offset = 0,length = 0;
        jui_scrollbar_thumb(&scroll_,&offset,&length);
        const auto lane = track();
        paint.fillRect({lane.x()+2.,lane.y()+offset,5,length},
            Color::rgb(scroll_.hovered||scroll_.dragging?0x729ecd:0x414650),2);
    }
    paint.restore();
}
}
