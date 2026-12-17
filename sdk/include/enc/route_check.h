// 航线检查的输入与可追溯结果，不依赖窗口、绘制比例尺或图层可见性。
#pragma once
#include "enc/catalog.h"
#include <optional>

namespace enc::nav {

// 均为米。水深比对阈值为吃水加预留量，横向检查距离按航线单侧计。
struct RiskOptions {
    double draft = 0;
    double allowance = 0;
    double corridor = 0;
};

enum class RiskKind { Land, ShallowArea, Sounding, Rock, Wreck, Obstruction, NoCoverage, NoDepth, DataError, Barrier };
enum class RiskLevel { Danger, Caution, Unknown };

// 航段编号从零开始，区间为从整条航线起点累计的米数。点状问题可为零长区间。
struct RiskItem {
    RiskKind kind = RiskKind::DataError;
    RiskLevel level = RiskLevel::Unknown;
    std::size_t leg = 0;
    double fromMeters = 0;
    double toMeters = 0;
    GeoPoint position{}; // 航线上的定位点。
    std::string cellId;
    int recordId = 0;
    std::optional<double> depth;
    std::string note; // UTF-8 补充说明。
    std::optional<GeoPoint> featurePosition; // 点状测深或障碍物的实际坐标，区别于航线投影点。
};

// 取消或失败时丢弃部分结果。数据缺口本身作为 Unknown 项与其他发现并列。
struct RiskReport {
    std::vector<RiskItem> items;
    std::size_t cellsRead = 0;
    bool cancelled = false;
    std::string error;
};

// 检查当前目录中的原始图幅。结果按航程排列，适合在后台执行。
RiskReport checkRoute(const Catalog& catalog, const std::vector<GeoPoint>& route,
                      RiskOptions options, const std::function<bool()>& cancelled = {});
} // namespace enc::nav
