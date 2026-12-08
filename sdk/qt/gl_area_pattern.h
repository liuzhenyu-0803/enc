// 桌面 S-52 面图案使用帧缓冲像素纹理和 SENC 局部参考点。
#pragma once
#include "lookup_graphics.h"
#include <enc/day_chart.h>
#include <enc/qt/overlay_projection.h>

namespace enc::qt::lookup {
// 宿主纹理构建使用的物理像素 POT 图案，供原生 SDK 对照同一份图形资源。
QImage glPatternTile(const Graphic& graphic,const Palette& palette,float density);
// 将上游以对象中心纬度兼作东西、南北局部米坐标的 AP 参考点投到 SDK 空间。
QPointF patternAnchor(const GeoPoint& origin, const QRectF& bounds, double longitude, OverlayProjection projection);
// 采用最近邻、透明补齐及交错的 POT 纹理覆盖面，origin 为左上坐标系中的逻辑像素。
void paintGlAreaPattern(QPainter& painter, const Graphic& graphic, const Palette& palette,
                        const QPainterPath& path, double pixelsPerMm, QPointF origin);
}
