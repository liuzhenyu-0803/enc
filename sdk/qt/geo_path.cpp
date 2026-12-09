// 将海图中的线与面展开到连续的绘图经度，真实跨日期线的边不会绕行全球。
#include "geo_path.h"

#include <algorithm>
#include <cmath>

namespace enc::qt::geo {

namespace {
// 赤道为原点，南向为正。限制纬度以使墨卡托世界的纵坐标落在 [-180,180]。
double projectedY(double latitude, OverlayProjection projection)
{
    if (projection == OverlayProjection::Geographic)
        return -latitude;
    constexpr double radiansPerDegree = 0.01745329251994329577;
    constexpr double latitudeLimit = 85.05112877980659;
    const double phi = std::clamp(latitude, -latitudeLimit, latitudeLimit) * radiansPerDegree;
    return -std::asinh(std::tan(phi)) / radiansPerDegree;
}
}

QPointF projectAnchor(const GeoPoint& point, double longitude, OverlayProjection projection)
{
    return {longitude + std::remainder(point.lon - longitude, period), projectedY(point.lat, projection)};
}

QPainterPath projectLine(const Ring& points, OverlayProjection projection, bool closed)
{
    QPainterPath path;
    if (points.size() < (closed ? 3U : 2U))
        return path;
    // 从 -180° 到 +180° 的全球矩形必须保留整圈宽度。
    const bool worldSeam = closed && std::all_of(points.begin(), points.end(), [](const GeoPoint& p) {
        return std::abs(std::abs(p.lon) - 180.0) < 1e-9;
    });
    double x = points.front().lon;
    path.moveTo(x, projectedY(points.front().lat, projection));
    for (std::size_t i = 1; i < points.size(); ++i) {
        x = worldSeam ? points[i].lon : x + std::remainder(points[i].lon - x, period);
        path.lineTo(x, projectedY(points[i].lat, projection));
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

// CE、EC、CC 连接段按要素方向；EE 与 EE_REV 都顺读同一份内部顶点缓冲。
void appendDashEdge(QPainterPath& target, const Ring& edge, bool reversed,
                    OverlayProjection projection, double longitude)
{
    const auto append = [&](const Ring& part) {
        target.addPath(alignTo(projectLine(part, projection), longitude));
    };
    if (!reversed || edge.size() <= 3) {
        append(edge);
        return;
    }
    append({edge[0], edge[1]});
    append(Ring(edge.rbegin() + 1, edge.rend() - 1));
    append({edge[edge.size() - 2], edge.back()});
}

QPainterPath projectPolygon(const Polygon& polygon, OverlayProjection projection)
{
    QPainterPath path = projectLine(polygon.outer, projection, true);
    const double reference = path.boundingRect().center().x();
    for (const auto& hole : polygon.holes)
        path.addPath(alignTo(projectLine(hole, projection, true), reference));
    return path;
}

// 无数据区可能在日期线的另一侧编码，要从各个相交副本扣除。
QPainterPath coveragePath(const Cell& cell, OverlayProjection projection)
{
    QPainterPath path;
    for (const auto& polygon : cell.coverage) {
        QPainterPath part = projectPolygon(polygon, projection);
        if (path.isEmpty())
            path = part;
        else
            path = path.united(alignTo(part, path.boundingRect().center().x()));
    }
    for (const auto& excluded : cell.exclusions) {
        const auto mask = alignTo(projectPolygon(excluded, projection), path.boundingRect().center().x());
        for (int copy = -1; copy <= 1; ++copy) {
            const auto shifted = mask.translated(copy * period, 0);
            if (path.boundingRect().intersects(shifted.boundingRect())) {
                const auto clipped=path.subtracted(shifted).simplified();
                // OpenCPN 对会吞掉全部正覆盖的 NOAA 外框保留原覆盖。
                if (!clipped.isEmpty()) path=clipped;
            }
        }
    }
    return path;
}

} // namespace enc::qt::geo
