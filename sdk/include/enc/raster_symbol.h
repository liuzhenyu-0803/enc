// OpenCPN RenderRasterSymbol 使用图集原始像素与定位点，大小和定位点分别截到物理像素。
#pragma once
#include <cmath>

namespace enc {
struct RasterSymbolBox { int left, top, width, height; };

// RenderRasterSymbol 先转换整数屏幕角点，再用 BBObj.IntersectIn 严格检查是否位于面外包框内部。
inline bool rasterSymbolFitsArea(RasterSymbolBox symbol,double anchorX,double anchorY,
                                 double left,double top,double right,double bottom)
{
    const double x=anchorX+symbol.left,y=anchorY+symbol.top;
    return std::trunc(x)>left && std::trunc(x+symbol.width)<right &&
           std::trunc(y)>top && std::trunc(y+symbol.height)<bottom;
}

// 调用方提供显示密度、符号大小及适用的比例尺因子合成后的物理像素倍率。
inline RasterSymbolBox rasterSymbolBox(int width, int height, int pivotX, int pivotY, double scale)
{
    return {-static_cast<int>(pivotX*scale), -static_cast<int>(pivotY*scale),
             static_cast<int>(width*scale), static_cast<int>(height*scale)};
}
}
