// 水深区和等深线的选择与具体绘制设备无关。
#include <enc/depth_portrayal.h>
#include "s52_source.h"
#include "portrayal_number.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace enc {

DepthAreaRules prepareDepthArea(const DayFeature& feature)
{
    const double lower = feature.depthMin.value_or(-1.0);
    const double upper = feature.depthMax.value_or(lower + 0.01);
    return {lower, upper > lower ? upper : lower + 0.01, !feature.depthMin && !feature.depthMax};
}

// 原有单阈值调用沿用 OpenCPN 默认的四档配色。
DepthAreaStyle depthAreaStyle(double lower, double upper, double safetyContour)
{
    return depthAreaStyle(lower,upper,DepthDisplaySettings{safetyContour});
}

// 在当前航海员设置下执行同一个 DEPARE01，直接使用返回的色名。
DepthAreaStyle depthAreaStyle(double lower, double upper, const DepthDisplaySettings& display)
{
    const auto cmd=s52::depthArea(lower,upper,display,false);
    if (cmd=="AC(DEPDW)") return {ChartColor::DEPDW,"AC(DEPDW)"};
    if (cmd=="AC(DEPMD)") return {ChartColor::DEPMD,"AC(DEPMD)"};
    if (cmd=="AC(DEPMS)") return {ChartColor::DEPMS,"AC(DEPMS)"};
    if (cmd=="AC(DEPVS)") return {ChartColor::DEPVS,"AC(DEPVS)"};
    return {ChartColor::DEPIT,"AC(DEPIT)"};
}

// 疏浚区与普通水深区都从原始属性运行 DEPARE01，保留缺少 DRVAL1 时的专用填色。
std::string depthAreaCommands(const FeatureInfo& feature,double safetyContour)
{
    return depthAreaCommands(feature,DepthDisplaySettings{safetyContour});
}

std::string depthAreaCommands(const FeatureInfo& feature,const DepthDisplaySettings& display)
{
    return s52::depthArea(portrayalNumber(feature.attribute("DRVAL1")),portrayalNumber(feature.attribute("DRVAL2")),
                          display,feature.objectClass=="DRGARE");
}

DepthContourRules prepareDepthContour(const DayFeature& feature)
{
    const bool areaLine = feature.depthAreaLine || (!feature.contourDepth && (feature.depthMin || feature.depthMax));
    const double lower = feature.contourDepth.value_or(feature.depthMin.value_or(
        areaLine ? 0. : std::numeric_limits<double>::quiet_NaN()));
    return {lower, feature.depthMax.value_or(lower), areaLine,
            feature.positionQuality >= 2 && feature.positionQuality <= 9,feature.positionQuality};
}

std::vector<double> chartContourLevels(const DayChart& chart)
{
    // BuildDepthContourArray starts with a previous VALDCO of zero and visits
    // DEPCNT objects in SENC order before sorting the resulting values.
    std::vector<double> levels;
    double previous = 0.;
    for (const auto& feature : chart.features) {
        if (feature.object != DayObject::DepthContour || feature.depthAreaLine || !feature.contourDepth ||
            !std::isfinite(*feature.contourDepth) || *feature.contourDepth == previous) continue;
        if (std::none_of(feature.lines.begin(), feature.lines.end(), [](const Ring& line) { return line.size() >= 2; })) continue;
        previous = *feature.contourDepth;
        levels.push_back(previous);
    }
    std::sort(levels.begin(), levels.end());
    return levels;
}

std::optional<double> selectSafetyContour(const std::vector<double>& sortedLevels, double requested, double deepContour)
{
    if (!std::isfinite(requested)) return std::nullopt;
    const auto it = std::lower_bound(sortedLevels.begin(), sortedLevels.end(), requested);
    return it == sortedLevels.end() || *it > deepContour ? std::nullopt : std::optional<double>{*it};
}

DepthContourStyle depthContourStyle(const DepthContourRules& rules, double requested, std::optional<double> selected)
{
    const auto result=s52::depthContour(rules,requested,selected);
    return {result.displayBase,result.text.find("DASH")!=std::string::npos,!result.text.empty(),rules.areaLine};
}

bool showSeabedSafetyEdge(double shallowLimit, double deepLimit, std::optional<double> sharedContour,
                          double requested, std::optional<double> selected)
{
    return shallowLimit < requested && requested <= deepLimit && !(selected && selected == sharedContour);
}

} // namespace enc
