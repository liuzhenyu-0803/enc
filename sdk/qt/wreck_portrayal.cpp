// 将选中的危险符号、标深和定位质量标记依次绘制到地理锚点。
#include "hazard_portrayal.h"
#include "depth_symbols.h"
#include <QPainter>

namespace enc::qt {
namespace {
// 将原始图集像素框按设备密度放到锚点，颜色和透明度直接来自对应配色图集。
void drawBitmap(QPainter& painter, const QImage& image, QRectF bounds, QPointF anchor, double dpi)
{
    const double scale = dpi / 96.;
    const QRectF target(anchor + bounds.topLeft() * scale, bounds.size() * scale);
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(target, image);
    painter.restore();
}

// 原始位图使用桌面图集的定位点和透明度；其余符号继续使用已编译的矢量墨迹。
void drawMark(QPainter& painter, HazardGlyph glyph, QPointF anchor, double dpi, ColorScheme scheme)
{
    if (const auto* bitmap = hazardBitmap(glyph, scheme)) {
        drawBitmap(painter, bitmap->image, bitmap->bounds96, anchor, dpi);
    } else {
        drawNavSymbol(painter, hazardSymbol(glyph), anchor, dpi, scheme);
    }
}
}

// 按 WRECKS02 的顺序叠画主符号、文字、净空线、标深与位置质量。
void drawHazardMark(QPainter& painter, const HazardRules& rules, const HazardStyle& style,
                   QPointF anchor, double dpi, double safetyDepth, ColorScheme scheme,
                   const std::set<int>* textGroups)
{
    drawMark(painter, style.glyph, anchor, dpi, scheme);
    if (style.showWreckLabel)
        drawNavSymbol(painter, wreckLabelSymbol(), anchor, dpi, scheme, textGroups);
    if (style.showSafeClearance)
        drawMark(painter, HazardGlyph::WRECKS07, anchor, dpi, scheme);
    if (style.showDepth && rules.depth) {
        if (style.glyph == HazardGlyph::DANGER51 || style.glyph == HazardGlyph::DANGER52) {
            for (const auto* digit : wreckSoundingGlyphs(*rules.depth, safetyDepth, rules.swept, rules.unreliable, scheme)) {
                if (digit->image.isNull()) drawNavSymbol(painter, digit->vector, anchor, dpi, scheme);
                else drawBitmap(painter, digit->image, digit->bounds96, anchor, dpi);
            }
        } else {
            drawSounding(painter, anchor, *rules.depth, safetyDepth, rules.swept, rules.unreliable, dpi / 25.4, scheme);
        }
    }
    if (style.lowAccuracy)
        drawNavSymbol(painter, hazardSymbol(HazardGlyph::LOWACC01), anchor, dpi, scheme);
}
}
