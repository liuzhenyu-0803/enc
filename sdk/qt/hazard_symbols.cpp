// 水下危险物的矢量笔迹与固定版 OpenCPN 图集，共用符号定位点与文字几何。
#include "hazard_portrayal.h"
#include "lookup_graphics.h"
#include "nav_parts.h"
#include <QApplication>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QGuiApplication>
#include <algorithm>
#include <array>
#include <cmath>

namespace enc::qt {
namespace {
constexpr double pi = 3.14159265358979323846;

// 建立以毫米为单位的线段，统一在返回共享图形前变为 96 DPI 逻辑像素。
void line(QPainterPath& path, QPointF start, QPointF end)
{
    path.moveTo(start);
    path.lineTo(end);
}

// 有深度的危险圈有二十个黑点；水深未知的危险沉船使用十六个黑点。
void dottedEllipse(NavSymbol& symbol, QRectF bounds, int count, std::optional<ChartColor> color)
{
    QPainterPath body;
    body.addEllipse(bounds);
    if (color)
        nav::fill(symbol, body, *color);
    QPainterPath dots;
    for (int i = 0; i < count; ++i) {
        const double angle = i * 2.0 * pi / count;
        QPointF center(bounds.center().x() + std::cos(angle) * bounds.width() / 2,
                       bounds.center().y() + std::sin(angle) * bounds.height() / 2);
        dots.addEllipse(center, 0.15, 0.15);
    }
    nav::fill(symbol, dots, ChartColor::CHBLK);
}

// WRECKS04 与 WRECKS05 共用横向龙骨和三个横剖面标记。
void submergedHull(NavSymbol& symbol)
{
    QPainterPath bones;
    line(bones, {-2.5, 0}, {2.5, 0});
    line(bones, {-1.5, -1}, {-1.5, 1});
    line(bones, {0, -1.5}, {0, 1.5});
    line(bones, {1.5, -1}, {1.5, 1});
    nav::stroke(symbol, bones, ChartColor::CHBLK, 0.30);
}

// WRECKS01 的标位在水线，露出的倾斜船体和桅杆位于水线上方。
void exposedHull(NavSymbol& symbol)
{
    nav::fill(symbol, nav::polygon({{-3.5, -2}, {-2, 0}, {3, 0}}), ChartColor::CHGRD);
    QPainterPath hull;
    line(hull, {-3.5, 0}, {-0.5, 0});
    line(hull, {0.5, 0}, {3, 0});
    line(hull, {-0.1, -1}, {0.5, -3});
    hull.addEllipse(QPointF(), 0.5, 0.5);
    nav::stroke(symbol, hull, ChartColor::CHGRD, 0.90);
}

// ISODGR01 是紫红八边形，内部的斜十字透出底图颜色。
void isolatedDanger(NavSymbol& symbol)
{
    QPainterPath outline;
    for (int i = 0; i < 8; ++i) {
        const double angle = i * pi / 4;
        QPointF vertex(3.5 * std::cos(angle), 3.5 * std::sin(angle));
        if (i == 0)
            outline.moveTo(vertex);
        else
            outline.lineTo(vertex);
    }
    outline.closeSubpath();
    QPainterPath cut;
    cut.setFillRule(Qt::WindingFill);
    cut.addRect(-0.52, -2.47, 1.04, 4.94);
    cut.addRect(-2.47, -0.52, 4.94, 1.04);
    nav::fill(symbol, outline.subtracted(QTransform().rotate(45).map(cut)), ChartColor::ISDNG);
}

// FOULGND1 的两条斜线和横线表示不宜抛锚的分散残骸。
void foulGround(NavSymbol& symbol)
{
    QPainterPath grid;
    line(grid, {-0.25, -1.54}, {-1.27, 1.46});
    line(grid, {1.27, -1.54}, {0.22, 1.45});
    line(grid, {-1.59, -0.54}, {1.89, -0.54});
    line(grid, {-2.01, 0.47}, {1.55, 0.47});
    nav::stroke(symbol, grid, ChartColor::CHGRD, 0.30);
}

// LOWACC01 的引线指向标位，问号保留在标位左上方。
void lowAccuracy(NavSymbol& symbol)
{
    QPainterPath mark;
    mark.moveTo(-12.2, -12.3);
    mark.cubicTo(-12.6, -13.4, -10.9, -13.8, -10.6, -12.7);
    mark.cubicTo(-10.3, -11.9, -11.3, -11.6, -11.25, -11.0);
    line(mark, {-11.25, -11.0}, {-11.25, -10.4});
    line(mark, {-11.46, -9.51}, {-10.93, -9.51});
    line(mark, {-10.45, -10.39}, {-1.01, -0.95});
    nav::stroke(symbol, mark, ChartColor::CHBLK, 0.30);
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

// UWTROC04 由三条穿过标位的线构成；UWTROC03 是浅水点圈中的正十字。
void rockMark(NavSymbol& symbol, bool submerged)
{
    QPainterPath mark;
    if (submerged) {
        dottedEllipse(symbol, {-2.01, -2.01, 4.02, 4.02}, 16, ChartColor::DEPVS);
        line(mark, {0.02, -1.29}, {0.02, 1.48});
        line(mark, {-1.36, 0.05}, {1.37, 0.06});
    } else {
        line(mark, {-2.03, 0}, {1.97, 0});
        line(mark, {1.14, -1.63}, {-1.21, 1.61});
        line(mark, {-1.26, -1.64}, {1.14, 1.55});
    }
    nav::stroke(symbol, mark, ChartColor::CHBLK, 0.30);
}

// 出水障碍、系泊装置分别使用陆地色方块和洋红色锚标。
void exposedObstruction(NavSymbol& symbol)
{
    QPainterPath square;
    square.addRect(-1, -1.01, 2, 2);
    nav::fill(symbol, square, ChartColor::LANDA);
    nav::stroke(symbol, square, ChartColor::CSTLN, 0.60);
}

// ACHARE02 的锚杆、横档和锚爪保持固定的纸面尺寸。
void anchorMark(NavSymbol& symbol)
{
    QPainterPath mark;
    line(mark, {-0.03, -2.63}, {-0.03, 2.39});
    line(mark, {-1.59, -1.14}, {1.45, -1.14});
    mark.moveTo(-2.06, 1.36);
    mark.lineTo(-1., 2.40);
    mark.lineTo(0.98, 2.40);
    mark.lineTo(1.96, 1.39);
    nav::stroke(symbol, mark, ChartColor::CHMGD, 0.30);
}

// 从具名符号构造一次，锁定毫米到 96 DPI 的变换和精确笔迹范围。
NavSymbol makeGlyph(HazardGlyph glyph)
{
    NavSymbol symbol;
    switch (glyph) {
    case HazardGlyph::None:
    case HazardGlyph::DANGER51:
    case HazardGlyph::DANGER52:
    case HazardGlyph::WRECKS07: break; // 原始位图从 hazardBitmap 取得。
    case HazardGlyph::DANGER01: dottedEllipse(symbol, {-3.95, -3.18, 8, 6.32}, 20, ChartColor::DEPVS); break;
    case HazardGlyph::DANGER02: dottedEllipse(symbol, {-4.05, -3.28, 8, 6.28}, 20, {}); break;
    case HazardGlyph::DANGER03: dottedEllipse(symbol, {-3.95, -3.18, 8, 6.32}, 20, ChartColor::DEPIT); break;
    case HazardGlyph::WRECKS01: exposedHull(symbol); break;
    case HazardGlyph::WRECKS04: submergedHull(symbol); break;
    case HazardGlyph::WRECKS05:
        dottedEllipse(symbol, {-2.97, -2.10, 5.90, 4.10}, 16, ChartColor::DEPVS);
        submergedHull(symbol);
        break;
    case HazardGlyph::ISODGR01: isolatedDanger(symbol); break;
    case HazardGlyph::FOULGND1: foulGround(symbol); break;
    case HazardGlyph::FLTHAZ02: floatingHazard(symbol); break;
    case HazardGlyph::ACHARE02: anchorMark(symbol); break;
    case HazardGlyph::OBSTRN01: dottedEllipse(symbol, {-2.05, -2.05, 4.10, 4.10}, 16, ChartColor::DEPVS); break;
    case HazardGlyph::OBSTRN03: dottedEllipse(symbol, {-2.05, -2.05, 4.10, 4.10}, 16, ChartColor::DEPIT); break;
    case HazardGlyph::OBSTRN11: exposedObstruction(symbol); break;
    case HazardGlyph::UWTROC03: rockMark(symbol, true); break;
    case HazardGlyph::UWTROC04: rockMark(symbol, false); break;
    case HazardGlyph::LOWACC01: lowAccuracy(symbol); break;
    }
    const auto pixels = QTransform::fromScale(96.0 / 25.4, 96.0 / 25.4);
    for (auto& part : symbol.parts)
        part.shape = pixels.map(part.shape);
    symbol.bounds = pixels.mapRect(symbol.bounds);
    return symbol;
}
}

// 图形只构建一次；调色、缩放和切换安全水深均复用同一组轮廓。
const NavSymbol& hazardSymbol(HazardGlyph glyph)
{
    static const auto symbols = [] {
        std::array<NavSymbol, static_cast<std::size_t>(HazardGlyph::WRECKS07) + 1> result;
        for (std::size_t i = 0; i < result.size(); ++i)
            result[i] = makeGlyph(static_cast<HazardGlyph>(i));
        return result;
    }();
    return symbols[static_cast<std::size_t>(glyph)];
}

// OpenCPN 桌面默认缩放以一个源像素对应一个逻辑像素，定位点保留在原图坐标系。
const HazardBitmap* hazardBitmap(HazardGlyph glyph, ColorScheme scheme)
{
    // 枚举与原库名称共用同一份映射，颜色变化时重新选用对应图块。
    using Entry = std::pair<HazardGlyph, const char*>;
    static constexpr std::array<Entry,3> glyphs{{{HazardGlyph::DANGER51, "DANGER51"},
                                                {HazardGlyph::DANGER52, "DANGER52"},
                                                {HazardGlyph::WRECKS07, "WRECKS07"}}};
    const auto it = std::find_if(glyphs.begin(), glyphs.end(), [glyph](const Entry& entry) {
        return entry.first == glyph;
    });
    if (it == glyphs.end()) return nullptr;
    static const auto bitmaps = [] {
        std::array<std::array<HazardBitmap,3>,glyphs.size()> result;
        const auto& engine = lookupEngine();
        for (std::size_t i = 0; i < glyphs.size(); ++i) {
            const auto name = QString::fromLatin1(glyphs[i].second);
            const auto* graphic = engine.symbolGraphic(name);
            if (!graphic) continue;
            for (std::size_t color = 0; color < result[i].size(); ++color) {
                auto& mark = result[i][color];
                mark.image = engine.symbolBitmap(name, static_cast<ColorScheme>(color));
                mark.bounds96 = QRectF(-graphic->rasterPivot, mark.image.size());
            }
        }
        return result;
    }();
    const auto& mark = bitmaps[it - glyphs.begin()].at(static_cast<std::size_t>(scheme));
    return mark.image.isNull() ? nullptr : &mark;
}

// 按 WRECKS02 的 TX('Wk',3,1,2,'15110',2,0,CHBLK,21) 准备桌面默认 GL 标签。
const NavSymbol& wreckLabelSymbol()
{
    static const NavSymbol empty;
    if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance())) return empty;
    static const auto symbol = [] {
        // TX 的 15110 给出 10 pt、普通字重。RenderT_All 用规格字体量 X，独立于实际文字字号。
        auto font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
        QFont specFont = font;  // 与 wxFONTFAMILY_SWISS 相同，使用系统选取的缺省面名。
        specFont.setStyleHint(QFont::SansSerif);
        specFont.setWeight(QFont::Normal);
        specFont.setPixelSize(qRound(10 * 96. / 72.));
        const int offset = 2 * QFontMetrics(specFont).horizontalAdvance(QLatin1Char('X'));
#ifdef Q_OS_WIN
        // Windows 的默认 ChartTexts 使用本地界面字体。Qt 的普通字体有时是不同的旧版桌面字体。
        if (qobject_cast<QApplication*>(QCoreApplication::instance()))
            font = QApplication::font("QMessageBox");
#endif
        // 实际正文在 ChartTexts 默认字号上加 floor(10/20*4) 个点，最小 10 pt。
        const int points = std::max(10, font.pointSize() + 2);
        font.setPixelSize(qRound(points * 96. / 72.));
        font.setWeight(QFont::Normal);
        const QFontMetrics metrics(font);
        // 默认桌面 GL 路径将整词纹理左上方放在锚点上方，以相同的整数运算换算为 Qt 基线。
        const int charHeight = (metrics.height() - metrics.descent()) * 8 / 10;
        const QPointF baseline(offset, metrics.ascent() - charHeight * 10 / 8);
        NavSymbol label;
        label.label = QStringLiteral("Wk");
        QPainterPath path;
        path.addText(baseline, font, label.label);
        if (!path.isEmpty()) {
            nav::fill(label, path, ChartColor::CHBLK);
            label.parts.back().textGroup = 21;
        }
        return label;
    }();
    return symbol;
}
}
