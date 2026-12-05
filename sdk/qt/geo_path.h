// 覆盖边界与海图要素共用同一等经纬度投影和日期线展开方式。
#pragma once

#include <enc/catalog.h>
#include <QPainterPath>

namespace enc::qt::geo {

constexpr double period = 360.0;

// 将连续折线或闭合边界沿最短经度方向展开，纬度转为向下的绘图坐标。
QPainterPath projectLine(const Ring& points, bool closed = false);
// 将经度平移整数个周期，使多边形位于参考经度附近。
QPainterPath alignTo(QPainterPath path, double longitude);
// 保留外环和内环，生成奇偶填充的投影面。
QPainterPath projectPolygon(const Polygon& polygon);

} // namespace enc::qt::geo
