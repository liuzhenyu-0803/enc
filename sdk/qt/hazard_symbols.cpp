// 水下危险物的矢量笔迹与固定版 OpenCPN 图集，共用符号定位点与文字几何。
#include "hazard_portrayal.h"
#include "lookup_graphics.h"
#include "lookup_text.h"
#include "nav_parts.h"
#include <QGuiApplication>
#include <array>

namespace enc::qt {
namespace {
// 浮障专用矢量替代图形的线段。固定版中其它点危险物均由原版图集给出。
void line(QPainterPath& path, QPointF start, QPointF end)
{
    path.moveTo(start);
    path.lineTo(end);
}

// FLTHAZ02 由圈内的交叉浮木和两道波峰构成，保留水域底色。
void floatingHazard(NavSymbol& symbol)
{
    QPainterPath mark;
    mark.addEllipse(QRectF(-3.24, -3.20, 6.48, 6.48));
    line(mark, {-2.0, -2.05}, {2.0, -0.05});
    line(mark, {2.0, -2.05}, {-2.0, -0.05});
    mark.moveTo(-2.42, 1.98);
    mark.cubicTo(-1.30, 2.16, -1.30, 0.56, 0.0, 0.75);
    mark.cubicTo(-0.80, 1.63, -0.66, 2.20, 0.20, 1.95);
    mark.cubicTo(1.12, 1.65, 0.94, 0.56, 2.1, 0.75);
    mark.cubicTo(1.43, 1.60, 1.48, 1.80, 2.18, 2.18);
    nav::stroke(symbol, mark, ChartColor::CHMGD, 0.30);
}

// 只有固定版缺少的 FLTHAZ02 使用已有矢量符号，按纸面尺寸绘制。
NavSymbol floatingSymbol()
{
    NavSymbol symbol;
    floatingHazard(symbol);
    const auto pixels = QTransform::fromScale(96.0 / 25.4, 96.0 / 25.4);
    for (auto& part : symbol.parts)
        part.shape = pixels.map(part.shape);
    symbol.bounds = pixels.mapRect(symbol.bounds);
    return symbol;
}
}

// 浮障回退与通用查找表共用，同一显示库的图集符号通过 hazardBitmap 取得。
const NavSymbol& hazardSymbol(HazardGlyph glyph)
{
    static const NavSymbol floating = floatingSymbol();
    static const NavSymbol empty;
    return glyph == HazardGlyph::FLTHAZ02 ? floating : empty;
}

// OpenCPN 的 ProcessSymbols 为每种配色裁取相同的像素矩形，位置保留原图的 pivot。
const HazardBitmap* hazardBitmap(HazardGlyph glyph, ColorScheme scheme)
{
    static constexpr std::array names{
        "", "DANGER01", "DANGER02", "DANGER03", "WRECKS01", "WRECKS04", "WRECKS05", "ISODGR01",
        "FOULGND1", "", "ACHARE02", "OBSTRN01", "OBSTRN03", "OBSTRN11", "UWTROC03", "UWTROC04",
        "LOWACC01", "DANGER51", "DANGER52", "WRECKS07", "LNDARE01", "DANGER53"
    };
    static_assert(names.size() == static_cast<std::size_t>(HazardGlyph::DANGER53) + 1);
    const auto index = static_cast<std::size_t>(glyph);
    if (index >= names.size() || !*names[index])
        return nullptr;
    static const auto bitmaps = [] {
        std::array<std::array<HazardBitmap, 3>, names.size()> result;
        const auto& engine = lookupEngine();
        for (std::size_t i = 0; i < names.size(); ++i) {
            if (!*names[i]) continue;
            auto name = QString::fromLatin1(names[i]);
            // OBSTRN04 明确请求 DANGER53，5.14.2 图集缺该项。StringToRules 为缺项选择 QUESMRK1。
            if (name == QLatin1String("DANGER53") && !engine.symbolGraphic(name))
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
