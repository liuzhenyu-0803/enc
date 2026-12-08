// OpenCPN RenderRasterSymbol 使用图集原始像素与定位点，大小和定位点分别截到物理像素。
#pragma once

namespace enc {
struct RasterSymbolBox { int left, top, width, height; };

// 调用方提供显示密度、符号大小及适用的比例尺因子合成后的物理像素倍率。
inline RasterSymbolBox rasterSymbolBox(int width, int height, int pivotX, int pivotY, double scale)
{
    return {-static_cast<int>(pivotX*scale), -static_cast<int>(pivotY*scale),
             static_cast<int>(width*scale), static_cast<int>(height*scale)};
}
}
