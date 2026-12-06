// 将核心选择的水下危险符号和标深绘制到 Qt 目标。
#pragma once

#include "nav_symbols.h"
#include <enc/hazard_portrayal.h>

namespace enc::qt {

// LOWACC01 的问号向锚点左上方伸出约 13.3 mm。
constexpr double hazardMarginMm = 14.0;

// 返回在各色表间共享的物理尺寸图形。
const NavSymbol& hazardSymbol(HazardGlyph glyph);
// 绘制当前选中的中心符号、位置质量标记或实际测深。
void drawHazardMark(QPainter& painter, const HazardRules& rules, const HazardStyle& style,
                   QPointF anchor, double dpi, double safetyDepth, ColorScheme scheme);
}
