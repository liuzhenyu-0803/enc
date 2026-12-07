// 覆盖边界与海图要素共用同一等经纬度投影和日期线展开方式。
#pragma once

#include <enc/catalog.h>
#include <QPainterPath>

namespace enc::qt::geo {

constexpr double period = 360.0;
// PC 相机最多同时显示两个世界，最大缩放为每度一千万逻辑像素。
constexpr double maxViewportDegrees = 2.0 * period;
constexpr double maxPixelsPerDegree = 10000000.0;

// 将连续折线或闭合边界沿最短经度方向展开，纬度转为向下的绘图坐标。
QPainterPath projectLine(const Ring& points, bool closed = false);
// 将经度平移整数个周期，使多边形位于参考经度附近。
QPainterPath alignTo(QPainterPath path, double longitude);
// 保留外环和内环，生成奇偶填充的投影面。
QPainterPath projectPolygon(const Polygon& polygon);
// 合并单元的有效覆盖并扣除显式无数据区，供接边和单元叠加共用。
QPainterPath coveragePath(const Cell& cell);

} // namespace enc::qt::geo
