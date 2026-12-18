// 内部图幅读取接缝。测试注入内存图幅，生产入口固定校验真实目录和更新链。
#pragma once
#include <enc/day_chart.h>
#include <enc/route_check.h>

namespace enc::nav::detail {
using CancelCheck = std::function<bool()>;
using LoadChart = std::function<DayChart(const Cell&, const CancelCheck&)>;

// 建图和原始几何检查共用选图顺序、疏浚水深和限制物识别规则。
std::vector<const Cell*> ordered(const Catalog& catalog);
bool validOptions(RiskOptions options);

// 仅 Sufficient 可确认达标。模拟规划单独处理 Uncertain，不能与缺值或异常混用。
enum class DepthState { Sufficient, Insufficient, Uncertain, Missing, Invalid };
struct DepthRange {
    DepthState state;
    std::optional<double> lower, upper;
};
bool exceedsDepth(double value,double limit);
DepthRange assessDepth(std::optional<double> lower,std::optional<double> upper,double limit);
DepthRange dredgedDepth(const FeatureInfo& info,double limit);
void describeDepth(RiskItem& item,DepthRange range,double limit,bool dredged=false);
void describeSounding(RiskItem& item,double value,double limit);

// 普通限制使用整条要素；固定桥只在经核验的局部窗口内单独检查。
struct Passage {
    RiskItem item;
    std::optional<Polygon> opening;
};
std::optional<Passage> passageFor(const DayChart& chart,const ChartGeometry& geometry,RiskOptions options);
// 未覆盖时用图幅默认基准；覆盖冲突或仅部分覆盖返回空字符串，不能回退。
std::optional<std::string_view> areaDatum(const DayChart& chart,const ChartGeometry& bridge);
std::optional<Polygon> bridgeOpening(const DayChart& chart,const ChartGeometry& bridge,double width);

// 使用完全相同的选图、几何和风险逻辑检查内存样本或真实 S-57 目录。
RiskReport inspect(const Catalog& catalog, const Ring& route, RiskOptions options,
                   const CancelCheck& cancelled, const LoadChart& load);
} // namespace enc::nav::detail
