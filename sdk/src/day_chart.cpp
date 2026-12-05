// 从一个已选单元读取日间陆地、水深区和岸线。GDAL 句柄只在读取期间驻留。
#include "enc/day_chart.h"
#include "s57_reader.h"

#include <cmath>
#include <unordered_map>
#include <utility>

namespace enc {
namespace {

using CancelCheck = std::function<bool()>;

// 取消与读取失败分开处理，调用方自行丢弃已经过期的请求。
struct Cancelled {};

// 每读取一条记录检查取消和 GDAL 错误。缺少对象图层表示该单元没有此类对象。
template<class Visitor>
void visitLayer(GDALDataset& dataset, const char* name, const CancelCheck& cancelled, Visitor visit)
{
    OGRLayer* layer = dataset.GetLayerByName(name);
    if (!layer)
        return;
    layer->ResetReading();
    for (;;) {
        if (cancelled && cancelled())
            throw Cancelled{};
        CPLErrorReset();
        OGRFeatureUniquePtr feature(layer->GetNextFeature());
        if (CPLGetLastErrorType() >= CE_Failure)
            throw s57::readError(std::string("读取图层失败 ") + name);
        if (!feature)
            return;
        visit(*feature);
    }
}

// 未记录的水深保留为空；实际零米具有独立的航海含义。
std::optional<double> depthField(const OGRFeature& feature, const char* name)
{
    const int index = feature.GetFieldIndex(name);
    if (index < 0 || !feature.IsFieldSetAndNotNull(index))
        return std::nullopt;
    const double value = feature.GetFieldAsDouble(index);
    if (!std::isfinite(value))
        throw std::runtime_error(std::string("水深字段无效 ") + name);
    return value;
}

// 首组日间规则处理面状陆地与水深区，其余合法几何交给相应的后续规则。
void readAreas(GDALDataset& dataset, const char* layer, DayObject object,
               DayChart& result, const CancelCheck& cancelled)
{
    visitLayer(dataset, layer, cancelled, [&](const OGRFeature& feature) {
        const auto* geometry = feature.GetGeometryRef();
        if (!geometry || geometry->IsEmpty())
            throw std::runtime_error(std::string("要素缺少几何 ") + layer);
        const auto type = wkbFlatten(geometry->getGeometryType());
        if (type != wkbPolygon && type != wkbMultiPolygon)
            return;
        DayFeature area;
        area.object = object;
        if (object == DayObject::DepthArea) {
            area.depthMin = depthField(feature, "DRVAL1");
            area.depthMax = depthField(feature, "DRVAL2");
        }
        s57::appendPolygons(geometry, area.areas);
        result.features.push_back(std::move(area));
    });
}

// 空间边记录的中间顶点不含两端连接节点，需要在组装时补入。
struct Edge {
    int firstNode = 0;
    int lastNode = 0;
    int quality = 0;
    Ring interior;
};

// 源要素保留可见空间边的引用与方向，待节点、边读取完毕后组装。
struct Shoreline {
    int category = 0;
    int radar = 0;
    // 一个可绘制的空间边引用，保留其在源岸线中的方向。
    struct Link {
        int id;
        bool reversed;
    };
    std::vector<Link> links;
};

// 读取 COALNE 引用的边和方向，掩蔽的边不进入绘制几何。
Shoreline readShoreline(const OGRFeature& feature, std::unordered_map<int, Edge>& edges)
{
    Shoreline shore;
    shore.category = feature.GetFieldAsInteger("CATCOA");
    shore.radar = feature.GetFieldAsInteger("CONRAD");
    int count = 0, kindCount = 0, maskCount = 0, orientationCount = 0;
    const int* ids = feature.GetFieldAsIntegerList("NAME_RCID", &count);
    const int* kinds = feature.GetFieldAsIntegerList("NAME_RCNM", &kindCount);
    const int* orientations = feature.GetFieldAsIntegerList("ORNT", &orientationCount);
    const int* masks = feature.GetFieldAsIntegerList("MASK", &maskCount);
    if (!ids || !kinds || !orientations || !masks || count == 0 ||
        kindCount != count || maskCount != count || orientationCount != count)
        throw std::runtime_error("COALNE 的空间边引用缺失或长度不一致");
    for (int i = 0; i < count; ++i) {
        if (masks[i] == 1)
            continue;
        if (kinds[i] != 130 || (orientations[i] != 1 && orientations[i] != 2))
            throw std::runtime_error("COALNE 空间边类型或方向无效");
        shore.links.push_back({ids[i], orientations[i] == 2});
        edges.try_emplace(ids[i]);
    }
    return shore;
}

// 仅缓存岸线实际引用的空间边和节点。数据集的拓扑属性 QUAPOS 逐边读取。
void readCoastTopology(GDALDataset& dataset, std::unordered_map<int, Edge>& edges,
                       std::unordered_map<int, std::optional<GeoPoint>>& nodes,
                       const CancelCheck& cancelled)
{
    visitLayer(dataset, "Edge", cancelled, [&](const OGRFeature& feature) {
        auto it = edges.find(feature.GetFieldAsInteger("RCID"));
        if (it == edges.end())
            return;
        Edge& edge = it->second;
        edge.firstNode = feature.GetFieldAsInteger("NAME_RCID_0");
        edge.lastNode = feature.GetFieldAsInteger("NAME_RCID_1");
        edge.quality = feature.GetFieldAsInteger("QUAPOS");
        nodes.try_emplace(edge.firstNode);
        nodes.try_emplace(edge.lastNode);
        const auto* geometry = feature.GetGeometryRef();
        if (!geometry || geometry->IsEmpty())
            return; // 两节点间的直线可以没有中间顶点。
        if (wkbFlatten(geometry->getGeometryType()) != wkbLineString)
            throw std::runtime_error("岸线空间边不是线几何");
        const auto* line = geometry->toLineString();
        edge.interior.reserve(line->getNumPoints());
        for (int i = 0; i < line->getNumPoints(); ++i)
            edge.interior.push_back(s57::checkedPoint(line->getX(i), line->getY(i)));
    });
    visitLayer(dataset, "ConnectedNode", cancelled, [&](const OGRFeature& feature) {
        auto it = nodes.find(feature.GetFieldAsInteger("RCID"));
        if (it == nodes.end())
            return;
        const auto* geometry = feature.GetGeometryRef();
        if (!geometry || geometry->IsEmpty() || wkbFlatten(geometry->getGeometryType()) != wkbPoint)
            throw std::runtime_error("岸线连接节点缺少坐标");
        const auto* point = geometry->toPoint();
        it->second = s57::checkedPoint(point->getX(), point->getY());
    });
}

// 依照要素的边方向恢复坐标。同质量且共端点的相邻边连接成一条连续岸线。
void appendShoreline(const Shoreline& shore, const std::unordered_map<int, Edge>& edges,
                     const std::unordered_map<int, std::optional<GeoPoint>>& nodes,
                     DayChart& result)
{
    DayFeature* part = nullptr;
    int previousNode = 0;
    for (const auto& link : shore.links) {
        const auto& edge = edges.at(link.id);
        const int start = link.reversed ? edge.lastNode : edge.firstNode;
        const int end = link.reversed ? edge.firstNode : edge.lastNode;
        if (start == 0 || end == 0 || !nodes.at(start) || !nodes.at(end))
            throw std::runtime_error("岸线引用的空间边或连接节点不存在");
        if (!part || part->positionQuality != edge.quality) {
            part = &result.features.emplace_back();
            part->object = DayObject::Coastline;
            part->coastCategory = shore.category;
            part->radarConspicuous = shore.radar;
            part->positionQuality = edge.quality;
        }
        if (part->lines.empty() || previousNode != start)
            part->lines.push_back({*nodes.at(start)});
        Ring& line = part->lines.back();
        if (link.reversed)
            line.insert(line.end(), edge.interior.rbegin(), edge.interior.rend());
        else
            line.insert(line.end(), edge.interior.begin(), edge.interior.end());
        line.push_back(*nodes.at(end));
        previousNode = end;
    }
}

// 从要素引用按需恢复空间边，保留同一条岸线上不同质量的分段。
void readCoastlines(GDALDataset& dataset, DayChart& result, const CancelCheck& cancelled)
{
    std::unordered_map<int, Edge> edges;
    std::vector<Shoreline> shores;
    visitLayer(dataset, "COALNE", cancelled, [&](const OGRFeature& feature) {
        shores.push_back(readShoreline(feature, edges));
    });
    if (edges.empty())
        return;
    std::unordered_map<int, std::optional<GeoPoint>> nodes;
    readCoastTopology(dataset, edges, nodes, cancelled);
    for (const auto& shore : shores) {
        if (cancelled && cancelled())
            throw Cancelled{};
        appendShoreline(shore, edges, nodes, result);
    }
}

// 仅当全部目标图层读取完成时才发布单元，避免半幅图和过期请求上屏。
DayChart readChart(const std::filesystem::path& file, const Cell* indexed, const CancelCheck& cancelled)
{
    if (cancelled && cancelled())
        return {};
    try {
        auto opened = s57::openCell(s57::findCellFiles(file), true);
        const auto& cell = opened.cell;
        if (indexed && (cell.sourceFingerprints != indexed->sourceFingerprints ||
                        cell.edition != indexed->edition || cell.update != indexed->update))
            throw std::runtime_error("单元来源已发生变化，请重新加载目录");
        auto& dataset = opened.dataset;
        if (!dataset->GetLayerByName("M_COVR"))
            throw std::runtime_error("缺少海图覆盖图层，请检查单元和 S-57 对象字典");
        DayChart result;
        readAreas(*dataset, "DEPARE", DayObject::DepthArea, result, cancelled);
        readAreas(*dataset, "LNDARE", DayObject::LandArea, result, cancelled);
        readCoastlines(*dataset, result, cancelled);
        return result;
    } catch (const Cancelled&) {
        return {};
    } catch (const std::runtime_error& failure) {
        return {{}, file.u8string() + "：" + failure.what()};
    }
}

} // namespace

// 直接读取调用时目录中的完整单元版本。
DayChart readDayChart(const std::filesystem::path& file, const CancelCheck& cancelled)
{
    return readChart(file, nullptr, cancelled);
}

// 与目录索引比对基础文件和每一个实际应用的更新，避免新图叠在旧覆盖上。
DayChart readDayChart(const Cell& cell, const CancelCheck& cancelled)
{
    return readChart(cell.sourcePath, &cell, cancelled);
}

} // namespace enc
