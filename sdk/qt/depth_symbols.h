// 绘制采用当前配色的测深符号，仅供 Qt 绘制后端使用。
#pragma once

#include <enc/color_scheme.h>
#include "nav_symbols.h"
#include <QImage>
#include <QPointF>
#include <QVector>

class QPainter;
class QPainterPath;

namespace enc::qt {

// 符号最宽的五码位以及质量圈伸出锚点的保守半径，单位为毫米。
constexpr double soundingMarginMm = 6.0;

// 普通点状沉船的单条 SY 指令。位图保留原像素和定位点，矢量以同一锚点的 96 DPI 坐标表示。
struct WreckSoundingGlyph {
    QString name;
    QImage image;
    QRectF bounds96;
    NavSymbol vector;
    QRect atlasRect;
};

// 依 OpenCPN 5.14.2 的米制 SNDFRM02 顺序返回只读字形，所有字形共享沉船锚点。
QVector<const WreckSoundingGlyph*> wreckSoundingGlyphs(double depth, double safetyDepth, bool swept,
                                                       bool unreliable, ColorScheme scheme);

// 供网格后端使用的 96 DPI 填充轮廓，数字、质量标记与 Qt 绘制共用码位。
QPainterPath soundingOutline(double depth, bool swept, bool unreliable);

// 在逻辑像素锚点处放置米制测深数字及质量记号，并按屏幕像素密度缩放。
void drawSounding(QPainter& painter, QPointF anchor, double depth, double safetyDepth,
                  bool swept, bool unreliable, double pixelsPerMm, ColorScheme scheme);

} // namespace enc::qt
