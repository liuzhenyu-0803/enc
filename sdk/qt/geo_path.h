// 覆盖边界与各类海图要素共用单元的投影和日期线展开方式。
#pragma once

#include <enc/catalog.h>
#include <enc/qt/overlay_projection.h>
#include <QPainterPath>

namespace enc::qt::geo {

constexpr double period = 360.0;
// PC 相机最多同时显示两个世界，最大缩放为每度一千万逻辑像素。
constexpr double maxViewportDegrees = 2.0 * period;
constexpr double maxPixelsPerDegree = 10000000.0;

// 将点投到参考经度附近的副本，世界宽统一取 360，纵轴向南。
QPointF projectAnchor(const GeoPoint& point, double longitude, OverlayProjection projection);
// 将连续折线或闭合边界沿最短经度方向展开，每个顶点与点要素使用相同的纵坐标。
QPainterPath projectLine(const Ring& points, OverlayProjection projection, bool closed = false);
// 将经度平移整数个周期，使多边形位于参考经度附近。
QPainterPath alignTo(QPainterPath path, double longitude);
// OpenCPN 的 GL 虚线按 SENC 内部顶点的源方向取相位，连接段按要素方向。
void appendDashEdge(QPainterPath& target, const Ring& edge, bool reversed,
                    OverlayProjection projection, double longitude);
// 保留外环和内环，生成奇偶填充的投影面。
QPainterPath projectPolygon(const Polygon& polygon, OverlayProjection projection);
// 合并单元的有效覆盖并扣除显式无数据区，供接边和单元叠加共用。
QPainterPath coveragePath(const Cell& cell, OverlayProjection projection = OverlayProjection::Geographic);

} // namespace enc::qt::geo
