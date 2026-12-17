// 内部图幅读取接缝。测试注入内存图幅，生产入口固定校验真实目录和更新链。
#pragma once
#include <enc/day_chart.h>
#include <enc/route_check.h>

namespace enc::nav::detail {
using CancelCheck = std::function<bool()>;
using LoadChart = std::function<DayChart(const Cell&, const CancelCheck&)>;

// 建图和原始几何检查共用选图顺序、疏浚水深和限制物识别规则。
std::vector<const Cell*> ordered(const Catalog& catalog);
std::optional<double> dredgedDepth(const FeatureInfo& info);
bool isRouteBarrier(const FeatureInfo& info);

// 使用完全相同的选图、几何和风险逻辑检查内存样本或真实 S-57 目录。
RiskReport inspect(const Catalog& catalog, const Ring& route, RiskOptions options,
                   const CancelCheck& cancelled, const LoadChart& load);
} // namespace enc::nav::detail
