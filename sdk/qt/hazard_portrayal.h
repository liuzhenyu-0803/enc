// 将核心选择的水下危险符号和标深绘制到 Qt 目标。
#pragma once

#include "nav_symbols.h"
#include <enc/hazard_portrayal.h>
#include <QImage>

namespace enc::qt {

// LOWACC01 的问号向锚点左上方伸出约 13.3 mm。
constexpr double hazardMarginMm = 14.0;

// 返回在各色表间共享的物理尺寸图形。
const NavSymbol& hazardSymbol(HazardGlyph glyph);
// 原始 RGBA 位图及其相对地理锚点的 96 DPI 像素框，供 Qt、原生 GL 及点选共用。
struct HazardBitmap {
    QImage image;
    QRectF bounds96;
};
const HazardBitmap* hazardBitmap(HazardGlyph glyph, ColorScheme scheme);
// OpenCPN WRECKS02 的 Wk 文字轮廓；部件携带原始文字组 21。
const NavSymbol& wreckLabelSymbol();
// 绘制当前选中的中心符号、位置质量标记或实际测深。
void drawHazardMark(QPainter& painter, const HazardRules& rules, const HazardStyle& style,
                   QPointF anchor, double dpi, double safetyDepth, ColorScheme scheme,
                   const std::set<int>* textGroups = nullptr);
}
