// OpenCPN RenderGLLS 在物理高密度显示器上的普通制图线宽。
#pragma once
#include <algorithm>

namespace enc::gl {
// 输入为 LS 指令的名义像素宽度，返回传给 GL 的物理像素宽度。
constexpr double cartographicLineWidth(double nominal, double pixelsPerMm)
{
    const double pixels = pixelsPerMm > 7 ? nominal * pixelsPerMm / 6.0 : nominal;
    return std::max(1.0, pixels);
}
}
