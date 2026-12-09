// 普通测深与危险物标深共用 SNDFRM02，分别按 RenderMPSArray 的设备字体和制图表 SY 绘制。
#include "depth_symbols.h"
#include "chart_palette.h"
#include "gl_chart_primitives.h"
#include <QPaintEngine>
#include "hazard_portrayal.h"
#include "lookup_graphics.h"
#include "straight_image.h"
#include <enc/qt/native_sounding_font.h>
#include <QPainter>
#include <array>
#include <map>

namespace enc::qt {
namespace {
// 查找实际 SY 资源。日、昏、夜使用同一定位点，位图尺寸沿用桌面源像素。
WreckSoundingGlyph soundingGlyph(const QString& name, ColorScheme scheme)
{
    WreckSoundingGlyph glyph;
    glyph.name = name;
    const auto& library = lookupEngine();
    const auto* graphic = library.symbolGraphic(name);
    if (!graphic) return glyph;
    if (graphic->ink.isEmpty()) {
        glyph.image = library.symbolBitmap(name, scheme);
        glyph.atlasRect = graphic->raster;
        glyph.bounds96 = QRectF(-graphic->rasterPivot, glyph.image.size());
    } else {
        const auto pixels = QTransform::fromScale(96. / 25.4, 96. / 25.4);
        for (const auto& ink : graphic->ink) {
            const auto color = ink.color == QLatin1String("SNDG2") ? ChartColor::SNDG2 : ChartColor::SNDG1;
            auto shape = pixels.map(ink.path);
            glyph.vector.bounds = glyph.vector.bounds.united(shape.boundingRect());
            glyph.vector.parts.push_back({std::move(shape), color, 0, ink.transparency});
        }
        glyph.bounds96 = glyph.vector.bounds;
    }
    return glyph;
}

// 一次读取所有米制码位，避免每帧裁剪相同的图集区域。
const QHash<QString,WreckSoundingGlyph>& soundingAlphabet(ColorScheme scheme)
{
    static const auto tables = [] {
        std::array<QHash<QString,WreckSoundingGlyph>,3> bank;
        QStringList suffixes{QStringLiteral("A1"), QStringLiteral("B1"), QStringLiteral("C2")};
        for (int slot = 0; slot <= 5; ++slot)
            for (int digit = 0; digit <= 9; ++digit)
                suffixes.append(QString::number(slot) + QString::number(digit));
        for (std::size_t i = 0; i < bank.size(); ++i)
            for (const auto& prefix : {QStringLiteral("SOUNDS"), QStringLiteral("SOUNDG")})
                for (const auto& suffix : suffixes) {
                    const auto name = prefix + suffix;
                    bank[i].insert(name, soundingGlyph(name, static_cast<ColorScheme>(i)));
                }
        return bank;
    }();
    return tables.at(static_cast<std::size_t>(scheme));
}
} // namespace

QVector<const WreckSoundingGlyph*> wreckSoundingGlyphs(double depth, double safetyDepth, bool swept,
                                                       bool unreliable, ColorScheme scheme, DepthUnit unit)
{
    QVector<const WreckSoundingGlyph*> result;
    const auto& glyphs = soundingAlphabet(scheme);
    for (const auto& name : soundingSymbolNames(depth,safetyDepth,swept,unreliable,unit)) {
        const auto it = glyphs.constFind(QString::fromStdString(name));
        if (it != glyphs.cend()) result.append(&it.value());
    }
    return result;
}

// Qt 光栅和 GL 共用宿主数字字体的透明度图集。每个设备、配色只创建一次带色纹理。
static const QImage& digitAtlas(const std::shared_ptr<const gl::SoundingFont>& font, QColor color)
{
    using Key = std::pair<std::shared_ptr<const gl::SoundingFont>, QRgb>;
    static thread_local std::map<Key, QImage> cache;
    const Key key{font, color.rgb()};
    if (const auto it = cache.find(key); it != cache.end()) return it->second;
    const auto& atlas = *font->atlas;
    QImage image(atlas.width, atlas.height, QImage::Format_RGBA8888);
    for (int y = 0; y < atlas.height; ++y) {
        auto* pixel = image.scanLine(y);
        for (int x = 0; x < atlas.width; ++x, pixel += 4) {
            pixel[0] = uchar(color.red());
            pixel[1] = uchar(color.green());
            pixel[2] = uchar(color.blue());
            pixel[3] = atlas.rgba[4 * (std::size_t(y) * atlas.width + x) + 3];
        }
    }
    if (cache.size() >= 32) cache.clear();
    return cache.emplace(key, std::move(image)).first->second;
}

// 数字使用设备字库及原版定位组，扫测、干出与可靠度记号使用同版图集或矢量符号。
void drawSounding(QPainter& painter, QPointF anchor, double depth, double safetyDepth,
                  bool swept, bool unreliable, double dpi, double pixelsPerMm, ColorScheme scheme, DepthUnit unit)
{
    const double ratio = painter.device()->devicePixelRatioF();
    const auto font = nativeSoundingFont(dpi * ratio, pixelsPerMm);
    if (!font) return;
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    QVector<GlDigit> digits;
    QColor ink;
    for (const auto* glyph : wreckSoundingGlyphs(depth, safetyDepth, swept, unreliable, scheme, unit)) {
        const auto slot = glyph->name[6].digitValue(), digit = glyph->name[7].digitValue();
        if (slot >= 0 && slot <= 5 && digit >= 0) {
            const auto color = glyph->name[5] == QLatin1Char('G') ? ChartColor::SNDG1 : ChartColor::SNDG2;
            const auto& source = font->digits[digit];
            const auto box = font->digitBox(slot, digit);
            ink = chartColor(scheme,color);
            digits.push_back({{source.left,source.top,source.width,source.height},{box.left,box.top}});
        } else if (glyph->image.isNull()) {
            drawNavSymbol(painter, glyph->vector, anchor, dpi, scheme);
        } else {
            drawStraightImage(painter, hazardBitmapBounds(glyph->bounds96,dpi,ratio).translated(anchor),
                              lookupEngine().symbolAtlas(scheme), ImageInk::Symbol, glyph->atlasRect);
        }
    }
    if (!digits.isEmpty() && (painter.paintEngine()->type()!=QPaintEngine::OpenGL2 ||
        !drawChartGlDigits(painter,anchor,digitAtlas(font,Qt::white),digits,ink))) {
        const auto& atlas=digitAtlas(font,ink);
        for (const auto& digit : digits) {
            const QRectF target(anchor+QPointF(digit.offset)/ratio,QSizeF(digit.source.size())/ratio);
            drawStraightImage(painter,target,atlas,ImageInk::Text,digit.source);
        }
    }
    painter.restore();
}
} // namespace enc::qt
