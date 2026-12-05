// 从空间记录的共用标识重建安全等深线，保持各边的 QUAPOS 和掩蔽信息。
#include "seabed_edges.h"
#include "day_fields.h"
#include <algorithm>
#include <limits>
#include <unordered_map>

namespace enc::s57 {
namespace {
// 每条记录都检查取消；缺少整个对象类是有效海图中的正常情况。
template<class Visitor>
bool visit(GDALDataset& dataset, const char* name, const std::function<bool()>& cancelled, Visitor visitor)
{
    auto* layer = dataset.GetLayerByName(name);
    if (!layer) return true;
    layer->ResetReading();
    for (;;) {
        if (cancelled && cancelled()) return false;
        CPLErrorReset();
        OGRFeatureUniquePtr feature(layer->GetNextFeature());
        if (CPLGetLastErrorType() >= CE_Failure) throw readError(std::string("读取空间拓扑失败 ") + name);
        if (!feature) return true;
        visitor(*feature);
    }
}

// 每个参与绘制的边必须在该要素的 FSPT 记录中可见。
template<class Visitor>
void visibleEdges(const OGRFeature& feature, Visitor visitor)
{
    int count = 0, types = 0, masks = 0;
    const int* ids = feature.GetFieldAsIntegerList("NAME_RCID", &count);
    const int* kinds = feature.GetFieldAsIntegerList("NAME_RCNM", &types);
    const int* masking = feature.GetFieldAsIntegerList("MASK", &masks);
    if (types != count || masks != count) throw std::runtime_error("水深面空间边引用长度不一致");
    for (int i = 0; i < count; ++i)
        if (kinds[i] == 130 && masking[i] != 1) visitor(ids[i]);
}

// 装配期间将边的地理顶点与首尾连接节点分别保存。
struct Shared {
    SeabedEdge edge;
    int first = 0, last = 0;
    bool land = false, inlandWater = false, structure = false;
    Shared() {
        edge.shallowLimit = std::numeric_limits<double>::infinity();
        edge.deepLimit = -std::numeric_limits<double>::infinity();
    }
};
}

std::vector<SeabedEdge> readSeabedEdges(GDALDataset& dataset, const std::vector<FeatureInfo>& objects,
                                        const std::function<bool()>& cancelled)
{
    std::unordered_map<int, int> waterObjects;
    for (int i = 0; i < static_cast<int>(objects.size()); ++i) {
        if (objects[i].objectClass == "DEPARE" || objects[i].objectClass == "DRGARE")
            waterObjects.emplace(objects[i].recordId, i);
    }
    if (waterObjects.empty()) return {};
    std::unordered_map<int, Shared> shared;
    for (const char* layer : {"DEPARE", "DRGARE"}) {
        if (!visit(dataset, layer, cancelled, [&](const OGRFeature& feature) {
            if (feature.GetFieldAsInteger("PRIM") != 3) return;
            const auto object = waterObjects.find(feature.GetFieldAsInteger("RCID"));
            if (object == waterObjects.end()) return;
            const double limit = depthField(feature, "DRVAL1").value_or(-1.);
            visibleEdges(feature, [&](int id) {
                auto& edge = shared[id].edge;
                edge.shallowLimit = std::min(edge.shallowLimit, limit);
                if (limit > edge.deepLimit) {
                    edge.deepLimit = limit;
                    edge.objectIndex = object->second;
                }
            });
        })) return {};
    }
    if (shared.empty()) return {};

    // 水深面向不可航的内陆水域敞开时，补足水侧分界；闸、坝等已有实体边界应排除。
    for (std::string_view layer : {"LNDARE", "UNSARE", "RIVERS", "LAKARE", "CANALS", "LOKBSN",
                                   "DOCARE", "GATCON", "DAMCON", "SLCONS", "CAUSWY", "DEPCNT"}) {
        if (!visit(dataset, layer.data(), cancelled, [&](const OGRFeature& feature) {
            const int prim = feature.GetFieldAsInteger("PRIM");
            if (prim != 2 && prim != 3) return;
            const bool underlying = prim == 3 && (layer == "LNDARE" || layer == "UNSARE");
            const bool inland = prim == 3 && (layer == "RIVERS" || layer == "LAKARE" || layer == "CANALS" ||
                                               layer == "LOKBSN" || layer == "DOCARE");
            const bool solid = prim == 2 && (layer == "LNDARE" || layer == "GATCON" || layer == "DAMCON");
            bool construction = false;
            if (prim == 2 && (layer == "SLCONS" || layer == "CAUSWY")) {
                const int waterLevel = feature.GetFieldAsInteger("WATLEV");
                construction = waterLevel == 0 || waterLevel == 1 || waterLevel == 2 || waterLevel == 6;
            }
            const auto contour = layer == "DEPCNT" ? depthField(feature, "VALDCO") : std::nullopt;
            visibleEdges(feature, [&](int id) {
                const auto it = shared.find(id);
                if (it == shared.end()) return;
                auto& entry = it->second;
                entry.land |= underlying;
                entry.inlandWater |= inland;
                entry.structure |= solid || construction;
                if (contour) entry.edge.contourDepth = contour;
            });
        })) return {};
    }
    for (auto it = shared.begin(); it != shared.end();) {
        auto& entry = it->second;
        if (entry.land && entry.inlandWater && !entry.structure)
            entry.edge.shallowLimit = -std::numeric_limits<double>::infinity();
        if (entry.edge.shallowLimit >= entry.edge.deepLimit) it = shared.erase(it);
        else ++it;
    }
    if (shared.empty()) return {};
    std::unordered_map<int, std::optional<GeoPoint>> nodes;
    if (!visit(dataset, "Edge", cancelled, [&](const OGRFeature& feature) {
        const int id = feature.GetFieldAsInteger("RCID");
        auto it = shared.find(id);
        if (it == shared.end()) return;
        auto& entry = it->second;
        entry.edge.edgeId = id;
        entry.first = feature.GetFieldAsInteger("NAME_RCID_0");
        entry.last = feature.GetFieldAsInteger("NAME_RCID_1");
        nodes.try_emplace(entry.first);
        nodes.try_emplace(entry.last);
        entry.edge.positionQuality = feature.GetFieldAsInteger("QUAPOS");
        const auto* geometry = feature.GetGeometryRef();
        entry.edge.points.emplace_back(); // 首点预留位置，末尾统一补入连接节点。
        if (!geometry || geometry->IsEmpty()) return;
        if (wkbFlatten(geometry->getGeometryType()) != wkbLineString)
            throw std::runtime_error("水深面空间边不是线");
        const auto* line = geometry->toLineString();
        for (int i = 0; i < line->getNumPoints(); ++i)
            entry.edge.points.push_back(checkedPoint(line->getX(i), line->getY(i)));
    })) return {};
    if (!visit(dataset, "ConnectedNode", cancelled, [&](const OGRFeature& feature) {
        auto it = nodes.find(feature.GetFieldAsInteger("RCID"));
        if (it == nodes.end()) return;
        const auto* point = feature.GetGeometryRef();
        if (!point || point->IsEmpty() || wkbFlatten(point->getGeometryType()) != wkbPoint)
            throw std::runtime_error("水深面空间边连接节点缺少点几何");
        it->second = checkedPoint(point->toPoint()->getX(), point->toPoint()->getY());
    })) return {};
    std::vector<SeabedEdge> edges;
    edges.reserve(shared.size());
    for (auto& [id, entry] : shared) {
        if (cancelled && cancelled()) return {};
        if (!entry.first || !entry.last || !nodes.at(entry.first) || !nodes.at(entry.last))
            throw std::runtime_error("水深面空间边或连接节点缺失");
        entry.edge.points.front() = *nodes.at(entry.first);
        entry.edge.points.push_back(*nodes.at(entry.last));
        edges.push_back(std::move(entry.edge));
    }
    std::sort(edges.begin(), edges.end(), [](const auto& a, const auto& b) { return a.edgeId < b.edgeId; });
    return edges;
}
}
