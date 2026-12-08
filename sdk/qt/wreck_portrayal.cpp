// 将选中的危险符号、标深和定位质量标记依次绘制到地理锚点。
#include "hazard_portrayal.h"
#include "depth_symbols.h"
#include "straight_image.h"
#include "lookup_engine.h"
#include <QPainter>
#include <QVarLengthArray>

namespace enc::qt {
// 按 WRECKS02 的顺序叠画主符号、文字、净空线、标深与位置质量。
void drawHazardMark(QPainter& painter, const HazardRules& rules, const HazardStyle& style,
                   QPointF anchor, double dpi, double safetyDepth, ColorScheme scheme,
                   const std::set<int>* textGroups,const QRectF& sourceArea)
{
    QVarLengthArray<StraightImage,8> sprites;
    const double ratio = painter.device()->devicePixelRatioF();
    const auto flush = [&] {
        if (sprites.isEmpty()) return;
        painter.save();
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        drawStraightImages(painter,sprites.constData(),sprites.size());
        painter.restore();
        sprites.clear();
    };
    const auto bitmap = [&](QRectF bounds, const QRect& atlasRect) {
        const auto target = hazardBitmapBounds(bounds,dpi,ratio).translated(anchor);
        if (!sourceArea.isEmpty() && !(sourceArea.left()<target.left() && sourceArea.right()>target.right() &&
                                      sourceArea.top()<target.top() && sourceArea.bottom()>target.bottom())) return;
        sprites.append({target,lookupEngine().symbolAtlas(scheme),ImageInk::Symbol,atlasRect});
    };
    const auto mark = [&](HazardGlyph glyph) {
        if (const auto* image = hazardBitmap(glyph,scheme)) bitmap(image->bounds96,image->atlasRect);
    };
    mark(style.glyph);
    if (style.showWreckLabel && (!textGroups || textGroups->count(-1) || textGroups->count(21))) {
        const auto run = wreckLabel(dpi,ratio,scheme,true);
        sprites.append({run.bounds.translated(anchor),run.image,ImageInk::Text,{},run.textureExtent});
    }
    if (style.showSafeClearance)
        mark(HazardGlyph::WRECKS07);
    const bool earlyQuality=rules.kind==HazardKind::Wreck && rules.geometry==HazardGeometry::Area;
    if (earlyQuality && style.lowAccuracy) mark(HazardGlyph::LOWACC01);
    if (style.showDepth && rules.depth) {
        for (const auto* digit : wreckSoundingGlyphs(*rules.depth, safetyDepth, rules.swept, rules.unreliable, scheme)) {
            if (digit->image.isNull()) { flush(); drawNavSymbol(painter, digit->vector, anchor, dpi, scheme); }
            else bitmap(digit->bounds96,digit->atlasRect);
        }
    }
    if (!earlyQuality && style.lowAccuracy)
        mark(HazardGlyph::LOWACC01);
    flush();
}
}
