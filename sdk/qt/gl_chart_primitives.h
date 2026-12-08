// Qt GL 图面中需要原生片元与原生宽线覆盖规则的图元。
#pragma once
#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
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
// 按物理像素重复最邻近的直通道 RGBA 图案，裁剪由调用方设置。
bool drawChartGlPattern(QPainter&, const QImage& tile, QRectF bounds, QPointF physicalOrigin);
}
