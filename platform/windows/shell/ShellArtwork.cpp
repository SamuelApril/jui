#include "Shell.h"
#include "../services/Raster.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace {
constexpr uint64_t maxEncoded=4u*1024u*1024u,maxPixels=16u*1024u*1024u;
struct Image {
    jui::windows::RasterFrame frame;
    uint32_t width=0,height=0;
    float dipWidth=0;
};
}
JgeStatus jui_shell_artwork_images(JuiShell *shell,const JuiShellImage *sources,uint32_t count,float gap) {
    const auto owner=jui::shell::ownerStatus(shell);
    if(owner!=JGE_OK)return owner;
    if(!count)return jui_shell_artwork(shell,nullptr,0,0,0,0,0);
    if(!sources||count>16||!std::isfinite(gap)||gap<0||gap>512)return JGE_INVALID_ARGUMENT;
    uint64_t encoded=0;
    for(uint32_t i=0;i<count;++i){
        const auto &s=sources[i];encoded+=s.byte_count;
        if(s.size<sizeof s||s.abi_version!=JUI_ABI_VERSION||!s.bytes||!s.byte_count||
           !std::isfinite(s.height)||s.height<=0||s.height>512||encoded>maxEncoded)return JGE_INVALID_ARGUMENT;
    }
    try {
        // WIC and its streams live only during resource preparation. No decoder,
        // CPU image copy or COM initialization is retained on the input path.
        jui::windows::RasterApartment com;
        if(!com.available())return JGE_PLATFORM_ERROR;
        ComPtr<IWICImagingFactory> factory;
        if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))))return JGE_PLATFORM_ERROR;
        std::array<Image,16> images{};
        const float scale=shell->dpi/96.f;
        const uint32_t space=uint32_t(std::ceil(gap*scale));
        uint64_t wide=uint64_t(space)*(count-1);uint32_t high=0;
        float dipWidth=gap*(count-1),dipHeight=0;
        for(uint32_t i=0;i<count;++i){
            auto &image=images[i];const auto &source=sources[i];
            const auto opened=image.frame.open(*factory.Get(),source.bytes,source.byte_count);
            if(opened!=JGE_OK)return opened;
            const auto w=image.frame.width,h=image.frame.height;
            if(uint64_t(w)*h>maxPixels)return JGE_LIMIT;
            image.dipWidth=source.height*float(w)/float(h);
            if(!std::isfinite(image.dipWidth)||image.dipWidth>16384)return JGE_LIMIT;
            image.width=uint32_t(std::ceil(image.dipWidth*scale));image.height=uint32_t(std::ceil(source.height*scale));
            wide+=image.width;high=std::max(high,image.height);dipWidth+=image.dipWidth;dipHeight=std::max(dipHeight,source.height);
        }
        if(!wide||!high||wide>16384||uint64_t(wide)*high*4>maxPixels)return JGE_LIMIT;
        const auto width=uint32_t(wide),stride=width*4;
        std::vector<uint8_t> pixels(size_t(stride)*high,0);
        uint32_t x=0;
        for(uint32_t i=0;i<count;++i){
            auto &image=images[i];
            const uint32_t top=(high-image.height)/2;
            auto *destination=pixels.data()+size_t(top)*stride+size_t(x)*4;
            const auto capacity=UINT(pixels.data()+pixels.size()-destination);
            const auto copied=image.frame.copy(*factory.Get(),image.width,image.height,destination,stride,capacity);
            if(copied!=JGE_OK)return copied;
            x+=image.width+space;
        }
        // Publish only after every image decoded successfully; failure leaves
        // the previous caption asset intact. JGE owns the sole retained copy.
        return jui_shell_artwork(shell,pixels.data(),width,high,stride,dipWidth,dipHeight);
    }catch(...){return JGE_OUT_OF_MEMORY;}
}
