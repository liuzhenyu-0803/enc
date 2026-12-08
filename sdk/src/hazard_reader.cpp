// 解码水下障碍，首次读取单元时计算障碍几何与水深区的精确空间关系。
#include "hazard_reader.h"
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

// 以沿线距离的一半作为锚点，在日期变更线两侧使用连续经度。
GeoPoint lineAnchor(OGRLineString& line)
{
    if (line.getNumPoints() < 2)
        throw std::runtime_error("线状碍航物顶点不足");
    unwrapLine(line, line.getX(0));
    OGRPoint anchor;
    line.Value(line.get_Length() / 2.0, &anchor);
    return checkedPoint(std::remainder(anchor.getX(), 360.0), anchor.getY());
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
    if (type == wkbMultiPolygon || type == wkbMultiLineString) {
        const auto& parts = *geometry.toGeometryCollection();
        for (const auto* part : parts)
            visit(*part);
    } else {
        visit(geometry);
    }
}

// 比对空间边的第一个线段，区分共用端点的多个线、面部件。
bool hasSegment(const OGRLineString& line, GeoPoint a, GeoPoint b)
{
    const auto equal = [&](int i, GeoPoint p) {
        return std::abs(std::remainder(line.getX(i) - p.lon, 360.0)) < 1e-10 && line.getY(i) == p.lat;
    };
    for (int i = 1; i < line.getNumPoints(); ++i) {
        if ((equal(i-1, a) && equal(i, b)) || (equal(i-1, b) && equal(i, a)))
            return true;
    }
    return false;
}

// 拓扑记录的边只分给含有对应线段的几何部件，同时检查多边形内环。
bool belongsTo(const OGRGeometry& geometry, GeoPoint a, GeoPoint b)
{
    if (wkbFlatten(geometry.getGeometryType()) == wkbLineString)
        return hasSegment(*geometry.toLineString(), a, b);
    const auto* polygon = geometry.toPolygon();
    for (const auto* ring : *polygon) {
        if (hasSegment(*ring, a, b))
            return true;
    }
    return false;
}

} // namespace

// 访问结果中的对应记录，避免向量扩容使读取阶段的空间引用失效。
UnderwaterHazard& HazardReader::hazard(const Part& part)
{
    if (part.kind == HazardKind::Wreck)
        return chart_.wrecks.at(part.index);
    return chart_.obstructions.at(part.index);
}

// 点共用空间节点质量，线与面仅登记未掩蔽的边，面始终保留完整填充几何。
void HazardReader::append(const OGRFeature& feature, HazardKind kind)
{
    int n = 0, nk = 0, nm = 0, no = 0;
    const int* ids = feature.GetFieldAsIntegerList("NAME_RCID", &n);
    const int* kinds = feature.GetFieldAsIntegerList("NAME_RCNM", &nk);
    const int* masks = feature.GetFieldAsIntegerList("MASK", &nm);
    const int* orientations = feature.GetFieldAsIntegerList("ORNT", &no);
    if (!ids || !kinds || !masks || !orientations || n == 0 || n != nk || n != nm || n != no)
        throw std::runtime_error("水下障碍的空间引用缺失或长度不一致");
    const int primitive = feature.GetFieldAsInteger("PRIM");
    if (primitive == 1 && (n != 1 || (kinds[0] != 110 && kinds[0] != 120)))
        throw std::runtime_error("点状水下障碍未引用单个孤立节点或连接节点");
    if (primitive != 3 && std::all_of(masks, masks + n, [](int mask) { return mask == 1; }))
        return;
    const auto* geometry = feature.GetGeometryRef();
    if (!geometry || geometry->IsEmpty())
        throw std::runtime_error("水下障碍缺少几何");

    UnderwaterHazard record;
    record.kind = kind;
    record.objectIndex = appendFeatureInfo(feature, chart_);
    if (kind != HazardKind::Rock)
        record.category = feature.GetFieldAsInteger(kind == HazardKind::Wreck ? "CATWRK" : "CATOBS");
    record.waterLevel = feature.GetFieldAsInteger("WATLEV");
    record.exposition = feature.GetFieldAsInteger("EXPSOU");
    record.scaleMinimum = feature.GetFieldAsInteger("SCAMIN");
    record.depth = depthField(feature, "VALSOU");
    record.quality = attributeCodes(feature, "QUASOU");
    record.technique = attributeCodes(feature, "TECSOU");
    record.status = attributeCodes(feature, "STATUS");

    const auto first = parts_.size();
    eachPart(*geometry, [&](const OGRGeometry& source) {
        if (source.IsEmpty())
            throw std::runtime_error("水下障碍包含空的几何部件");
        const auto index = kind == HazardKind::Wreck ? chart_.wrecks.size() : chart_.obstructions.size();
        Part part{std::unique_ptr<OGRGeometry>(source.clone()), {}, index, kind};
        if (kind == HazardKind::Wreck)
            chart_.wrecks.emplace_back();
        else
            chart_.obstructions.emplace_back();
        auto& item = hazard(part);
        item = record;
        const auto type = wkbFlatten(source.getGeometryType());
        if (primitive == 1 && type == wkbPoint) {
            const auto& mark = *source.toPoint();
            item.position = checkedPoint(mark.getX(), mark.getY());
            const auto node = kinds[0] == 110 ? PointNode::Isolated : PointNode::Connected;
            pointNodes_[std::size_t(node)][ids[0]].push_back(parts_.size());
        } else if (primitive == 2 && type == wkbLineString && kind == HazardKind::Obstruction) {
            item.geometry = HazardGeometry::Line;
            item.position = lineAnchor(*part.geometry->toLineString());
            if (std::find(masks, masks + n, 1) != masks + n)
                part.anchorEdgeOrder = n;
        } else if (primitive == 3 && type == wkbPolygon && kind != HazardKind::Rock) {
            item.geometry = HazardGeometry::Area;
            appendPolygons(&source, item.areas);
            unwrapPolygon(*part.geometry->toPolygon(), item.areas.front().outer.front().lon);
            // 凹面或带洞面不能以质心作标志锚点，质心可能位于面外。
            std::unique_ptr<OGRGeometry> anchor(OGRGeometry::FromHandle(
                OGR_G_PointOnSurface(OGRGeometry::ToHandle(part.geometry.get()))));
            if (!anchor || anchor->IsEmpty())
                throw readError("无法定位水下障碍面内的符号锚点");
            const auto& p = *anchor->toPoint();
            item.position = checkedPoint(std::remainder(p.getX(), 360.0), p.getY());
        } else {
            throw std::runtime_error("水下障碍的空间引用与点线面几何不一致");
        }
        part.bounds = bounds(*part.geometry);
        if (item.geometry!=HazardGeometry::Point)
            item.sourceExtent=HazardExtent{part.bounds.minx,part.bounds.miny,part.bounds.maxx,part.bounds.maxy};
        parts_.push_back(std::move(part));
    });
    if (primitive != 1) {
        for (int i = 0; i < n; ++i) {
            if (masks[i] == 1)
                continue;
            if (kinds[i] != 130 || (orientations[i] != 1 && orientations[i] != 2))
                throw std::runtime_error("水下障碍的空间边类型或方向无效");
            edgeRefs[ids[i]].push_back({first, parts_.size(), orientations[i] == 2, i});
        }
    }
}

// 单元内三类障碍共用一次索引，将精确几何运算限制在附近的候选部件。
void HazardReader::index()
{
    if (parts_.empty())
        return;
    if (!OGRGeometryFactory::haveGEOS())
        throw std::runtime_error("水下障碍与水域的精确判定需要 GDAL 启用 GEOS");
    CPLRectObj extent{-540.0, -90.0, 540.0, 90.0};
    tree_.reset(CPLQuadTreeCreate(&extent, nullptr));
    for (auto& part : parts_)
        CPLQuadTreeInsertWithBounds(tree_.get(), &part, &part.bounds);
}

// 水域可能带内环，临近日期变更线时另查相邻世界；点落在共同边界时关联两侧。
void HazardReader::associate(const OGRFeature& feature)
{
    if (!tree_)
        return;
    const auto* source = feature.GetGeometryRef();
    if (!source || source->IsEmpty())
        return;
    const HazardWater water{feature.GetDefnRef()->GetName(), feature.GetFieldAsInteger("RCID"),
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
                throw readError("无法计算水下障碍附近的水域");
            for (int i = 0; i < count; ++i) {
                const auto& part = *static_cast<const Part*>(hits.get()[i]);
                if (!OGRPreparedGeometryIntersects(prepared, OGRGeometry::ToHandle(part.geometry.get())))
                    continue;
                auto& item = hazard(part);
                const bool underlying = item.geometry == HazardGeometry::Point || !area->Touches(part.geometry.get());
                // 多面水域的多个部件与同一障碍接触时只保留一条源记录。
                auto& waters = item.waters;
                if (waters.empty() || waters.back().objectClass != water.objectClass ||
                    waters.back().recordId != water.recordId)
                    waters.push_back(water);
                waters.back().underlying |= underlying;
            }
        }
    });
}

// 以空间记录组装可见边，从而保留掩蔽、逐边 QUAPOS 和要素中的方向。
void HazardReader::appendEdge(int id, const Ring& points, int quality, int firstNode, int lastNode)
{
    for (const auto& ref : edgeRefs.at(id)) {
        for (auto index = ref.first; index < ref.end; ++index) {
            auto& part = parts_[index];
            if (ref.end - ref.first > 1 && !belongsTo(*part.geometry, points[0], points[1]))
                continue;
            auto& target = hazard(part).edges.emplace_back(HazardEdge{points, quality, ref.reversed, id,
                ref.reversed ? lastNode : firstNode, ref.reversed ? firstNode : lastNode});
            if (ref.reversed)
                std::reverse(target.points.begin(), target.points.end());
            if (ref.order < part.anchorEdgeOrder) {
                // 整条线的中点可能落在掩蔽边，把符号移到源次序最靠前的可见边。
                OGRLineString visible;
                for (const auto& point : target.points)
                    visible.addPoint(point.lon, point.lat);
                hazard(part).position = lineAnchor(visible);
                part.anchorEdgeOrder = ref.order;
            }
        }
    }
}

// 多线可与多个掩蔽标志共存，必须等该部件的拓扑组装和点索引处理完毕再删。
void HazardReader::discardMaskedLines()
{
    auto& items = chart_.obstructions;
    const auto hidden = std::remove_if(items.begin(), items.end(), [](const Obstruction& item) {
        return item.geometry == HazardGeometry::Line && item.edges.empty();
    });
    items.erase(hidden, items.end());
}

// 同一节点记录的定位质量可同时属于岩礁、碍航物和沉船。
void HazardReader::setPointQuality(PointNode node, int id, int quality)
{
    auto& refs = pointNodes_[std::size_t(node)];
    const auto found = refs.find(id);
    if (found == refs.end())
        return;
    for (auto index : found->second)
        hazard(parts_[index]).positionQuality = quality;
    refs.erase(found);
}

} // namespace enc::s57
