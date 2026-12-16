// 球面短弧航行模拟。根据绝对模拟时间求值，结果不依赖帧率或历史采样。
#include "enc/navigation.h"

#include <cmath>
#include <stdexcept>

namespace enc::nav {
namespace {

constexpr double earthRadiusMeters = 6371008.8;
constexpr double radiansPerDegree = 3.14159265358979323846 / 180.0;
constexpr double metersPerSecondPerKnot = 1852.0 / 3600.0;
constexpr double boundaryToleranceMeters = 1e-8; // 避免航点处米与秒互转的舍入误差。

// 单位球上的三维向量，不需要在日期线处展开经度。
struct Vector {
    double x, y, z;
};

// 以地心为原点，将经纬度映射到单位球面。
Vector unitPoint(GeoPoint point)
{
    if (!std::isfinite(point.lon) || !std::isfinite(point.lat) ||
        std::abs(point.lon) > 180.0 || std::abs(point.lat) > 90.0)
        throw std::invalid_argument("航点经纬度无效");
    const double lon = point.lon * radiansPerDegree;
    const double lat = point.lat * radiansPerDegree;
    return {std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat)};
}

// 向量叉积的方向决定沿航线行进时的转轴与切向。
Vector cross(Vector a, Vector b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// 单位向量点积为夹角余弦。
double dot(Vector a, Vector b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// 从出发点朝切向旋转，按已行进的圆心角求当前位置。
GeoPoint pointAlong(Vector start, Vector normal, double angle)
{
    const Vector tangent = cross(normal, start);
    const double c = std::cos(angle), s = std::sin(angle);
    const double x = start.x * c + tangent.x * s;
    const double y = start.y * c + tangent.y * s;
    const double z = start.z * c + tangent.z * s;
    return {std::atan2(y, x) / radiansPerDegree, std::atan2(z, std::hypot(x, y)) / radiansPerDegree};
}

// 在船位处把大圆切向投影到正东和正北，取得当前方向而非整段的初始方位。
double bearing(GeoPoint point, Vector normal)
{
    const double lon = point.lon * radiansPerDegree;
    const Vector east{-std::sin(lon), std::cos(lon), 0};
    const Vector up = unitPoint(point);
    const Vector north = cross(up, east);
    const Vector direction = cross(normal, up);
    const double degrees = std::atan2(dot(direction, east), dot(direction, north)) / radiansPerDegree;
    return std::fmod(degrees + 360.0, 360.0);
}

} // namespace

// 一次遍历校验整条航线并累计总长，只保留当前航段供插值。
Sample simulate(const std::vector<GeoPoint>& route, double speedKnots, double elapsedSeconds)
{
    if (route.size() < 2)
        throw std::invalid_argument("航线至少需要两个航点");
    if (!std::isfinite(speedKnots) || speedKnots <= 0 ||
        !std::isfinite(elapsedSeconds) || elapsedSeconds < 0)
        throw std::invalid_argument("模拟航速或经过时间无效");

    const double traveled = speedKnots * metersPerSecondPerKnot * elapsedSeconds;
    double total = 0, legStart = 0;
    std::size_t next = 1;
    Vector start = unitPoint(route.front()), normal{};
    Vector a = start;
    for (std::size_t i = 1; i < route.size(); ++i) {
        const Vector b = unitPoint(route[i]);
        const Vector axis = cross(a, b);
        const double sine = std::sqrt(dot(axis, axis));
        const double length = earthRadiusMeters * std::atan2(sine, dot(a, b));
        if (length < 1.0)
            throw std::invalid_argument("相邻航点至少相隔一米");
        if (sine < 1e-14)
            throw std::invalid_argument("相邻航点互为对跖点，无法确定唯一航段");

        // 恰好经过航点时采用新航段的方向，避免下一航点落在船后。
        if (traveled + boundaryToleranceMeters >= total) {
            next = i;
            legStart = total;
            start = a;
            normal = {axis.x / sine, axis.y / sine, axis.z / sine};
        }
        total += length;
        a = b;
    }

    const bool arrived = traveled + boundaryToleranceMeters >= total;
    GeoPoint position = route[next - 1];
    if (arrived)
        position = route.back();
    else if (traveled > legStart + boundaryToleranceMeters)
        position = pointAlong(start, normal, (traveled - legStart) / earthRadiusMeters);
    return {position, total, arrived ? 0.0 : total - traveled, bearing(position, normal), next, arrived};
}

} // namespace enc::nav
