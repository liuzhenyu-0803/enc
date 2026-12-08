// 按 SNDFRM02 的米制码位独立绘制数字。所有点共用字形，不依赖系统字体。
#include "depth_symbols.h"
#include "chart_palette.h"
#include "lookup_graphics.h"

#include <QPainter>
#include <QPainterPath>
#include <array>
#include <cmath>

namespace enc::qt {
namespace {

// 字身 6 × 10，码距 7，各码位以测点为共同锚点。曲线以字身左上角为原点。
const std::array<QPainterPath, 10>& digits()
{
    static const auto paths = [] {
        std::array<QPainterPath, 10> glyph;
        glyph[0].addRoundedRect(QRectF(0.7, 0.6, 4.6, 8.6), 2.2, 2.2);

        glyph[1].moveTo(1.1, 2.3);
        glyph[1].lineTo(3.4, 0.6);
        glyph[1].lineTo(3.4, 9.2);

        glyph[2].moveTo(0.7, 2.5);
        glyph[2].cubicTo(1.4, -0.7, 5.7, -0.1, 5.2, 3.0);
        glyph[2].quadTo(4.8, 4.9, 0.7, 9.2);
        glyph[2].lineTo(5.4, 9.2);

        glyph[3].moveTo(0.7, 1.7);
        glyph[3].cubicTo(4.9, -1.8, 7.2, 3.6, 2.6, 4.5);
        glyph[3].cubicTo(7.2, 4.1, 5.5, 12.2, 0.6, 8.0);

        glyph[4].moveTo(4.2, 9.4);
        glyph[4].lineTo(4.2, 0.6);
        glyph[4].lineTo(0.5, 6.2);
        glyph[4].lineTo(5.5, 6.2);

        glyph[5].moveTo(5.2, 0.7);
        glyph[5].lineTo(1.1, 0.7);
        glyph[5].lineTo(0.9, 4.7);
        glyph[5].cubicTo(7.2, 1.4, 6.3, 12.4, 0.6, 8.2);

        glyph[6].moveTo(4.9, 1.0);
        glyph[6].cubicTo(1.0, -0.5, 0.2, 4.6, 0.8, 7.1);
        glyph[6].cubicTo(1.4, 11.1, 6.1, 9.6, 5.2, 6.0);
        glyph[6].quadTo(4.4, 2.8, 0.8, 5.7);

        glyph[7].moveTo(0.6, 0.7);
        glyph[7].lineTo(5.4, 0.7);
        glyph[7].lineTo(1.8, 9.3);

        glyph[8].addEllipse(QRectF(0.9, 0.6, 4.2, 4.0));
        glyph[8].addEllipse(QRectF(0.6, 4.6, 4.8, 4.7));

        glyph[9].moveTo(1.0, 9.0);
        glyph[9].cubicTo(5.1, 10.6, 5.7, 5.3, 5.2, 2.8);
        glyph[9].cubicTo(4.5, -1.3, -0.3, 0.3, 0.8, 4.1);
        glyph[9].quadTo(1.9, 7.1, 5.1, 4.3);
        return glyph;
    }();
    return paths;
}

// 各后端复用相同的码位布局与标记，每次回调给出中心线及其相对标位的偏移。
template<class Draw>
void visitSoundingStrokes(double depth, bool swept, bool unreliable, const Draw& draw)
{
    // 米制数字采用五个整数码位；无有效码位的源值不应变成另一个水深。
    const double magnitude = std::abs(depth);
    if (!(magnitude < 100000.0))
        return;
    const int decimetres = int(std::floor(magnitude * 10.0 + 1e-8));
    const int whole = decimetres / 10;
    const int fraction = whole < 31 ? decimetres % 10 : 0;
    if (unreliable) {
        QPainterPath circle;
        circle.addEllipse(QPointF(), 14., 14.);
        draw(circle, QPointF());
    }
    if (swept) {
        QPainterPath bracket(QPointF(-12,8));
        bracket.lineTo(-12,12);
        bracket.lineTo(10,12);
        bracket.lineTo(10,8);
        draw(bracket, QPointF());
    }
    if (depth < 0) {
        QPainterPath underline(QPointF(-7,7.5));
        underline.lineTo(1,7.5);
        draw(underline, QPointF());
    }
    // 小数码位在右侧下沉；较大深度的整数利用测点两侧的码位居中排列。
    int unitsX = -5;
    if (whole >= 1000)
        unitsX = 9;
    else if (whole >= 100 || (whole >= 31 && depth >= 0))
        unitsX = 2;
    int value = whole;
    do {
        draw(digits()[value % 10], QPointF(unitsX, -4));
        unitsX -= 7;
        value /= 10;
    } while (value > 0);
    if (fraction)
        draw(digits()[fraction], QPointF(2, 0));
}

constexpr double penWidth = 1.15;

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
                                                       bool unreliable, ColorScheme scheme)
{
    QVector<const WreckSoundingGlyph*> result;
    if (!std::isfinite(depth) || !std::isfinite(safetyDepth)) return result;

    // SNDFRM02 以米值偏移 0.01 消除源数据舍入误差，随后选择深浅色、确定码位。
    if (depth > 40000.) depth = 99999.;
    if (depth < -1000.) depth = 0.;
    depth += depth > 0. ? 0.01 : -0.01;
    const auto prefix = depth <= safetyDepth ? QStringLiteral("SOUNDS") : QStringLiteral("SOUNDG");
    const auto& glyphs = soundingAlphabet(scheme);
    const auto append = [&](const QString& suffix) {
        // 上游 StringToRules 取 SY 参数的前八个字符查图，极端负水深会产生额外一位。
        const auto it = glyphs.constFind(prefix + suffix.left(2));
        if (it != glyphs.cend()) result.append(&it.value());
    };
    if (swept) append(QStringLiteral("B1"));
    if (unreliable) append(QStringLiteral("C2"));

    const double magnitude = std::abs(depth);
    const int whole = int(magnitude);
    const int tenth = int((magnitude - whole) * 10.);
    const auto digit = [&](int slot, int value) {
        append(QString::number(slot) + QString::number(value));
    };
    if (magnitude < 10. || (magnitude < 31. && magnitude != whole)) {
        if (whole >= 10) digit(2, whole / 10);
        digit(1, whole % 10);
        if (tenth > 0) digit(5, tenth);
        if (depth < 0.) append(QStringLiteral("A1"));
    } else if (magnitude < 100.) {
        digit(depth < 0. ? 2 : 1, whole / 10);
        digit(depth < 0. ? 1 : 0, whole % 10);
        if (depth < 0.) append(QStringLiteral("A1"));
    } else if (depth < 1000.) {
        digit(2, whole / 100);
        digit(1, whole / 10 % 10);
        digit(0, whole % 10);
    } else {
        if (whole >= 10000) digit(3, whole / 10000);
        digit(2, whole / 1000 % 10);
        digit(1, whole / 100 % 10);
        digit(0, whole / 10 % 10);
        digit(4, whole % 10);
    }
    return result;
}

QPainterPath soundingOutline(double depth, bool swept, bool unreliable)
{
    QPainterPathStroker pen;
    pen.setWidth(penWidth);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    QPainterPath outline;
    outline.setFillRule(Qt::WindingFill);
    visitSoundingStrokes(depth, swept, unreliable, [&](const QPainterPath& path, QPointF offset) {
        outline.addPath(pen.createStroke(path).translated(offset));
    });
    return outline;
}

void drawSounding(QPainter& painter, QPointF anchor, double depth, double safetyDepth,
                  bool swept, bool unreliable, double pixelsPerMm, ColorScheme scheme)
{
    const auto ink = chartColor(scheme, depth <= safetyDepth ? ChartColor::SNDG2 : ChartColor::SNDG1);
    painter.save();
    painter.translate(anchor);
    const double unit = pixelsPerMm * 25.4 / 96.0;
    painter.scale(unit, unit);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(ink, penWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    visitSoundingStrokes(depth, swept, unreliable, [&](const QPainterPath& path, QPointF offset) {
        painter.translate(offset);
        painter.drawPath(path);
        painter.translate(-offset);
    });
    painter.restore();
}

} // namespace enc::qt
