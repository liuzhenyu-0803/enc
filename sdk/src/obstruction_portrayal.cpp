// OpenCPN 五种查找表和 OBSTRN04 条件规则。水下岩礁与普通碍航物共用危险判定。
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

}
