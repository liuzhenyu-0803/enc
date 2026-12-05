// 绘制采用当前配色的测深符号，仅供 Qt 绘制后端使用。
#pragma once

#include <enc/color_scheme.h>
#include <QPointF>

class QPainter;

namespace enc::qt {

// 符号最宽的五码位以及质量圈伸出锚点的保守半径，单位为毫米。
constexpr double soundingMarginMm = 6.0;

// 在逻辑像素锚点处放置米制测深数字及质量记号，并按屏幕像素密度缩放。
void drawSounding(QPainter& painter, QPointF anchor, double depth, double safetyDepth,
                  bool swept, bool unreliable, double pixelsPerMm, ColorScheme scheme);

} // namespace enc::qt
