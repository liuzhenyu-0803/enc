// 普通 SOUNDG 的设备数字字体，危险物 VALSOU 另用显示库图集。
#pragma once
#include <enc/gl/overlay_renderer.h>
#include <enc/raster_symbol.h>
namespace enc::gl {
// 白色直通道 RGBA 的共用纹理；每位数字的源矩形含上游规定的相邻空白。
struct SoundingFont {
    std::shared_ptr<const SymbolAtlas> atlas;
    std::array<RasterSymbolBox,10> digits;
    double dipFactor=1;

    // RenderMPSArray 先按码位取整定位点，再应用设备缩放，返回相对测点的物理像素框。
    RasterSymbolBox digitBox(int slot, int digit) const {
        const auto& rect = digits.at(digit);
        const int pivotX = slot < 4 ? rect.width * slot : (slot == 4 ? -rect.width : 0);
        const int pivotY = slot < 5 ? rect.height / 2 : rect.height / 5;
        return {-int(pivotX * dipFactor), -int(pivotY * dipFactor), rect.width, rect.height};
    }
};
using SoundingFontProvider=std::function<std::shared_ptr<const SoundingFont>(double physicalDpi,double pixelsPerMm)>;
}
