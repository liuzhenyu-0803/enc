// o_senc.cpp 的制图线简化先作用于一条原始空间边的中间点，连接节点单独保留。
#include "senc_lines.h"
#include "lookup_engine.h"
#include "../src/senc_coordinates.h"
#include "../src/senc_edge_order.h"
#include <algorithm>
#include <cmath>

namespace enc::qt {
namespace {
constexpr double rad = senc::radians, radius = senc::radius;
using senc::northing;
}
SencLines::SencLines(const GeoPoint& origin, const DayChart& chart, double longitude, OverlayProjection projection)
    : origin_(origin), north_(northing(origin.lat)), scale_(chart.compilationScale), longitude_(longitude),
      projection_(projection)
{
    for (bool symbolized : {false,true})
        connectors_[symbolized]=senc::connectorDirections(chart.sencEdgeUses,chart.objects,lookupEngine(),symbolized);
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
    const auto i = add(points, {{points.size() - 1, reversed, recordId}});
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
    const auto xy = senc::projectedPoint(p,origin_,north_);
    const double y = projection_ == OverlayProjection::WebMercator ? xy.second : std::atan(std::sinh(xy.second*rad))/rad;
    return {longitude_ + std::remainder(xy.first-longitude_,360.),y};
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

QPainterPath SencLines::compile(const Line& line, double tolerance,const senc::EdgePriorities* owners,int priority) const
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
        senc::edgeRuns(first,edge,senc::connectorReversed(connectors_[symbolized_],edge.recordId,edge.reversed),tolerance,[&](std::size_t i) {
            const auto p=line.meters[i];
            return std::make_pair(p.x(),p.y());
        },[&](const auto& indices) {
            const auto bits=owners ? owners->mask(edge.recordId,edge.reversed,priority) : unsigned(senc::Full);
            if (!(bits & (indices.front()==first ? senc::Start : indices.back()==last ? senc::End : senc::Middle))) return;
            result.moveTo(vertex(indices.front()));
            for (std::size_t i=1;i<indices.size();++i) result.lineTo(vertex(indices[i]));
        });
        first = last;
    }
    return result;
}

const QPainterPath& SencLines::cached(int index, double pixelsPerMm, bool symbolized) const
{
    if (density_ != pixelsPerMm || symbolized_ != symbolized) {
        symbolized_ = symbolized;
        for (const auto& l : lines_)
            l.path = {};
        density_ = pixelsPerMm;
    }
    auto& line = lines_.at(index);
    if (line.path.isEmpty())
        line.path = compile(line, scale_ * .125 * 2 / (1000 * density_));
    return line.path;
}

QPainterPath SencLines::selected(int index,double pixelsPerMm,bool symbolized,const senc::EdgePriorities* owners,int priority) const
{
    const auto& normal=cached(index,pixelsPerMm,symbolized);
    if (owners && !owners->owners.empty()) {
        const auto& line=lines_.at(index);
        for (const auto& edge:line.edges)
            if (owners->mask(edge.recordId,edge.reversed,priority)!=senc::Full)
                return compile(line,scale_*.25/(1000*pixelsPerMm),owners,priority);
    }
    return normal;
}

QPainterPath SencLines::path(int index, double pixelsPerMm, bool symbolized,const senc::EdgePriorities* owners,int priority) const
{
    const std::lock_guard<std::mutex> guard(mutex_);
    return selected(index,pixelsPerMm,symbolized,owners,priority);
}

QPainterPath SencLines::path(const std::vector<int>& indices, double pixelsPerMm, bool symbolized,const senc::EdgePriorities* owners,int priority) const
{
    const std::lock_guard<std::mutex> guard(mutex_);
    QPainterPath lines;
    for (int i : indices)
        lines.addPath(selected(i,pixelsPerMm,symbolized,owners,priority));
    return lines;
}
std::size_t SencLines::bytes() const
{
    const std::lock_guard<std::mutex> guard(mutex_);
    std::size_t n = sizeof(*this) + sizeof(Line) * lines_.capacity() +
                    edgeIndices_.size() * (sizeof(void*) * 4 + sizeof(int) * 3);
    for (const auto& table:connectors_) n+=table.size()*(sizeof(void*)*4+sizeof(std::pair<int,bool>));
    for (const auto& l : lines_)
        n += l.meters.capacity() * sizeof(QPointF) + l.edges.capacity() * sizeof(LineEdgeEnd) +
             std::size_t(l.path.capacity()) * sizeof(QPainterPath::Element);
    return n;
}
}
