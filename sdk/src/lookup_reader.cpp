// 保存 S-57 点线面以供桌面显示库按原始对象属性选择规则。
#include "lookup_reader.h"
#include "feature_reader.h"
#include <algorithm>
#include <cmath>

namespace enc::s57 {
namespace {
// 线标位在地理路径的中点处，日期线两侧采用连续经度。
GeoPoint midpoint(const Ring& points)
{
    OGRLineString path;
    double x = points.front().lon;
    for (const auto& p : points) {
        x += std::remainder(p.lon - x, 360.);
        path.addPoint(x, p.lat);
    }
    OGRPoint mid;
    path.Value(path.get_Length() * .5, &mid);
    return {std::remainder(mid.getX(), 360.), mid.getY()};
}

// 使用面内点定位中心符号，保留孔洞并将跨日期线的坐标展开到同一侧。
GeoPoint areaAnchor(const Polygon& polygon)
{
    OGRPolygon area;
    const auto append = [&](const Ring& coords) {
        OGRLinearRing ring;
        double x = polygon.outer.front().lon;
        for (auto p : coords) {
            x += std::remainder(p.lon - x, 360.);
            ring.addPoint(x, p.lat);
        }
        ring.closeRings();
        area.addRing(&ring);
    };
    append(polygon.outer);
    for (const auto& hole : polygon.holes)
        append(hole);
    std::unique_ptr<OGRGeometry> anchor(OGRGeometry::FromHandle(OGR_G_PointOnSurface(OGRGeometry::ToHandle(&area))));
    if (!anchor || anchor->IsEmpty())
        return polygon.outer.front();
    const auto& p = *anchor->toPoint();
    return {std::remainder(p.getX(), 360.), p.getY()};
}

// 将 GDAL 的单线或多线展开为独立连续笔划。
void collectLines(const OGRGeometry& geometry, std::vector<Ring>& parts)
{
    if (wkbFlatten(geometry.getGeometryType()) == wkbMultiLineString) {
        for (const auto* line : *geometry.toMultiLineString())
            collectLines(*line, parts);
    } else if (wkbFlatten(geometry.getGeometryType()) == wkbLineString) {
        const auto& line = *geometry.toLineString();
        if (line.getNumPoints() < 2)
            return;
        auto& part = parts.emplace_back();
        for (int i = 0; i < line.getNumPoints(); ++i)
            part.push_back(checkedPoint(line.getX(i), line.getY(i)));
    }
}
}

void LookupReader::append(const OGRFeature& feature, int objectIndex)
{
    const auto* source = feature.GetGeometryRef();
    if (!source || source->IsEmpty())
        return;
    const int primitive = feature.GetFieldAsInteger("PRIM");
    if (primitive < 1 || primitive > 3)
        return;
    int n = 0, nm = 0, nk = 0, no = 0;
    const int* ids = feature.GetFieldAsIntegerList("NAME_RCID", &n);
    const int* kinds = feature.GetFieldAsIntegerList("NAME_RCNM", &nk);
    const int* masks = feature.GetFieldAsIntegerList("MASK", &nm);
    const int* directions = feature.GetFieldAsIntegerList("ORNT", &no);
    if (!ids || !kinds || !masks || !directions || n != nm || n != nk || n != no)
        throw std::runtime_error("查找表对象缺少空间引用");
    const bool masked = std::find(masks, masks + n, 1) != masks+n;
    if (primitive != 3 && masked && std::all_of(masks, masks+n, [](int m){ return m == 1; }))
        return;
    ChartGeometry item;
    item.primitive = primitive;
    item.scaleMinimum = feature.GetFieldIndex("SCAMIN") >= 0 ? feature.GetFieldAsInteger("SCAMIN") : 0;
    if (primitive == 1) {
        if (wkbFlatten(source->getGeometryType()) != wkbPoint || n != 1) return;
        const auto& p = *source->toPoint();
        item.anchor = checkedPoint(p.getX(), p.getY());
        (kinds[0] == 120 ? connected_ : isolated_)[ids[0]].push_back(chart_.lookupFeatures.size());
    } else if (primitive == 2) {
        collectLines(*source, item.lines);
        if (item.lines.empty()) return;
        item.anchor = midpoint(item.lines.front());
    } else {
        appendPolygons(source, item.areas);
        if (item.areas.empty()) return;
        item.anchor = areaAnchor(item.areas.front());
    }
    item.objectIndex = objectIndex >= 0 ? objectIndex : appendFeatureInfo(feature, chart_);
    const auto& objectClass = chart_.objects[item.objectIndex].objectClass;
    item.separateBoundary = primitive != 1 && (masked || objectClass == "SLCONS" || objectClass == "LNDARE");
    // GDAL 的面环可能逆序或更换起点。保留 FSPT 拓扑以便选定 LC 时恢复原始方向和相位。
    if (primitive != 1) {
        for (int i = 0; i < n; ++i) {
            if (masks[i] == 1 || kinds[i] != 130) continue;
            const auto slot = item.visibleEdges.size();
            edges[ids[i]].push_back({chart_.lookupFeatures.size(), slot, directions[i] == 2,
                                     masked && primitive == 2 && slot == 0});
            item.visibleEdges.emplace_back();
            item.visibleEdgeQualities.push_back(0);
            item.visibleEdgeReversed.push_back(directions[i] == 2);
            item.visibleEdgeIds.push_back(ids[i]);
        }
    }
    chart_.lookupFeatures.push_back(std::move(item));
}

void LookupReader::attachEdge(int id, const Ring& line, int quality)
{
    const auto it = edges.find(id);
    if (it == edges.end()) return;
    for (const auto ref : it->second) {
        auto& item = chart_.lookupFeatures[ref.index];
        if (ref.anchorHere) item.anchor = midpoint(line);
        auto& edge = item.visibleEdges[ref.slot];
        edge = line;
        if (ref.reversed) std::reverse(edge.begin(), edge.end());
        item.visibleEdgeQualities[ref.slot] = quality;
    }
}

bool LookupReader::needsNodes(int kind) const
{
    return !(kind == 120 ? connected_ : isolated_).empty();
}

void LookupReader::attachNode(int kind, int id, int quality)
{
    auto& nodes = kind == 120 ? connected_ : isolated_;
    const auto it = nodes.find(id);
    if (it == nodes.end()) return;
    for (auto index : it->second)
        chart_.lookupFeatures[index].positionQuality = quality;
    nodes.erase(it);
}
}
