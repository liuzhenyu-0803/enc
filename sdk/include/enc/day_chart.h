// 单个 S-57 海图单元中用于 S-52 日间绘制的要素和属性。
#pragma once

#include "enc/catalog.h"
#include "enc/feature_info.h"
#include "enc/seabed_edge.h"

#include <optional>

namespace enc {

// 等深线也包括由线状 DEPARE 编码的深度范围边界。
enum class DayObject { DepthArea, LandArea, Coastline, DepthContour };

// 拼接线中每条空间边的末节点下标和源引用方向，供按设备分辨率生成 SENC 显示几何。
struct LineEdgeEnd {
    std::size_t end;
    bool reversed;
    int recordId = 0, startNode = 0, endNode = 0; // 源边编号与沿要素方向的两个连接节点。
};

// 线样式读取要素自身的定位质量，原始边保留拓扑引用。缺失的水深字段与实际零米分别保存。
struct DayFeature {
    DayObject object = DayObject::DepthArea;
    std::vector<Polygon> areas;
    std::vector<Ring> lines;
    std::optional<double> depthMin, depthMax;
    int coastCategory = 0;
    int radarConspicuous = 0;
    int positionQuality = 0;
    std::optional<double> contourDepth; // DEPCNT 的 VALDCO，米；线状 DEPARE 使用 depthMin / depthMax。
    int scaleMinimum = 0;               // SCAMIN，0 表示未设置。
    int objectIndex = -1;               // 对应 DayChart::objects 的源记录。
    std::vector<std::vector<LineEdgeEnd>> lineEdges; // 与 lines 对应，保留原始空间边之间的连接节点。
    bool depthAreaLine=false; // 来源于 DEPARE 的线即使缺少两端水深也保留类别。
};

// 一个 SG3D 实测坐标，深度以米为单位，干出高度保留负号。
struct Sounding {
    GeoPoint position;
    double depth = 0;
};

// 同一 SOUNDG 要素及其孤立节点的点共享测量属性和定位质量。
struct SoundingGroup {
    std::vector<Sounding> points;
    std::vector<int> quality, technique, status; // QUASOU、TECSOU、STATUS 的 S-57 枚举值。
    int positionQuality = 0;                    // 空间节点上的 QUAPOS。
    int scaleMinimum = 0;
    int objectIndex = -1;
};

// 航标、灯光和昼标的锚点；同一位置可有多个独立的航海对象。
struct NavPoint {
    GeoPoint position;
    int objectIndex = -1;
    int scaleMinimum = 0;
};

// 与障碍几何相交的水域。保留两端水深和原始身份，供安全等深线改变时重新判定。
struct WreckWater {
    std::string objectClass;
    int recordId = 0;
    std::optional<double> depthMin, depthMax;
    bool underlying = false; // 水域覆盖点，或其内部与障碍线、面内部相交；仅边界接触时为假。
};

// 一条可见空间边，定位质量取自该边的空间记录。
struct WreckEdge {
    Ring points;
    int positionQuality = 0;
    bool reversed = false; // ORNT=2，points 仍按要素方向保存。
    int recordId = 0, startNode = 0, endNode = 0; // 空间边及其沿要素方向的连接节点。
    int sourceOrder = 0; // FSPT 序号，独立于拓扑边的读取顺序。
};

using HazardWater = WreckWater;
using HazardEdge = WreckEdge;

// 三类对象共享水域判定、位置质量和拓扑，绘制规则按源类别和几何独立选择。
enum class HazardKind { Wreck, Obstruction, Rock };
enum class HazardGeometry { Point, Line, Area };

// 按连续经度保留源几何的范围；线面 SY 的显示中心与要素查询的可见锚点用途不同。
struct HazardExtent { double west,south,east,north; };

// 一个障碍几何部件。保留原 Wreck 聚合的名称和字段次序，旧 SDK 调用方可继续按位置初始化。
struct Wreck {
    GeoPoint position;
    std::vector<Polygon> areas;
    std::vector<WreckEdge> edges;
    std::optional<double> depth; // VALSOU，缺测与零米分别保存。
    int category = 0, waterLevel = 0, exposition = 0;
    int positionQuality = 0, scaleMinimum = 0, objectIndex = -1;
    std::vector<int> quality, technique, status;
    std::vector<WreckWater> waters;
    HazardKind kind = HazardKind::Wreck;
    HazardGeometry geometry = HazardGeometry::Point;
    std::optional<HazardExtent> sourceExtent;
    // OpenCPN GetAssociatedObjects 的结果，按 SENC 源次序至多保留一个覆盖参考点的水域。
    // 读图后空容器表示查无水域；手工构造的旧对象未提供此结果时保持 nullopt。
    std::optional<std::vector<WreckWater>> portrayalWaters;
};

// 水下障碍共用相同的数据；类别和几何字段追加于原聚合末尾。
using UnderwaterHazard = Wreck;

// 碍航物与水下岩礁使用 OBSTRN 条件规则；岩礁没有 CATOBS 属性。
struct Obstruction : UnderwaterHazard {
    // 单独构造碍航物时使用 OBSTRN；读取岩礁时按源图层显式选择 Rock。
    Obstruction() { kind = HazardKind::Obstruction; }
};

// 按显示库查找表绘制的几何，保留实际标位、面内环及空间边掩蔽。
struct ChartGeometry {
    int primitive = 0, objectIndex = -1, scaleMinimum = 0, positionQuality = 0;
    GeoPoint anchor{};
    std::vector<Polygon> areas;
    std::vector<Ring> lines;
    bool separateBoundary = false;
    std::vector<Ring> visibleEdges;
    std::vector<int> visibleEdgeQualities; // 和 visibleEdges 一一对应，按源 FSPT 顺序保留 QUAPOS。
    std::vector<bool> visibleEdgeReversed; // ORNT=2。visibleEdges 已按要素方向装配，SENC 内部顶点另按空间记录方向绘虚线。
    std::vector<int> visibleEdgeIds; // 与 visibleEdges 对应的空间边 RCID，供不同物标复用显示几何。
};

// 闭合空间边复用一个连接节点；首次引用的方向决定其两端的绘制走向。
struct SencEdgeUse {
    int edge, object, primitive;
    bool reversed;
    bool closed = false, coverageBoundary = false;
    int startNode=0,endNode=0; // 沿物标方向。无内部顶点时按有向 CC 键复用。
    bool direct=false;
};

// 完整的已解码单元。读取失败只返回错误，不发布部分数据。
struct DayChart {
    std::vector<DayFeature> features;
    std::string error;
    std::vector<SoundingGroup> soundings;
    std::vector<FeatureInfo> objects;
    std::vector<NavPoint> navPoints;
    std::vector<Wreck> wrecks;
    std::vector<Obstruction> obstructions;
    std::vector<ChartGeometry> lookupFeatures;
    std::vector<SeabedEdge> seabedEdges;
    int compilationScale = 0; // 编图比例尺，用于空间边显示简化。
    std::vector<SencEdgeUse> sencEdgeUses; // 闭合边、共享边及连接节点对，保留 SENC 画线优先级。
    int verticalDatum = 0; // DSPM_VDAT 是净空的缺省垂直基准，不能拿测深基准代替。
};

// 固定版建库参数，显示密度用显示器物理像素宽度除以物理毫米宽度。未提供密度时保留完整源边。
struct SencBuildSettings {
    double pixelsPerMm=0;
    int lodPixels=2; // OpenCPN SENC_LOD_Pixels 的出厂值。
};

// 读取指定基础单元并应用相邻更新；取消时返回空结果，调用者可复用取消标记。
DayChart readDayChart(const std::filesystem::path& file,
                      const std::function<bool()>& cancelled = {});
DayChart readDayChart(const std::filesystem::path& file,const std::function<bool()>& cancelled,SencBuildSettings build);

// 从目录选中单元时核对索引所用的整条更新链，来源变化后要求重新扫描目录。
DayChart readDayChart(const Cell& cell, const std::function<bool()>& cancelled = {});
DayChart readDayChart(const Cell& cell,const std::function<bool()>& cancelled,SencBuildSettings build);

} // namespace enc
