// 水下危险物的矢量笔迹与固定版 OpenCPN 图集，共用符号定位点与文字几何。
#include "hazard_portrayal.h"
#include "lookup_graphics.h"
#include "lookup_text.h"
#include <QGuiApplication>
#include <array>

namespace enc::qt {
// OpenCPN 的 ProcessSymbols 为每种配色裁取相同的像素矩形，位置保留原图的 pivot。
const HazardBitmap* hazardBitmap(HazardGlyph glyph, ColorScheme scheme)
{
    static constexpr auto count = static_cast<std::size_t>(HazardGlyph::ISODGR51) + 1;
    const auto index = static_cast<std::size_t>(glyph);
    if (index >= count || glyph == HazardGlyph::None) return nullptr;
    static const auto bitmaps = [] {
        std::array<std::array<HazardBitmap, 3>, count> result;
        const auto& engine = lookupEngine();
        for (std::size_t i = 0; i < count; ++i) {
            const auto* symbol = hazardSymbolName(static_cast<HazardGlyph>(i));
            if (!*symbol) continue;
            auto name = QString::fromLatin1(symbol);
            // 固定库的 DANGER53、FLTHAZ02 等缺项统一走 StringToRules 的真实问号图块。
            if (!engine.symbolGraphic(name))
                name = QStringLiteral("QUESMRK1");
            const auto* graphic = engine.symbolGraphic(name);
            if (!graphic || graphic->raster.isEmpty()) continue;
            for (std::size_t color = 0; color < result[i].size(); ++color) {
                auto& mark = result[i][color];
                mark.image = engine.symbolBitmap(name, static_cast<ColorScheme>(color));
                mark.bounds96 = QRectF(-graphic->rasterPivot, mark.image.size());
                mark.atlasRect = graphic->raster;
            }
        }
        return result;
    }();
    const auto& mark = bitmaps[index].at(static_cast<std::size_t>(scheme));
    return mark.image.isNull() ? nullptr : &mark;
}

// 按 WRECKS02 的 TX('Wk',3,1,2,'15110',2,0,CHBLK,21) 准备桌面默认 GL 标签。
LookupTextImage wreckLabel(double dpi, double ratio, ColorScheme scheme, bool rasterize)
{
    if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance())) return {};
    return lookupTextImage(QStringLiteral("Wk"),{10,5,3,1,2,0},chartColor(scheme,ChartColor::CHBLK),dpi,ratio,rasterize);
}
}
