// 将选中的危险符号、标深和定位质量标记依次绘制到地理锚点。
#include "hazard_portrayal.h"
#include "depth_symbols.h"

namespace enc::qt {

// 在同一地理锚点叠画主符号、危险物自身的测深和位置质量标记。
void drawHazardMark(QPainter& painter, const HazardRules& rules, const HazardStyle& style,
                   QPointF anchor, double dpi, double safetyDepth, ColorScheme scheme)
{
    drawNavSymbol(painter, hazardSymbol(style.glyph), anchor, dpi, scheme);
    if (style.showDepth && rules.depth)
        drawSounding(painter, anchor, *rules.depth, safetyDepth, rules.swept, rules.unreliable, dpi / 25.4, scheme);
    if (style.lowAccuracy)
        drawNavSymbol(painter, hazardSymbol(HazardGlyph::LOWACC01), anchor, dpi, scheme);
}
}
