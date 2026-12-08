// 汇总水下危险物属性；有标深的普通点状沉船按 OpenCPN WRECKS02 选择符号。
#include <enc/hazard_portrayal.h>
#include "obstruction_portrayal.h"
#include <algorithm>
#include <cmath>

namespace enc {
namespace {
// 判断源属性列表中是否存在所需的测量或质量代码。
bool has(const std::vector<int>& values, int code)
{
    return std::find(values.begin(), values.end(), code) != values.end();
}

// 没有实测深度时推定用于危险判断的阈值。推定值绝不能当作数字标到图上。
double defaultDangerDepth(const UnderwaterHazard& hazard, std::optional<double> seabed)
{
    if (seabed && hazard.waterLevel == 3 && (hazard.exposition == 1 || hazard.exposition == 3))
        return *seabed;
    if (hazard.kind != HazardKind::Wreck) {
        if (hazard.category == 6 || hazard.waterLevel == 3)
            return 0.01;
        return hazard.waterLevel == 5 ? 0.0 : -15.0;
    }
    if (hazard.category == 1)
        return std::max(20.1, seabed.value_or(0.0) - 66.0);
    if (hazard.waterLevel == 3 || hazard.waterLevel == 5)
        return 0.0;
    return -15.0;
}

// 以沉船类别和水面状态选择无实测值且未显示孤立危险标记的点符号。
HazardGlyph unknownDepthGlyph(const HazardRules& rules)
{
    if (rules.waterLevel == 3 && rules.category == 1)
        return HazardGlyph::WRECKS04;
    if (rules.category == 4 || rules.category == 5 || rules.waterLevel == 1
        || rules.waterLevel == 2 || rules.waterLevel == 4 || rules.waterLevel == 5)
        return HazardGlyph::WRECKS01;
    return HazardGlyph::WRECKS05;
}
}

// 返回 S-52 以毫米表示的笔划和空白长度；实线没有虚线周期。
std::optional<std::array<double, 2>> HazardStyle::dashPatternMm() const
{
    switch (boundaryStyle) {
    case StrokePattern::Dashes: return std::array<double, 2>{3.6, 1.8};
    case StrokePattern::Dots: return std::array<double, 2>{0.6, 1.2};
    case StrokePattern::Solid: return std::nullopt;
    }
    return std::nullopt;
}

ChartColor HazardStyle::lowAccuracyEdgeColor(HazardGeometry geometry) const
{
    return geometry == HazardGeometry::Line && !ignoreScaleMinimum && glyph != HazardGlyph::ISODGR01 && glyph != HazardGlyph::ISODGR51
        ? ChartColor::CHGRD : ChartColor::CHBLK;
}

// DE(P/RG)ARE 的浅限控制安全水域判断；相邻水域和实际覆盖的海底分别汇总。
HazardRules prepareHazard(const UnderwaterHazard& hazard)
{
    HazardRules rules;
    rules.kind = hazard.kind;
    // 面几何本身也可识别早期仅给出 areas 的 SDK 调用端。
    rules.geometry = hazard.areas.empty() ? hazard.geometry : HazardGeometry::Area;
    rules.depth = hazard.depth;
    rules.category = hazard.category;
    rules.waterLevel = hazard.waterLevel;
    rules.lowAccuracy = hazard.positionQuality >= 2 && hazard.positionQuality <= 9;
    rules.swept = has(hazard.technique, 6);
    rules.safeClearance = has(hazard.quality, 7);
    rules.unreliable = rules.lowAccuracy || has(hazard.status, 18) || has(hazard.quality, 3)
        || has(hazard.quality, 4) || has(hazard.quality, 5) || has(hazard.quality, 8) || has(hazard.quality, 9);

    std::optional<double> seabed;
    bool unsurveyed = false;
    for (const auto& water : hazard.waters) {
        if (water.objectClass == "UNSARE") {
            unsurveyed |= water.underlying;
            continue;
        }
        if (!water.depthMin || (water.objectClass != "DEPARE" && water.objectClass != "DRGARE"))
            continue;
        if (!rules.deepestWaterMinimum || *water.depthMin > *rules.deepestWaterMinimum)
            rules.deepestWaterMinimum = water.depthMin;
        if (water.underlying && (!seabed || *water.depthMin < *seabed))
            seabed = water.depthMin;
    }
    rules.dangerDepth = rules.depth.value_or(defaultDangerDepth(hazard, unsurveyed ? std::nullopt : seabed));
    return rules;
}

// 安全等深线参与孤立危险和点状沉船判断，安全水深继续控制测深颜色及既有面边界。
HazardStyle hazardStyle(const HazardRules& rules, const DepthDisplaySettings& settings)
{
    HazardStyle result;
    if (rules.kind != HazardKind::Wreck) {
        if (auto direct = obstructionLookup(rules, settings.symbolizedBoundaries))
            return *direct;
    } else if (rules.category == 3) {
        // 分散残骸在简化点/普通边界查找表里有更具体的直接指令。
        result.glyph = rules.geometry == HazardGeometry::Area ? HazardGlyph::None : HazardGlyph::FOULGND1;
        result.boundaryColor = ChartColor::CHBLK;
        result.boundaryStyle = StrokePattern::Dashes;
        result.boundaryWidth = 1;
        result.symbolizedBoundary = settings.symbolizedBoundaries && rules.geometry == HazardGeometry::Area;
        result.useEdgeQuality = false;
        return result;
    }
    const bool exposed = rules.waterLevel == 1 || rules.waterLevel == 2;
    // OpenCPN 5.14.2 的 WRECKS02 在 QUASOU 含 7 时跳过孤立危险判断，绘制净空标志。
    const bool safeClearancePoint = rules.kind == HazardKind::Wreck && rules.geometry == HazardGeometry::Point
        && rules.depth && rules.safeClearance;
    result.displayBase = !safeClearancePoint && rules.dangerDepth <= settings.safetyContour
        && rules.deepestWaterMinimum && *rules.deepestWaterMinimum >= settings.safetyContour;
    result.ignoreScaleMinimum = result.displayBase && !exposed;
    result.priority = result.displayBase ? 8 : 4;
    result.lowAccuracy = rules.lowAccuracy;
    if (result.ignoreScaleMinimum)
        result.glyph = HazardGlyph::ISODGR51;

    if (rules.kind != HazardKind::Wreck) {
        selectObstruction(rules, settings, result);
        return result;
    }
    result.showDepth = rules.depth.has_value() && !result.ignoreScaleMinimum;
    if (rules.geometry == HazardGeometry::Point) {
        if (result.ignoreScaleMinimum)
            return result;
        if (rules.depth) {
            result.glyph = *rules.depth < settings.safetyContour ? HazardGlyph::DANGER51 : HazardGlyph::DANGER52;
            result.showWreckLabel = true;
            result.showSafeClearance = safeClearancePoint;
        } else {
            result.glyph = unknownDepthGlyph(rules);
        }
        return result;
    }

    // 面状 WRECKS02 在 VALSOU 不超过 20 米时把标深接在孤立危险和位置质量指令之后。
    result.showDepth=rules.depth && *rules.depth<=20.;
    if (!rules.depth)
        result.fill = exposed ? ChartColor::CHBRN :
            (rules.waterLevel == 4 ? ChartColor::DEPIT : ChartColor::DEPVS);
    if (result.ignoreScaleMinimum || rules.depth) {
        const bool shallow = rules.depth && *rules.depth <= settings.safetyDepth;
        result.boundaryColor = ChartColor::CHBLK;
        result.boundaryStyle = result.ignoreScaleMinimum || shallow ? StrokePattern::Dots : StrokePattern::Dashes;
    } else if (exposed) {
        result.boundaryStyle = StrokePattern::Solid;
    } else if (rules.waterLevel == 4) {
        result.boundaryStyle = StrokePattern::Dashes;
    }
    return result;
}

// 按枚举顺序返回固定版条件过程产生的 SY 参数。
const char* hazardSymbolName(HazardGlyph glyph)
{
    static constexpr std::array names{
        "", "DANGER01", "DANGER02", "DANGER03", "WRECKS01", "WRECKS04", "WRECKS05", "ISODGR01",
        "FOULGND1", "FLTHAZ02", "ACHARE02", "OBSTRN01", "OBSTRN03", "OBSTRN11", "UWTROC03", "UWTROC04",
        "LOWACC01", "DANGER51", "DANGER52", "WRECKS07", "LNDARE01", "DANGER53", "ISODGR51"
    };
    static_assert(names.size() == static_cast<std::size_t>(HazardGlyph::ISODGR51) + 1);
    const auto index = static_cast<std::size_t>(glyph);
    return index < names.size() ? names[index] : "";
}

// 保留 SNDFRM02 对舍入、整数/小数码位及测量修饰符的顺序。
std::vector<std::string> soundingSymbolNames(double depth, double safetyDepth, bool swept, bool unreliable)
{
    std::vector<std::string> result;
    if (!std::isfinite(depth) || !std::isfinite(safetyDepth)) return result;

    // SNDFRM02 以米值偏移 0.01 消除源数据舍入误差，随后选择深浅色、确定码位。
    if (depth > 40000.) depth = 99999.;
    if (depth < -1000.) depth = 0.;
    depth += depth > 0. ? 0.01 : -0.01;
    const auto prefix = depth <= safetyDepth ? "SOUNDS" : "SOUNDG";
    const auto append = [&](const std::string& suffix) {
        // 上游 StringToRules 取 SY 参数的前八个字符查图，极端负水深会产生额外一位。
        result.push_back(prefix + suffix.substr(0,2));
    };
    if (swept) append("B1");
    if (unreliable) append("C2");

    const double magnitude = std::abs(depth);
    const int whole = int(magnitude);
    const int tenth = int((magnitude - whole) * 10.);
    const auto digit = [&](int slot, int value) {
        append(std::to_string(slot) + std::to_string(value));
    };
    if (magnitude < 10. || (magnitude < 31. && magnitude != whole)) {
        if (whole >= 10) digit(2, whole / 10);
        digit(1, whole % 10);
        if (tenth > 0) digit(5, tenth);
        if (depth < 0.) append("A1");
    } else if (magnitude < 100.) {
        digit(depth < 0. ? 2 : 1, whole / 10);
        digit(depth < 0. ? 1 : 0, whole % 10);
        if (depth < 0.) append("A1");
    } else if (depth < 1000.) {
        digit(2, whole / 100);
        digit(1, whole / 10 % 10);
        digit(0, whole % 10);
    } else {
        if (whole >= 10000) digit(3, whole / 10000);
        digit(2, whole / 1000 % 10);
        digit(1, whole / 100 % 10);
        digit(0, whole / 10 % 10);
        digit(4, whole % 10);
    }
    return result;
}

} // namespace enc
