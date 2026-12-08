// 将核心选择的水下危险符号和标深绘制到 Qt 目标。
#pragma once

#include "nav_symbols.h"
#include "lookup_text.h"
#include <enc/hazard_portrayal.h>
#include <enc/raster_symbol.h>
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
    QRect atlasRect;
};
const HazardBitmap* hazardBitmap(HazardGlyph glyph, ColorScheme scheme);
// 与通用 SY 共用物理像素取整规则，分别处理图块尺寸和可落在图块外的定位点。
inline QRectF hazardBitmapBounds(const QRectF& bounds96, double dpi, double ratio)
{
    const auto b = rasterSymbolBox(int(bounds96.width()), int(bounds96.height()),
                                   -int(bounds96.x()), -int(bounds96.y()), dpi * ratio / 96.);
    return {b.left / ratio, b.top / ratio, b.width / ratio, b.height / ratio};
}
// 文字组 21 的 Wk 使用通用 TX 字形与定位。
LookupTextImage wreckLabel(double dpi, double ratio, ColorScheme scheme, bool rasterize);
// 绘制当前选中的中心符号、位置质量标记或实际测深。
void drawHazardMark(QPainter& painter, const HazardRules& rules, const HazardStyle& style,
                   QPointF anchor, double dpi, double safetyDepth, ColorScheme scheme,
                   const std::set<int>* textGroups = nullptr);
}
