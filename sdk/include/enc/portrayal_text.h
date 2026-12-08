// OpenCPN 5.14.2 RenderT_All / RenderText 的桌面 GL 布局。字体度量和字形由宿主提供。
#pragma once
#include <algorithm>
#include <cstdint>

namespace enc::portrayal {
struct TextMetrics { int width, height, descent; };
struct TextPosition { int x, y; };

inline int chartTextPoints(int defaultPoints, int bodyPoints)
{
    return std::max(10, defaultPoints + std::min(20,bodyPoints) / 5);
}

inline TextPosition placeText(TextMetrics measured, int specXWidth, double dip,
                              int horizontal, int vertical, int xOffset, int yOffset)
{
    // 保留上游的整数除法顺序。字形纹理尺寸与用于对齐的度量可来自不同设备。
    const int height = int(((measured.height - measured.descent) * 8 / 10) * dip);
    const int width = int(measured.width * dip);
    int x = xOffset * specXWidth;
    if (horizontal == 1) x -= width / 2;
    if (horizontal == 2) x -= width;
    int y = -height * 10 / 8 + yOffset * height;
    if (vertical == 2) y += height / 2;
    if (vertical == 3) y += height;
    return {x,y};
}

// 上游将黑底上白色字形的三通道覆盖率平均，作为单通道纹理透明度。
inline std::uint8_t textCoverage(unsigned red, unsigned green, unsigned blue)
{
    return static_cast<std::uint8_t>((red+green+blue)/3);
}
}
