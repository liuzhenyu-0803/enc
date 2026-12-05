// 将海图中的线与面展开到连续的绘图经度，真实跨日期线的边不会绕行全球。
#include "geo_path.h"

#include <algorithm>
#include <cmath>

namespace enc::qt::geo {

QPainterPath projectLine(const Ring& points, bool closed)
{
    QPainterPath path;
    if (points.size() < (closed ? 3U : 2U))
        return path;
    // 从 -180° 到 +180° 的全球矩形必须保留整圈宽度。
    const bool worldSeam = closed && std::all_of(points.begin(), points.end(), [](const GeoPoint& p) {
        return std::abs(std::abs(p.lon) - 180.0) < 1e-9;
    });
    double x = points.front().lon;
    path.moveTo(x, -points.front().lat);
    for (std::size_t i = 1; i < points.size(); ++i) {
        x = worldSeam ? points[i].lon : x + std::remainder(points[i].lon - x, period);
        path.lineTo(x, -points[i].lat);
    }
    if (closed)
        path.closeSubpath();
    return path;
}

QPainterPath alignTo(QPainterPath path, double longitude)
{
    const double turns = std::round((longitude - path.boundingRect().center().x()) / period);
    path.translate(turns * period, 0);
    return path;
}

QPainterPath projectPolygon(const Polygon& polygon)
{
    QPainterPath path = projectLine(polygon.outer, true);
    const double reference = path.boundingRect().center().x();
    for (const auto& hole : polygon.holes)
        path.addPath(alignTo(projectLine(hole, true), reference));
    return path;
}

} // namespace enc::qt::geo
