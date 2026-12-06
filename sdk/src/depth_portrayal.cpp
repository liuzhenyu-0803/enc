// 水深区和等深线的选择与具体绘制设备无关。
#include <enc/depth_portrayal.h>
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

// 四色模式默认的浅、深分界是 2、30 米，安全等深线改变时保持阈值有序。
DepthAreaStyle depthAreaStyle(double lower, double upper, double safetyContour)
{
    const auto above = [=](double threshold) { return lower >= threshold && upper > threshold; };
    if (above(std::max(30.0, safetyContour))) return {ChartColor::DEPDW, "AC(DEPDW)"};
    if (above(safetyContour)) return {ChartColor::DEPMD, "AC(DEPMD)"};
    if (above(std::min(2.0, safetyContour))) return {ChartColor::DEPMS, "AC(DEPMS)"};
    if (above(0.0)) return {ChartColor::DEPVS, "AC(DEPVS)"};
    return {ChartColor::DEPIT, "AC(DEPIT)"};
}

DepthContourRules prepareDepthContour(const DayFeature& feature)
{
    const bool areaLine = !feature.contourDepth && (feature.depthMin || feature.depthMax);
    const double lower = feature.contourDepth.value_or(feature.depthMin.value_or(
        std::numeric_limits<double>::quiet_NaN()));
    return {lower, feature.depthMax.value_or(lower), areaLine,
            feature.positionQuality >= 2 && feature.positionQuality <= 9};
}

std::optional<double> selectSafetyContour(const std::vector<double>& sortedLevels, double requested)
{
    if (!std::isfinite(requested)) return std::nullopt;
    const auto it = std::lower_bound(sortedLevels.begin(), sortedLevels.end(), requested);
    return it == sortedLevels.end() ? std::nullopt : std::optional<double>{*it};
}

DepthContourStyle depthContourStyle(const DepthContourRules& rules, double requested, std::optional<double> selected)
{
    const bool safety = (selected && rules.lower == *selected) ||
                        (rules.areaLine && rules.lower <= requested && rules.upper >= requested);
    return {safety, rules.lowAccuracy};
}

bool showSeabedSafetyEdge(double shallowLimit, double deepLimit, std::optional<double> sharedContour,
                          double requested, std::optional<double> selected)
{
    return shallowLimit < requested && requested <= deepLimit && !(selected && selected == sharedContour);
}

} // namespace enc
