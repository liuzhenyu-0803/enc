// o_senc.cpp 的制图线简化先作用于一条原始空间边的中间点，连接节点单独保留。
#include "senc_lines.h"
#include "../../third_party/opencpn/geoprim/LOD_reduce.h"
#include <algorithm>
#include <cmath>

namespace enc::qt {
namespace {
constexpr double rad = 3.14159265358979323846 / 180., radius = 6378137. * .9996;
// OpenCPN toSM 的球面墨卡托北坐标。
double northing(double lat)
{
    const double s = std::sin(std::clamp(lat, -89.999999, 89.999999) * rad);
    return .5 * std::log((1 + s) / (1 - s)) * radius;
}
}
SencLines::SencLines(const GeoPoint& origin, int scale, double longitude, OverlayProjection projection)
    : origin_(origin), north_(northing(origin.lat)), scale_(scale), longitude_(longitude),
      projection_(projection)
{
}

int SencLines::add(const Ring& points, const std::vector<LineEdgeEnd>& edges)
{
    Line line;
    line.edges = edges;
    line.meters.reserve(points.size());
    for (const auto& p : points)
        line.meters.emplace_back(std::remainder(p.lon - origin_.lon, 360.) * rad * radius,
                                 northing(p.lat) - north_);
    lines_.push_back(std::move(line));
    return int(lines_.size() - 1);
}

int SencLines::addEdge(const Ring& points, bool reversed, int recordId)
{
    const auto key = std::make_pair(recordId, reversed);
    if (recordId > 0) {
        const auto found = edgeIndices_.find(key);
        if (found != edgeIndices_.end())
            return found->second;
    }
    const auto i = add(points, {{points.size() - 1, reversed}});
    if (recordId > 0)
        edgeIndices_.emplace(key, i);
    return i;
}

std::optional<GlLinePlacement> SencLines::placement(const QTransform& screen) const
{
    if (projection_ != OverlayProjection::WebMercator || screen.type() > QTransform::TxScale ||
        screen.m11() == 0 || screen.m22() == 0)
        return {};
    return GlLinePlacement{screen.map(projectMeters({})),
                           {screen.m11() / (rad * radius), -screen.m22() / (rad * radius)}};
}

QPointF SencLines::projectPoint(const GeoPoint& p) const
{
    return projectMeters(
        {std::remainder(p.lon - origin_.lon, 360.) * rad * radius, northing(p.lat) - north_});
}

QPointF SencLines::projectMeters(QPointF meters) const
{
    const double lon = origin_.lon + float(meters.x()) / (rad * radius);
    const double north = north_ + float(meters.y());
    const double x = longitude_ + std::remainder(lon - longitude_, 360.);
    const double y = projection_ == OverlayProjection::WebMercator
                         ? -north / (rad * radius)
                         : -std::atan(std::sinh(north / radius)) / rad;
    return QPointF(x, y);
}

QPainterPath SencLines::compile(const Line& line, double tolerance) const
{
    QPainterPath result;
    const auto vertex = [&](std::size_t i) {
        // SENC 的 CE、EE、EC、CC 坐标均以浮点米写入。
        return projectMeters(line.meters[i]);
    };
    std::size_t first = 0;
    for (const auto& edge : line.edges) {
        const auto last = edge.end;
        if (last <= first || last >= line.meters.size())
            break;
        const auto count = last - first - 1;
        if (!count) {
            result.moveTo(vertex(first));
            result.lineTo(vertex(last));
            first = last;
            continue;
        }
        std::vector<std::size_t> indices;
        std::vector<double> input;
        const auto step = count / 1000 + 1;
        for (std::size_t j = 0; j < count; j += step) {
            const auto i = edge.reversed ? last - 1 - j : first + 1 + j;
            indices.push_back(i);
            input.push_back(line.meters[i].x());
            input.push_back(line.meters[i].y());
        }
        std::vector<int> retained;
        if (indices.size() > 5 && tolerance > .01) {
            retained = {0, int(indices.size() - 1)};
            DouglasPeucker(input.data(), 0, retained.back(), tolerance, &retained);
            std::sort(retained.begin(), retained.end());
        } else
            for (int i = 0; i < int(indices.size()); ++i)
                retained.push_back(i);
        const auto firstInside = indices[retained.front()], lastInside = indices[retained.back()];
        result.moveTo(vertex(first));
        result.lineTo(vertex(edge.reversed ? lastInside : firstInside));
        result.moveTo(vertex(firstInside));
        for (std::size_t j = 1; j < retained.size(); ++j)
            result.lineTo(vertex(indices[retained[j]]));
        result.moveTo(vertex(edge.reversed ? firstInside : lastInside));
        result.lineTo(vertex(last));
        first = last;
    }
    return result;
}

const QPainterPath& SencLines::cached(int index, double pixelsPerMm) const
{
    if (density_ != pixelsPerMm) {
        for (const auto& l : lines_)
            l.path = {};
        density_ = pixelsPerMm;
    }
    auto& line = lines_.at(index);
    if (line.path.isEmpty())
        line.path = compile(line, scale_ * .125 * 2 / (1000 * density_));
    return line.path;
}

QPainterPath SencLines::path(int index, double pixelsPerMm) const
{
    const std::lock_guard<std::mutex> guard(mutex_);
    return cached(index, pixelsPerMm);
}

QPainterPath SencLines::path(const std::vector<int>& indices, double pixelsPerMm) const
{
    const std::lock_guard<std::mutex> guard(mutex_);
    QPainterPath lines;
    for (int i : indices)
        lines.addPath(cached(i, pixelsPerMm));
    return lines;
}
std::size_t SencLines::bytes() const
{
    const std::lock_guard<std::mutex> guard(mutex_);
    std::size_t n = sizeof(*this) + sizeof(Line) * lines_.capacity() +
                    edgeIndices_.size() * (sizeof(void*) * 4 + sizeof(int) * 3);
    for (const auto& l : lines_)
        n += l.meters.capacity() * sizeof(QPointF) + l.edges.capacity() * sizeof(LineEdgeEnd) +
             std::size_t(l.path.capacity()) * sizeof(QPainterPath::Element);
    return n;
}
}
