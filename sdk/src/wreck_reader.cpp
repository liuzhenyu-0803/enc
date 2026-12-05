// 解码点状和面状沉船，只在首次读取单元时计算水深区与沉船的精确空间关系。
#include "wreck_reader.h"
#include "day_fields.h"
#include "feature_reader.h"

#include <algorithm>
#include <cmath>
#include <type_traits>

namespace enc::s57 {
namespace {

// 将线的连续顶点落到距离前一个顶点最近的经度副本上，避免跨日界线的假长边。
void unwrapLine(OGRLineString& line, double first)
{
    for (int i = 0; i < line.getNumPoints(); ++i) {
        const double x = first + std::remainder(line.getX(i) - first, 360.0);
        line.setPoint(i, x, line.getY(i));
        first = x;
    }
}

// 面的各环展开到同一经度副本，覆盖整圈经度的矩形保留其宽度。
void unwrapPolygon(OGRPolygon& polygon, double first)
{
    auto& outer = *polygon.getExteriorRing();
    bool fullLongitude = true;
    for (int i = 0; i < outer.getNumPoints(); ++i)
        fullLongitude &= std::abs(std::abs(outer.getX(i)) - 180.0) < 1e-9;
    if (fullLongitude) {
        const double shift = first - outer.getX(0);
        for (int i = 0; i < outer.getNumPoints(); ++i)
            outer.setPoint(i, outer.getX(i) + shift, outer.getY(i));
    } else {
        unwrapLine(outer, first);
    }
    OGREnvelope box;
    outer.getEnvelope(&box);
    for (int i = 0; i < polygon.getNumInteriorRings(); ++i)
        unwrapLine(*polygon.getInteriorRing(i), (box.MinX + box.MaxX) * 0.5);
}

// 读取连续经度空间的包围盒，供简略候选查询使用。
CPLRectObj bounds(const OGRGeometry& geometry)
{
    OGREnvelope box;
    geometry.getEnvelope(&box);
    return {box.MinX, box.MinY, box.MaxX, box.MaxY};
}

// 对集合逐个处理，以保留多面内的独立锚点、内环与邻接水域。
template<class Visitor>
void eachPart(const OGRGeometry& geometry, Visitor visit)
{
    const auto type = wkbFlatten(geometry.getGeometryType());
    if (type == wkbMultiPolygon) {
        const auto& parts = *geometry.toGeometryCollection();
        for (const auto* part : parts)
            visit(*part);
    } else {
        visit(geometry);
    }
}

// 源边上的连续两点也必须是目标面外环或内环上的连续两点，避免共节点多面串边。
bool hasSegment(const Ring& ring, GeoPoint a, GeoPoint b)
{
    const auto equal = [](GeoPoint p, GeoPoint q) { return p.lon == q.lon && p.lat == q.lat; };
    for (std::size_t i = 1; i < ring.size(); ++i) {
        if ((equal(ring[i-1], a) && equal(ring[i], b)) ||
            (equal(ring[i-1], b) && equal(ring[i], a)))
            return true;
    }
    return false;
}

} // namespace

// 点共用空间节点质量；面始终保留完整填充几何，边界仅登记未掩蔽的空间边。
void WreckReader::append(const OGRFeature& feature)
{
    int n = 0, nk = 0, nm = 0, no = 0;
    const int* ids = feature.GetFieldAsIntegerList("NAME_RCID", &n);
    const int* kinds = feature.GetFieldAsIntegerList("NAME_RCNM", &nk);
    const int* masks = feature.GetFieldAsIntegerList("MASK", &nm);
    const int* orientations = feature.GetFieldAsIntegerList("ORNT", &no);
    if (!ids || !kinds || !masks || !orientations || n == 0 || n != nk || n != nm || n != no)
        throw std::runtime_error("沉船的空间引用缺失或长度不一致");
    const bool point = feature.GetFieldAsInteger("PRIM") == 1;
    if (point && (n != 1 || kinds[0] != 110))
        throw std::runtime_error("点状沉船未引用单个孤立节点");
    if (point && masks[0] == 1)
        return;
    const auto* geometry = feature.GetGeometryRef();
    if (!geometry || geometry->IsEmpty())
        throw std::runtime_error("沉船缺少几何");

    Wreck record;
    record.objectIndex = appendFeatureInfo(feature, chart_);
    record.category = feature.GetFieldAsInteger("CATWRK");
    record.waterLevel = feature.GetFieldAsInteger("WATLEV");
    record.exposition = feature.GetFieldAsInteger("EXPSOU");
    record.scaleMinimum = feature.GetFieldAsInteger("SCAMIN");
    record.depth = depthField(feature, "VALSOU");
    record.quality = attributeCodes(feature, "QUASOU");
    record.technique = attributeCodes(feature, "TECSOU");
    record.status = attributeCodes(feature, "STATUS");

    const auto first = chart_.wrecks.size();
    eachPart(*geometry, [&](const OGRGeometry& source) {
        if (source.IsEmpty())
            throw std::runtime_error("沉船包含空的几何部件");
        Part part{std::unique_ptr<OGRGeometry>(source.clone()), {}, chart_.wrecks.size()};
        auto& wreck = chart_.wrecks.emplace_back(record);
        const auto type = wkbFlatten(source.getGeometryType());
        if (point && type == wkbPoint) {
            const auto& mark = *source.toPoint();
            wreck.position = checkedPoint(mark.getX(), mark.getY());
            pointNodes[ids[0]].push_back(part.index);
        } else if (!point && type == wkbPolygon) {
            appendPolygons(&source, wreck.areas);
            unwrapPolygon(*part.geometry->toPolygon(), wreck.areas.front().outer.front().lon);
            // 凹面或带洞面不能以质心作标志锚点，质心可能位于面外。
            std::unique_ptr<OGRGeometry> anchor(OGRGeometry::FromHandle(
                OGR_G_PointOnSurface(OGRGeometry::ToHandle(part.geometry.get()))));
            if (!anchor || anchor->IsEmpty())
                throw readError("无法定位沉船面内的符号锚点");
            const auto& p = *anchor->toPoint();
            wreck.position = checkedPoint(std::remainder(p.getX(), 360.0), p.getY());
        } else {
            throw std::runtime_error("沉船的空间引用与点面几何不一致");
        }
        part.bounds = bounds(*part.geometry);
        parts_.push_back(std::move(part));
    });
    if (!point) {
        for (int i = 0; i < n; ++i) {
            if (masks[i] == 1)
                continue;
            if (kinds[i] != 130 || (orientations[i] != 1 && orientations[i] != 2))
                throw std::runtime_error("面状沉船的空间边类型或方向无效");
            edgeRefs[ids[i]].push_back({first, chart_.wrecks.size(), orientations[i] == 2});
        }
    }
}

// 单元内沉船索引只用于读取期，将精确几何运算限制在实际附近的沉船。
void WreckReader::index()
{
    if (parts_.empty())
        return;
    if (!OGRGeometryFactory::haveGEOS())
        throw std::runtime_error("沉船水域的精确判定需要 GDAL 启用 GEOS");
    CPLRectObj extent{-540.0, -90.0, 540.0, 90.0};
    tree_.reset(CPLQuadTreeCreate(&extent, nullptr));
    for (auto& part : parts_)
        CPLQuadTreeInsertWithBounds(tree_.get(), &part, &part.bounds);
}

// 水域可能带内环，临近日期变更线时另查相邻世界；点落在共同边界时关联两侧。
void WreckReader::associate(const OGRFeature& feature)
{
    if (!tree_)
        return;
    const auto* source = feature.GetGeometryRef();
    if (!source || source->IsEmpty())
        return;
    const WreckWater water{feature.GetDefnRef()->GetName(), feature.GetFieldAsInteger("RCID"),
                           depthField(feature, "DRVAL1"),
                           depthField(feature, "DRVAL2")};
    eachPart(*source, [&](const OGRGeometry& original) {
        if (original.IsEmpty())
            return;
        if (wkbFlatten(original.getGeometryType()) != wkbPolygon)
            throw std::runtime_error("水域的面记录缺少多边形几何");
        auto box = bounds(original);
        const OGRGeometry* geometry = &original;
        std::unique_ptr<OGRGeometry> continuous;
        if (box.maxx - box.minx > 180.0) {
            continuous.reset(original.clone());
            const auto* line = original.toPolygon()->getExteriorRing();
            unwrapPolygon(*continuous->toPolygon(), line->getX(0));
            geometry = continuous.get();
            box = bounds(*geometry);
        }
        for (const double shift : {0.0, -360.0, 360.0}) {
            const CPLRectObj search{box.minx + shift, box.miny, box.maxx + shift, box.maxy};
            int count = 0;
            std::unique_ptr<void*, decltype(&CPLFree)> hits(
                CPLQuadTreeSearch(tree_.get(), &search, &count), CPLFree);
            if (!count)
                continue;
            const OGRGeometry* area = geometry;
            std::unique_ptr<OGRGeometry> shifted;
            if (shift != 0) {
                shifted.reset(geometry->clone());
                const auto* line = geometry->toPolygon()->getExteriorRing();
                unwrapPolygon(*shifted->toPolygon(), line->getX(0) + shift);
                area = shifted.get();
            }
            auto prepared = OGRCreatePreparedGeometry(OGRGeometry::ToHandle(const_cast<OGRGeometry*>(area)));
            std::unique_ptr<std::remove_pointer_t<OGRPreparedGeometryH>, decltype(&OGRDestroyPreparedGeometry)>
                preparedOwner(prepared, OGRDestroyPreparedGeometry);
            if (!prepared)
                throw readError("无法计算沉船附近的水域");
            for (int i = 0; i < count; ++i) {
                const auto& part = *static_cast<const Part*>(hits.get()[i]);
                if (!OGRPreparedGeometryIntersects(prepared, OGRGeometry::ToHandle(part.geometry.get())))
                    continue;
                auto& wreck = chart_.wrecks[part.index];
                const bool underlying = wreck.areas.empty() || !area->Touches(part.geometry.get());
                // 多面水域的多个部件与同一沉船接触时只保留一条源记录。
                auto& waters = wreck.waters;
                if (waters.empty() || waters.back().objectClass != water.objectClass ||
                    waters.back().recordId != water.recordId)
                    waters.push_back(water);
                waters.back().underlying |= underlying;
            }
        }
    });
}

// 面边使用空间记录而非几何轮廓，从而保留掩蔽边、逐边 QUAPOS 和要素中的方向。
void WreckReader::appendEdge(int id, const Ring& points, int quality)
{
    for (const auto& ref : edgeRefs.at(id)) {
        for (auto index = ref.first; index < ref.end; ++index) {
            auto& wreck = chart_.wrecks[index];
            if (ref.end - ref.first > 1) {
                const auto& polygon = wreck.areas.front();
                const auto belongs = [&](const Ring& r) { return hasSegment(r, points[0], points[1]); };
                if (!belongs(polygon.outer) && !std::any_of(polygon.holes.begin(), polygon.holes.end(), belongs))
                    continue;
            }
            auto& target = wreck.edges.emplace_back(WreckEdge{points, quality});
            if (ref.reversed)
                std::reverse(target.points.begin(), target.points.end());
        }
    }
}

} // namespace enc::s57
