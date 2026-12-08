// 简化点、普通边界查找表和 OBSTRN07 条件规则。水下岩礁与普通碍航物共用危险判定。
#include "obstruction_portrayal.h"

namespace enc {

// 直接查找行不调用 UDWHAZ。浮障、障碍地及系泊装置的图示保持自身优先级。
std::optional<HazardStyle> obstructionLookup(const HazardRules& rules, bool symbolizedBoundaries)
{
    if (rules.kind != HazardKind::Obstruction)
        return {};
    const bool line = rules.geometry == HazardGeometry::Line;
    HazardStyle style;
    style.boundaryWidth = 1;
    style.boundaryStyle = StrokePattern::Dashes;
    style.useEdgeQuality = false;
    if (rules.category == 7 && !line) {
        style.glyph = HazardGlyph::FOULGND1;
        style.symbolizedBoundary = symbolizedBoundaries && rules.geometry == HazardGeometry::Area;
        style.boundaryColor = ChartColor::CHGRD;
    } else if (rules.category == 9) {
        style.glyph = HazardGlyph::ACHARE02;
        style.boundaryColor = ChartColor::CHMGD;
        style.displayBase = rules.geometry != HazardGeometry::Point;
    } else if (rules.category == 8 || rules.category == 10) {
        style.glyph = HazardGlyph::FLTHAZ02;
        style.displayBase = rules.geometry != HazardGeometry::Point;
    } else if (rules.waterLevel == 7 && !(rules.geometry == HazardGeometry::Area && rules.category == 6)) {
        // 面状 CATOBS=6 自有较早的查找行，即使兼有 WATLEV=7 仍调用条件过程。
        style.glyph = HazardGlyph::FLTHAZ02;
        style.displayBase = true;
    } else {
        return {};
    }
    if (line)
        style.glyph = HazardGlyph::None;
    return style;
}

namespace {
// 点状风险未达孤立危险显示条件时，依真实水深、水面状态与类别选取标位符号。
HazardGlyph ordinaryPoint(const HazardRules& rules, bool& showDepth)
{
    const bool rock = rules.kind == HazardKind::Rock;
    const int water = rules.waterLevel;
    const bool exposed = water == 1 || water == 2;
    const bool tidal = water == 4 || water == 5;
    if (!rules.depth) {
        if (rock) {
            if (water == 2) return HazardGlyph::LNDARE01;
            return water == 3 ? HazardGlyph::UWTROC03 : HazardGlyph::UWTROC04;
        }
        if (exposed) return HazardGlyph::OBSTRN11;
        return tidal ? HazardGlyph::OBSTRN03 : HazardGlyph::OBSTRN01;
    }
    // 固定版 OBSTRN04 的图形阈值为 20 米，用户的安全水深只决定 SNDFRM02 数字。
    showDepth = true;
    if (*rules.depth > 20.) return HazardGlyph::DANGER52;
    if (rock) {
        showDepth = !tidal;
        return tidal ? HazardGlyph::UWTROC04 : HazardGlyph::DANGER51;
    }
    showDepth = !exposed;
    if (exposed) return HazardGlyph::LNDARE01;
    if (tidal) return HazardGlyph::DANGER53;
    if (water == 3) return HazardGlyph::DANGER52;
    return water == 0 ? HazardGlyph::DANGER01 : HazardGlyph::DANGER51;
}
}

// 实测值控制标深及边线。推定的水深仅决定孤立危险，透明面保留海底水域的颜色。
void selectObstruction(const HazardRules& rules, const DepthDisplaySettings& settings, HazardStyle& style)
{
    const bool isolated = style.glyph == HazardGlyph::ISODGR51;
    if (rules.geometry == HazardGeometry::Point) {
        if (!isolated)
            style.glyph = ordinaryPoint(rules, style.showDepth);
        return;
    }

    style.boundaryColor = ChartColor::CHBLK;
    const bool deep = rules.depth && *rules.depth > settings.safetyDepth;
    style.showDepth = rules.depth.has_value() && !isolated;
    if (rules.geometry == HazardGeometry::Line) {
        style.lowAccuracy = false; // 线定位质量逐空间边表达。
        // OBSTRN04 的线分支遇到孤立危险即提交点线边并返回；普通线仅标出不超过 20 米的实测水深。
        if (isolated) style.glyph=HazardGlyph::None;
        style.showDepth=rules.depth && *rules.depth<=20. && !isolated;
        style.boundaryStyle = !isolated && deep ? StrokePattern::Dashes : StrokePattern::Dots;
        return;
    }
    // 面的定位质量通过中心标记表达；OBSTRN07 C 另行选择各边界的简单线型。
    style.useEdgeQuality = false;
    style.foulPattern = isolated || rules.category == 6;
    if (isolated) {
        style.fill = ChartColor::DEPVS;
    } else if (rules.depth) {
        if (deep && rules.category != 6) {
            style.boundaryStyle = StrokePattern::Dashes;
            style.boundaryColor = ChartColor::CHGRD;
        }
    } else if (rules.category != 6) {
        if (rules.waterLevel == 1 || rules.waterLevel == 2) {
            style.fill = ChartColor::CHBRN;
            style.boundaryStyle = StrokePattern::Solid;
            style.boundaryColor = ChartColor::CSTLN;
        } else if (rules.waterLevel == 4) {
            style.fill = ChartColor::DEPIT;
            style.boundaryStyle = StrokePattern::Dashes;
            style.boundaryColor = ChartColor::CSTLN;
        } else {
            style.fill = ChartColor::DEPVS;
        }
    }
}
}
