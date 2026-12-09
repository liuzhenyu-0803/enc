// 绘制采用当前配色的测深符号，仅供 Qt 绘制后端使用。
#pragma once

#include <enc/color_scheme.h>
#include <enc/depth_display.h>
#include "nav_symbols.h"
#include <QImage>
#include <QPointF>
#include <QVector>
#include <QTransform>

class QPainter;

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

// 依 OpenCPN 5.14.2 的 SNDFRM02 顺序返回只读字形，所有字形共享沉船锚点。
QVector<const WreckSoundingGlyph*> wreckSoundingGlyphs(double depth, double safetyDepth, bool swept,
                                                       bool unreliable, ColorScheme scheme, DepthUnit unit = DepthUnit::Metres);

// GetDoublePixFromLLROT 使用精确半幅宽高；其它 ENC 图示以截整半幅定位。
inline QTransform soundingTransform(const QTransform& projection, const QRectF& viewport, double ratio)
{
    const auto size = projection.mapRect(viewport).size() * ratio;
    return projection * QTransform::fromTranslate((qRound64(size.width()) % 2) * .5 / ratio,
                                                    (qRound64(size.height()) % 2) * .5 / ratio);
}

// 在逻辑像素锚点处放置选定单位的测深数字及质量记号，并按屏幕像素密度缩放。
void drawSounding(QPainter& painter, QPointF anchor, double depth, double safetyDepth,
                  bool swept, bool unreliable, double dpi, double pixelsPerMm, ColorScheme scheme, DepthUnit unit = DepthUnit::Metres);

} // namespace enc::qt
