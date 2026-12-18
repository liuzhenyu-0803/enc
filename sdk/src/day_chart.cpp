// 从一个已选单元读取日间海图要素。GDAL 句柄只在读取期间驻留。
#include "enc/day_chart.h"
#include "day_fields.h"
#include "feature_reader.h"
#include "s57_reader.h"
#include "hazard_reader.h"
#include "lookup_reader.h"
#include "seabed_edges.h"
#include <set>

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

// 读取面状陆地和水深区，保留原始边界及内环。
void appendArea(const OGRFeature& feature, DayObject object, DayChart& result)
{
    const auto* geometry = feature.GetGeometryRef();
    if (!geometry || geometry->IsEmpty())
        throw std::runtime_error("面要素缺少几何");
    const auto type = wkbFlatten(geometry->getGeometryType());
    if (type != wkbPolygon && type != wkbMultiPolygon)
        return;
    DayFeature area;
    area.object = object;
    if (object == DayObject::DepthArea) {
        area.depthMin = s57::depthField(feature, "DRVAL1");
        area.depthMax = s57::depthField(feature, "DRVAL2");
    }
    s57::appendPolygons(geometry, area.areas);
    area.objectIndex = s57::appendFeatureInfo(feature, result);
    result.features.push_back(std::move(area));
}

// 空间边记录的中间顶点不含两端连接节点，需要在组装时补入。
struct Edge {
    int firstNode = 0;
    int lastNode = 0;
    int quality = 0;
    Ring interior;
};

// 源要素保留可见空间边的引用与方向，待节点、边读取完毕后组装。
struct LinkedLine {
    DayObject object;
    int objectIndex = -1;
    std::optional<double> contourDepth, depthMin, depthMax;
    int scaleMinimum = 0;
    int category = 0;
    int radar = 0;
    bool depthAreaLine=false;
    int objectQuality = 0; // SENC 不把岸线的空间边质量追加为要素属性。
    // 一个可绘制的空间边引用，保留其在源要素中的方向。
    struct Link {
        int id;
        bool reversed;
    };
    std::vector<Link> links;
};

// 提取线要素的属性和边引用，岸线与等深线共享同一次空间记录遍历。
LinkedLine readLinkedLine(const OGRFeature& feature, DayObject object,
                          std::unordered_map<int, Edge>& edges, DayChart& result)
{
    LinkedLine line{};
    line.object = object;
    line.depthAreaLine=std::string_view(feature.GetDefnRef()->GetName())=="DEPARE";
    const int qualityIndex = feature.GetFieldIndex("QUAPOS");
    if (qualityIndex >= 0 && feature.IsFieldSetAndNotNull(qualityIndex))
        line.objectQuality = feature.GetFieldAsInteger(qualityIndex);
    if (object == DayObject::Coastline) {
        line.category = feature.GetFieldAsInteger("CATCOA");
        line.radar = feature.GetFieldAsInteger("CONRAD");
    } else {
        line.contourDepth = s57::depthField(feature, "VALDCO");
        line.depthMin = s57::depthField(feature, "DRVAL1");
        line.depthMax = s57::depthField(feature, "DRVAL2");
        line.scaleMinimum = feature.GetFieldAsInteger("SCAMIN");
    }
    int count = 0, kindCount = 0, orientationCount = 0;
    const int* ids = feature.GetFieldAsIntegerList("NAME_RCID", &count);
    const int* kinds = feature.GetFieldAsIntegerList("NAME_RCNM", &kindCount);
    const int* orientations = feature.GetFieldAsIntegerList("ORNT", &orientationCount);
    if (!ids || !kinds || !orientations || count == 0 ||
        kindCount != count || orientationCount != count)
        throw std::runtime_error("线要素的空间边引用缺失或长度不一致");
    for (int i = 0; i < count; ++i) {
        if (kinds[i] != 130 || (orientations[i] != 1 && orientations[i] != 2))
            throw std::runtime_error("线要素的空间边类型或方向无效");
        line.links.push_back({ids[i], orientations[i] == 2});
        edges.try_emplace(ids[i]);
    }
    if (!line.links.empty())
        line.objectIndex = s57::appendFeatureInfo(feature, result);
    return line;
}

// 仅缓存实际引用的空间边和节点。数据集的拓扑属性 QUAPOS 逐边读取。
void readEdgeTopology(GDALDataset& dataset, std::unordered_map<int, Edge>& edges,
                      std::unordered_map<int, std::optional<GeoPoint>>& nodes, const CancelCheck& cancelled)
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
            throw std::runtime_error("空间边不是线几何");
        const auto* line = geometry->toLineString();
        edge.interior.reserve(line->getNumPoints());
        for (int i = 0; i < line->getNumPoints(); ++i)
            edge.interior.push_back(s57::checkedPoint(line->getX(i), line->getY(i)));
    });
}

// 连接节点既可作为空间边端点，也可被独立的点状碍航物引用；只遍历该图层一次。
void readConnectedNodes(GDALDataset& dataset, std::unordered_map<int, std::optional<GeoPoint>>& nodes,
                        s57::HazardReader& hazards, s57::LookupReader& lookup, const CancelCheck& cancelled)
{
    visitLayer(dataset, "ConnectedNode", cancelled, [&](const OGRFeature& feature) {
        const int id = feature.GetFieldAsInteger("RCID");
        hazards.setPointQuality(s57::PointNode::Connected, id, feature.GetFieldAsInteger("QUAPOS"));
        lookup.attachNode(120, id, feature.GetFieldAsInteger("QUAPOS"));
        auto it = nodes.find(id);
        if (it == nodes.end())
            return;
        const auto* geometry = feature.GetGeometryRef();
        if (!geometry || geometry->IsEmpty() || wkbFlatten(geometry->getGeometryType()) != wkbPoint)
            throw std::runtime_error("连接节点缺少坐标");
        const auto* point = geometry->toPoint();
        it->second = s57::checkedPoint(point->getX(), point->getY());
    });
    if (hazards.hasPendingPoints(s57::PointNode::Connected))
        throw std::runtime_error("水下障碍引用的连接节点不存在");
}

// 依照要素的边方向恢复坐标。同质量且共端点的相邻边连接成一条线。
void appendLinkedLine(const LinkedLine& source, const std::unordered_map<int, Edge>& edges,
                     const std::unordered_map<int, std::optional<GeoPoint>>& nodes,
                     DayChart& result)
{
    DayFeature* part = nullptr;
    int previousNode = 0;
    for (const auto& link : source.links) {
        const auto& edge = edges.at(link.id);
        const int start = link.reversed ? edge.lastNode : edge.firstNode;
        const int end = link.reversed ? edge.firstNode : edge.lastNode;
        if (start == 0 || end == 0 || !nodes.at(start) || !nodes.at(end))
            throw std::runtime_error("线要素引用的空间边或连接节点不存在");
        const int quality=source.objectQuality;
        if (!part || part->positionQuality != quality) {
            part = &result.features.emplace_back();
            part->object = source.object;
            part->objectIndex = source.objectIndex;
            part->coastCategory = source.category;
            part->radarConspicuous = source.radar;
            part->contourDepth = source.contourDepth;
            part->depthAreaLine = source.depthAreaLine;
            part->depthMin = source.depthMin;
            part->depthMax = source.depthMax;
            part->scaleMinimum = source.scaleMinimum;
            part->positionQuality = quality;
        }
        if (part->lines.empty() || previousNode != start) {
            part->lines.push_back({*nodes.at(start)});
            part->lineEdges.emplace_back();
        }
        Ring& line = part->lines.back();
        if (link.reversed)
            line.insert(line.end(), edge.interior.rbegin(), edge.interior.rend());
        else
            line.insert(line.end(), edge.interior.begin(), edge.interior.end());
        line.push_back(*nodes.at(end));
        part->lineEdges.back().push_back({line.size()-1,link.reversed,link.id,start,end});
        previousNode = end;
    }
}

// 每个要素图层只遍历一次。DEPARE 可按面或线编码，线状记录参与等深线绘制。
void readAreasAndLines(GDALDataset& dataset, DayChart& result, s57::HazardReader& hazards,
                       s57::LookupReader& lookup, const CancelCheck& cancelled)
{
    std::unordered_map<int, Edge> edges;
    std::vector<LinkedLine> lines;
    std::vector<OGRFeatureUniquePtr> waters;
    const auto queueWater=[&](const OGRFeature& feature) {
        if (!hazards.nearby(feature)) return;
        int count=0;
        const auto ids=feature.GetFieldAsIntegerList("NAME_RCID",&count);
        for (int i=0;i<count;++i) edges.try_emplace(ids[i]); // 面填充包括 MASK=1 的边。
        waters.emplace_back(feature.Clone());
    };
    for (const auto& entry : hazards.edgeRefs)
        edges.try_emplace(entry.first);
    visitLayer(dataset, "DEPARE", cancelled, [&](const OGRFeature& feature) {
        if (feature.GetFieldAsInteger("PRIM") == 3)
            queueWater(feature);
        if (feature.GetFieldAsInteger("PRIM") == 2)
            lines.push_back(readLinkedLine(feature, DayObject::DepthContour, edges, result));
        else
            appendArea(feature, DayObject::DepthArea, result);
    });
    for (const char* layer : {"DRGARE", "UNSARE"}) {
        visitLayer(dataset, layer, cancelled, [&](const OGRFeature& feature) {
            if (feature.GetFieldAsInteger("PRIM") == 3)
                queueWater(feature);
            lookup.append(feature);
        });
    }
    visitLayer(dataset, "LNDARE", cancelled, [&](const OGRFeature& feature) {
        if (feature.GetFieldAsInteger("PRIM") != 3) {
            lookup.append(feature);
            return;
        }
        const auto count = result.features.size();
        appendArea(feature, DayObject::LandArea, result);
        if (result.features.size() == count) return;
        const int index = result.features.back().objectIndex;
        if (!result.objects[index].name.empty())
            lookup.append(feature, index);
    });
    visitLayer(dataset, "COALNE", cancelled, [&](const OGRFeature& feature) {
        lines.push_back(readLinkedLine(feature, DayObject::Coastline, edges, result));
    });
    visitLayer(dataset, "DEPCNT", cancelled, [&](const OGRFeature& feature) {
        lines.push_back(readLinkedLine(feature, DayObject::DepthContour, edges, result));
    });
    std::unordered_map<int, std::optional<GeoPoint>> nodes;
    for (const auto& entry : lookup.edges)
        edges.try_emplace(entry.first);
    for (const auto& use:result.sencEdgeUses) edges.try_emplace(use.edge);
    if (!edges.empty())
        readEdgeTopology(dataset, edges, nodes, cancelled);
    std::set<int> coverageEdges;
    auto& uses=result.sencEdgeUses;
    for (const auto& use:uses) {
        const auto& name=result.objects[use.object].objectClass;
        if (name=="M_COVR" || name=="M_CSCL") coverageEdges.insert(use.edge);
    }
    std::map<int,unsigned> edgeRefs;
    std::map<std::pair<int,int>,unsigned> directRefs;
    for (auto& use:uses) {
        const auto pos=edges.find(use.edge);
        ++edgeRefs[use.edge];
        if (pos!=edges.end()) {
            const auto& e=pos->second;
            use.startNode=use.reversed ? e.lastNode : e.firstNode;
            use.endNode=use.reversed ? e.firstNode : e.lastNode;
            use.direct=e.interior.empty();
            if (use.direct) ++directRefs[{use.startNode,use.endNode}];
        }
        use.closed=pos!=edges.end() && pos->second.firstNode && pos->second.firstNode==pos->second.lastNode &&
                   pos->second.interior.size()>=2;
        use.coverageBoundary=coverageEdges.count(use.edge)!=0;
    }
    uses.erase(std::remove_if(uses.begin(),uses.end(),[&](const SencEdgeUse& use) {
        return !use.closed && !use.coverageBoundary && edgeRefs[use.edge]<2 &&
               !(use.direct && directRefs[{use.startNode,use.endNode}]>1);
    }),uses.end());
    uses.shrink_to_fit();
    if (!nodes.empty() || hazards.hasPendingPoints(s57::PointNode::Connected) || lookup.needsNodes(120))
        readConnectedNodes(dataset, nodes, hazards, lookup, cancelled);
    const auto edgePoints=[&](int id,bool requireBothNodes) {
        const auto& edge=edges.at(id);
        const auto start=nodes.find(edge.firstNode),end=nodes.find(edge.lastNode);
        const bool hasStart=edge.firstNode && start!=nodes.end() && start->second;
        const bool hasEnd=edge.lastNode && end!=nodes.end() && end->second;
        if (requireBothNodes && !(hasStart && hasEnd))
            throw std::runtime_error("水域或水下障碍引用的空间边或连接节点不存在");
        // S57Reader::AssembleAreaGeometry 仅追加成功读取的端点；仍可用其余边构面。
        Ring points;
        if (hasStart) points.push_back(*start->second);
        points.insert(points.end(),edge.interior.begin(),edge.interior.end());
        if (hasEnd) points.push_back(*end->second);
        return points;
    };
    for (const auto& water:waters) {
        if (cancelled && cancelled()) throw Cancelled{};
        hazards.associate(*water,[&](int id) { return edgePoints(id,false); });
    }
    for (const auto& entry : edges) {
        if (!hazards.edgeRefs.count(entry.first) && !lookup.edges.count(entry.first)) continue;
        if (cancelled && cancelled()) throw Cancelled{};
        const auto& edge=entry.second;
        const auto points=edgePoints(entry.first,true);
        if (hazards.edgeRefs.count(entry.first))
            hazards.appendEdge(entry.first, points, edge.quality, edge.firstNode, edge.lastNode);
        lookup.attachEdge(entry.first, points, edge.quality);
    }
    hazards.finishEdges();
    for (const auto& line : lines) {
        if (cancelled && cancelled())
            throw Cancelled{};
        appendLinkedLine(line, edges, nodes, result);
    }
}

// 直接从孤立节点读取 SG3D，逐点保留坐标与深度，不将二维几何当作零米。
void appendSoundingPoint(const OGRPoint& point, SoundingGroup& group)
{
    if (point.IsEmpty() || !point.Is3D() || !std::isfinite(point.getZ()))
        throw std::runtime_error("SOUNDG 空间节点缺少有效的三维测深值");
    group.points.push_back({s57::checkedPoint(point.getX(), point.getY()), point.getZ()});
}

// 点质量附在空间记录上；测量方法、状态、最小显示比例尺附在 SOUNDG 要素上。
void readSoundings(GDALDataset& dataset, DayChart& result, s57::HazardReader& hazards,
                   s57::LookupReader& lookup, const CancelCheck& cancelled)
{
    std::unordered_map<int, std::vector<std::size_t>> groupsByNode;
    visitLayer(dataset, "SOUNDG", cancelled, [&](const OGRFeature& feature) {
        int count = 0, kindCount = 0;
        const int* ids = feature.GetFieldAsIntegerList("NAME_RCID", &count);
        const int* kinds = feature.GetFieldAsIntegerList("NAME_RCNM", &kindCount);
        if (!ids || !kinds || count == 0 || kindCount != count)
            throw std::runtime_error("SOUNDG 的空间节点引用缺失或长度不一致");
        int objectIndex = -1;
        for (int i = 0; i < count; ++i) {
            if (kinds[i] != 110)
                throw std::runtime_error("SOUNDG 没有引用孤立节点");
            if (objectIndex < 0)
                objectIndex = s57::appendFeatureInfo(feature, result);
            groupsByNode[ids[i]].push_back(result.soundings.size());
            auto& group = result.soundings.emplace_back();
            group.objectIndex = objectIndex;
            group.quality = s57::attributeCodes(feature, "QUASOU");
            group.technique = s57::attributeCodes(feature, "TECSOU");
            group.status = s57::attributeCodes(feature, "STATUS");
            group.scaleMinimum = feature.GetFieldAsInteger("SCAMIN");
        }
    });
    if (groupsByNode.empty() && !hazards.hasPendingPoints(s57::PointNode::Isolated) && !lookup.needsNodes(110))
        return;
    visitLayer(dataset, "IsolatedNode", cancelled, [&](const OGRFeature& feature) {
        const int id = feature.GetFieldAsInteger("RCID");
        hazards.setPointQuality(s57::PointNode::Isolated, id, feature.GetFieldAsInteger("QUAPOS"));
        lookup.attachNode(110, id, feature.GetFieldAsInteger("QUAPOS"));
        const auto found = groupsByNode.find(id);
        if (found == groupsByNode.end())
            return;
        const auto* geometry = feature.GetGeometryRef();
        if (!geometry || geometry->IsEmpty())
            throw std::runtime_error("SOUNDG 孤立节点缺少几何");
        for (const auto index : found->second) {
            auto& group = result.soundings[index];
            group.positionQuality = feature.GetFieldAsInteger("QUAPOS");
            switch (wkbFlatten(geometry->getGeometryType())) {
            case wkbPoint:
                appendSoundingPoint(*geometry->toPoint(), group);
                break;
            case wkbMultiPoint: {
                const auto* points = geometry->toMultiPoint();
                group.points.reserve(points->getNumGeometries());
                for (const OGRPoint* point : *points) {
                    // 一条测深记录可含大量点，平移取消不必等整组解码完毕。
                    if (group.points.size() % 128 == 0 && cancelled && cancelled())
                        throw Cancelled{};
                    appendSoundingPoint(*point, group);
                }
                break;
            }
            default:
                throw std::runtime_error("SOUNDG 孤立节点几何类型无效");
            }
        }
        groupsByNode.erase(found);
    });
    if (!groupsByNode.empty())
        throw std::runtime_error("SOUNDG 引用的孤立节点不存在");
    if (hazards.hasPendingPoints(s57::PointNode::Isolated))
        throw std::runtime_error("水下障碍引用的孤立节点不存在");
}

// 仅当全部目标图层读取完成时才发布单元，避免半幅图和过期请求上屏。
DayChart readChart(const std::filesystem::path& file, const Cell* indexed, const CancelCheck& cancelled,SencBuildSettings build)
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
        result.compilationScale=cell.scale;
        visitLayer(*dataset,"DSID",cancelled,[&](const OGRFeature& feature) {
            const auto index=feature.GetFieldIndex("DSPM_VDAT");
            if (index>=0 && feature.IsFieldSetAndNotNull(index))
                result.verticalDatum=feature.GetFieldAsInteger(index);
        });
        s57::HazardReader hazards(result,build);
        for (const auto& [layer, kind] : {std::pair{"WRECKS", HazardKind::Wreck},
                                         std::pair{"OBSTRN", HazardKind::Obstruction},
                                         std::pair{"UWTROC", HazardKind::Rock}}) {
            visitLayer(*dataset, layer, cancelled, [&](const OGRFeature& feature) {
                hazards.append(feature, kind);
            });
        }
        s57::LookupReader lookup(result);
        static const std::set<std::string_view> dedicated{
            "WRECKS","OBSTRN","UWTROC","DEPARE","DEPCNT","DRGARE","UNSARE","LNDARE","COALNE","SOUNDG",
            "BOYCAR","BOYINB","BOYISD","BOYLAT","BOYSAW","BOYSPP","BCNCAR","BCNISD","BCNLAT","BCNSAW",
            "BCNSPP","LIGHTS","TOPMAR","DAYMAR"};
        // PRIM 与 OBJL 将海图要素和节点、边、集合元数据区分开。
        for (int i = 0; i < dataset->GetLayerCount(); ++i) {
            auto* layer = dataset->GetLayer(i);
            const char* name = layer->GetName();
            if (!dedicated.count(name) && layer->GetLayerDefn()->GetFieldIndex("OBJL") >= 0)
                visitLayer(*dataset, name, cancelled, [&](const OGRFeature& f) { lookup.append(f); });
        }
        hazards.index(dataset.get()); // M_COVR 已就绪，危险物的 SENC 参考点使用原图幅投影原点。
        readAreasAndLines(*dataset, result, hazards, lookup, cancelled);
        readSoundings(*dataset, result, hazards, lookup, cancelled);
        // 浮标、立标及其附属灯光、顶标分别登记，可在一个位置核对多个不同要素。
        for (const char* layer : {"BOYCAR", "BOYINB", "BOYISD", "BOYLAT", "BOYSAW", "BOYSPP",
                                  "BCNCAR", "BCNISD", "BCNLAT", "BCNSAW", "BCNSPP",
                                  "LIGHTS", "TOPMAR", "DAYMAR"}) {
            visitLayer(*dataset, layer, cancelled, [&](const OGRFeature& feature) {
                s57::appendNavPoint(feature, result);
            });
        }
        result.seabedEdges = s57::readSeabedEdges(*dataset, result.objects, cancelled);
        if (cancelled && cancelled()) throw Cancelled{};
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
    return readChart(file, nullptr, cancelled,{});
}
// 宿主可传入本次 SENC 建库使用的显示密度与简化档位。
DayChart readDayChart(const std::filesystem::path& file,const CancelCheck& cancelled,SencBuildSettings build)
{
    return readChart(file,nullptr,cancelled,build);
}

// 与目录索引比对基础文件和每一个实际应用的更新，避免新图叠在旧覆盖上。
DayChart readDayChart(const Cell& cell, const CancelCheck& cancelled)
{
    return readChart(cell.sourcePath, &cell, cancelled,{});
}
// 同样核对单元索引指定的输入版本，再应用宿主固定的建库参数。
DayChart readDayChart(const Cell& cell,const CancelCheck& cancelled,SencBuildSettings build)
{
    return readChart(cell.sourcePath,&cell,cancelled,build);
}

} // namespace enc
