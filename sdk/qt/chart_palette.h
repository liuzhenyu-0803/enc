// 将共享海图色表转换成 Qt 画笔颜色。
#pragma once
#include <enc/chart_palette.h>
#include <QColor>

namespace enc::qt {
using enc::ChartColor;

// 保留显示库的原始颜色，用于栅格绘制和纹理。
inline QColor chartColor(ColorScheme scheme, ChartColor token)
{
    const auto rgb = colorRgb(scheme, token);
    return QColor(rgb[0], rgb[1], rgb[2]);
}
}
