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

// 无数据区可能在日期线的另一侧编码，要从各个相交副本扣除。
QPainterPath coveragePath(const Cell& cell)
{
    QPainterPath path;
    for (const auto& polygon : cell.coverage) {
        QPainterPath part = projectPolygon(polygon);
        if (path.isEmpty())
            path = part;
        else
            path = path.united(alignTo(part, path.boundingRect().center().x()));
    }
    for (const auto& excluded : cell.exclusions) {
        const auto mask = alignTo(projectPolygon(excluded), path.boundingRect().center().x());
        for (int copy = -1; copy <= 1; ++copy) {
            const auto shifted = mask.translated(copy * period, 0);
            if (path.boundingRect().intersects(shifted.boundingRect()))
                path = path.subtracted(shifted);
        }
    }
    return path;
}

} // namespace enc::qt::geo
