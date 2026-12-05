// 单个 S-57 海图单元中用于 S-52 日间绘制的要素和属性。
#pragma once

#include "enc/catalog.h"
#include "enc/feature_info.h"

#include <optional>

namespace enc {

// 等深线也包括由线状 DEPARE 编码的深度范围边界。
enum class DayObject { DepthArea, LandArea, Coastline, DepthContour };

// 线几何按空间边的定位质量分组。缺失的水深字段与实际零米分别保存。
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

// 与沉船几何相交的水域。保留两端水深和原始身份，供安全等深线改变时重新判定。
struct WreckWater {
    std::string objectClass;
    int recordId = 0;
    std::optional<double> depthMin, depthMax;
    bool underlying = false; // 水域覆盖沉船点或与沉船面内部重合，区别于只接触沉船面边界。
};

// 面状沉船的一条可见空间边，定位质量取自该边的空间记录。
struct WreckEdge {
    Ring points;
    int positionQuality = 0;
};

// 一个沉船点或面部件。多面的各部件共享同一源记录，每个面均有面内的符号锚点。
struct Wreck {
    GeoPoint position;
    std::vector<Polygon> areas;
    std::vector<WreckEdge> edges;
    std::optional<double> depth; // VALSOU，缺测与零米分别保存。
    int category = 0, waterLevel = 0, exposition = 0;
    int positionQuality = 0, scaleMinimum = 0, objectIndex = -1;
    std::vector<int> quality, technique, status;
    std::vector<WreckWater> waters;
};

// 完整的已解码单元。读取失败只返回错误，不发布部分数据。
struct DayChart {
    std::vector<DayFeature> features;
    std::string error;
    std::vector<SoundingGroup> soundings;
    std::vector<FeatureInfo> objects;
    std::vector<NavPoint> navPoints;
    std::vector<Wreck> wrecks;
};

// 读取指定基础单元并应用相邻更新；取消时返回空结果，调用者可复用取消标记。
DayChart readDayChart(const std::filesystem::path& file,
                      const std::function<bool()>& cancelled = {});

// 从目录选中单元时核对索引所用的整条更新链，来源变化后要求重新扫描目录。
DayChart readDayChart(const Cell& cell, const std::function<bool()>& cancelled = {});

} // namespace enc
