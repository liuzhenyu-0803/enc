// 原生海图绘制与多幅接边共用的双精度墨卡托覆盖几何。
#pragma once
#include <enc/catalog.h>
#include <ogr_geometry.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>

namespace enc::gl::geo {
using Geometry = std::unique_ptr<OGRGeometry>;
inline constexpr double pi = 3.14159265358979323846;

// 向同一连续世界副本投影，独立内环和跨日期线的源边沿用最短经度变化。
inline void project(const Ring& points, OGRLineString& path, double reference, bool closed)
{
    const bool wholeWorld = closed && !points.empty() && std::all_of(points.begin(), points.end(), [](GeoPoint p) {
                                return std::abs(p.lon) == 180.;
                            });
    double x = reference;
    for (const auto p : points) {
        if (!std::isfinite(p.lon) || !std::isfinite(p.lat))
            throw std::runtime_error("海图路径包含无效坐标");
        const double lon = (p.lon + 180.) / 360.;
        x = wholeWorld ? lon : x + std::remainder(lon - x, 1.);
        const double latitude = std::clamp(p.lat, -85.05112877980659, 85.05112877980659) * pi / 180.;
        path.addPoint(x, .5 - std::asinh(std::tan(latitude)) / (2. * pi));
    }
    if (closed)
        path.closeRings();
}

// 环自交时先取得有效的面几何，GEOS 才能一致处理孔和不同面片之间的接触。
inline Geometry polygon(const Polygon& input, double reference)
{
    auto output = std::make_unique<OGRPolygon>();
    if (input.outer.size() < 3)
        return output;
    OGRLinearRing exterior;
    project(input.outer, exterior, reference, true);
    output->addRing(&exterior);
    for (const auto& part : input.holes) {
        if (part.size() < 3)
            continue;
        OGRLinearRing hole;
        project(part, hole, exterior.getX(0), true);
        output->addRing(&hole);
    }
    if (output->IsValid())
        return output;
    Geometry valid(output->MakeValid());
    if (!valid)
        throw std::runtime_error("不能修复海图面");
    return valid;
}

// 将靠近日期线的覆盖片对齐后求并，并排除 CATCOV=2 的位置。
inline Geometry coverageOf(const Cell& cell, double reference)
{
    Geometry coverage;
    for (const auto& area : cell.coverage) {
        auto piece = polygon(area, reference);
        if (piece->IsEmpty())
            continue;
        coverage = coverage ? Geometry(coverage->Union(piece.get())) : std::move(piece);
        if (!coverage)
            throw std::runtime_error("海图覆盖并集计算失败");
    }
    if (!coverage)
        return std::make_unique<OGRPolygon>();
    OGREnvelope extent;
    coverage->getEnvelope(&extent);
    for (const auto& excluded : cell.exclusions) {
        auto mask = polygon(excluded, reference);
        if (mask->IsEmpty())
            continue;
        OGREnvelope cut;
        mask->getEnvelope(&cut);
        const auto first = static_cast<int>(std::ceil(extent.MinX - cut.MaxX));
        const auto last = static_cast<int>(std::floor(extent.MaxX - cut.MinX));
        for (int copy = first; copy <= last; ++copy) {
            auto shifted = copy ? polygon(excluded, reference + copy) : Geometry{};
            Geometry clipped(coverage->Difference(copy ? shifted.get() : mask.get()));
            if (!clipped)
                throw std::runtime_error("海图覆盖排除区计算失败");
            // 原版忽略会吞掉全部正覆盖的 NOAA 无覆盖框。
            if (!clipped->IsEmpty()) coverage=std::move(clipped);
        }
    }
    return coverage;
}

// OGR 的几何操作可能返回集合；仅按请求遍历具有面积或长度的子几何。
template <class Visit> void eachGeometry(const OGRGeometry& shape, OGRwkbGeometryType kind, const Visit& visit)
{
    if (shape.IsEmpty())
        return;
    const auto type = wkbFlatten(shape.getGeometryType());
    if (type == kind)
        visit(shape);
    else if (OGR_GT_IsSubClassOf(type, wkbGeometryCollection)) {
        for (const auto* part : *shape.toGeometryCollection())
            eachGeometry(*part, kind, visit);
    }
}

// 在投影中构建有序裁剪矩形，供 GEOS 对真实单元覆盖与视口求交。
inline OGRPolygon rectangle(const OGREnvelope& box)
{
    OGRLinearRing ring;
    ring.addPoint(box.MinX, box.MinY);
    ring.addPoint(box.MaxX, box.MinY);
    ring.addPoint(box.MaxX, box.MaxY);
    ring.addPoint(box.MinX, box.MaxY);
    ring.closeRings();
    OGRPolygon result;
    result.addRing(&ring);
    return result;
}

}
