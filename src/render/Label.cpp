#include <jui.h>
#include <algorithm>
#include <cmath>
#include <string>

namespace jui::drawing {
void Text::setFont(const char *family,float em,uint16_t weight,uint16_t flags) {
    const JuiTextFormatDesc desc{sizeof(desc),JUI_ABI_VERSION,nullptr,family,em,weight,flags};
    JuiTextFormat *format=nullptr;
    if (jui_text_format_create(&desc,&format)!=JGE_OK) return;
    format_.reset(format);
    jui_text_format_metrics(format,&metrics_);
    height_=std::max(1.f,std::ceil(metrics_.ascent+metrics_.descent));
}

Label Text::label(std::string_view text,float width,const JuiTextSpan *styles,size_t count,uint32_t flags) const {
    if (!format_ || text.empty()) return {};
    constexpr size_t limit=256*1024;
    const JuiTextLayoutDesc desc{sizeof(desc),JUI_ABI_VERSION,text.data(),size_t(text.size()),styles,styles?count:0,
        width,metrics_.advance*4,height_,metrics_.ascent,(width>0?uint32_t(JUI_TEXT_WRAP):0u)|flags,limit};
    JuiTextLayout *layout=nullptr;
    Label result;
    if (jui_text_layout_create(format_.get(),&desc,&layout)==JGE_OK) {
        result.layout.reset(layout);
        jui_text_layout_info(layout,&result.info);
    }
    return result;
}
Label Text::elide(std::string_view text, float width, bool middle) const {
    if (width <= 0) return {};
    auto whole = label(text);
    if (!whole.layout || whole.info.width <= width) return whole;
    auto dots = label("…");
    const float room = width - dots.info.width;
    if (!dots.layout || room <= 0) return width >= dots.info.width ? std::move(dots) : Label{};
    JuiTextHit left{};
    if (jui_text_layout_hit(whole.layout.get(), middle ? room * .52f : room, 0, &left) != JGE_OK) return dots;
    std::string shortened(text.substr(0, left.cluster_start));
    shortened += "…";
    if (middle) {
        JuiTextHit right{};
        if (jui_text_layout_hit(whole.layout.get(), whole.info.width - room * .48f, 0, &right) == JGE_OK &&
            right.cluster_end > left.cluster_start && right.cluster_end < text.size())
            shortened.append(text.substr(right.cluster_end));
    }
    auto result = label(shortened);
    return result.layout && result.info.width <= width ? std::move(result) : std::move(dots);
}
}
