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
};
using SoundingFontProvider=std::function<std::shared_ptr<const SoundingFont>(double physicalDpi,double pixelsPerMm)>;
}
