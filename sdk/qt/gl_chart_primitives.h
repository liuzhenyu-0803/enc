// Qt GL 图面中需要原生片元与原生宽线覆盖规则的图元。
#pragma once
#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QVector>
class QPainter;
class QPainterPath;
class QImage;

namespace enc::qt {
// SENC 米坐标原点在逻辑屏幕的位置及每米的水平和垂直有符号比例。
struct GlLinePlacement {
    QPointF origin;
    QSizeF pixelScale;
};
// period 为物理像素，等于零时提交实线。坐标与当前 QPainter 的逻辑位置一致。
bool drawChartGlLines(QPainter&, const QPainterPath&, QColor, double width, double period, double fraction,
                      const GlLinePlacement* placement = nullptr);
// RenderMPSArray 在共同标位绘制一组数字。矩形与相对位置均以物理像素表示。
struct GlDigit { QRect source; QPoint offset; };
bool drawChartGlDigits(QPainter&, QPointF anchor, const QImage& atlas, const QVector<GlDigit>&, QColor);
// 按物理像素重复最邻近的直通道 RGBA 图案，裁剪由调用方设置。
bool drawChartGlPattern(QPainter&, const QImage& tile, QRectF bounds, QPointF physicalOrigin);
}
