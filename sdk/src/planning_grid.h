// 搜索窗口为局部米制等距矩形格网，行向南、列向东，坐标整数表示格心。
#pragma once
#include "enc/auto_route.h"
#include "route_check_internal.h"
#include <cmath>

namespace enc::nav::detail {
// 按重叠时的优先级排列，待核实水深不能覆盖缺图、未测区或具体危险。
enum class WaterCell : std::uint8_t { Water, UncertainDepth, Unknown, Land, Shallow, Hazard, Restricted };

// 格网内浮点坐标。保留原始端点位置供检查连接线。
struct GridPoint { double x=0, y=0; };

// 经纬度按窗口中心展开。搜索带半宽由搜索器从中心到阻塞格计算，源格网不作膨胀。
struct PlanningGrid {
    int width=0, height=0;
    GeoPoint center{};
    double step=0, metersPerLon=0, metersPerLat=0;
    std::vector<WaterCell> cells;
    // 端点和局部图元投影到同一副本。
    GridPoint project(GeoPoint p) const {
        return {(width-1)*.5+std::remainder(p.lon-center.lon,360.)*metersPerLon/step,
                (height-1)*.5-(p.lat-center.lat)*metersPerLat/step};
    }
    // 搜索生成的拐点恢复到标准经度。
    GeoPoint unproject(GridPoint p) const {
        return {std::remainder(center.lon+(p.x-(width-1)*.5)*step/metersPerLon,360.),
                center.lat-(p.y-(height-1)*.5)*step/metersPerLat};
    }
};

// 载入覆盖当前窗口的图幅，图幅缺口、缺深与障碍全部阻塞。输入参数与格网尺寸由调用者验证。
void buildWaterGrid(PlanningGrid& grid,const Catalog& catalog,RiskOptions options,
                    const CancelCheck& cancelled,const LoadChart& load);

// 返回值含起终两个精确格网坐标。未找到路径时显式说明失败原因。
struct GridPath {
    PlanStatus status=PlanStatus::NoPath;
    std::vector<GridPoint> points;
    std::string message;
    std::optional<std::size_t> endpoint; // 0 是本段起点，1 是本段终点。
};
GridPath searchGrid(const PlanningGrid& grid, GridPoint start, GridPoint end,
                    double clearanceMeters, const CancelCheck& cancelled,
                    DepthPolicy depthPolicy = DepthPolicy::RequireVerified, ShortLegOptions shortLegs = {});

// 测试仅替换原始图幅来源，沿用产品的搜索和复查流程。
RoutePlan plan(const Catalog& catalog, const Ring& required, RiskOptions options,
               const CancelCheck& cancelled, const PlanProgress& progress, const LoadChart& load,
               DepthPolicy depthPolicy = DepthPolicy::RequireVerified, ShortLegOptions shortLegs = {});
} // namespace enc::nav::detail
