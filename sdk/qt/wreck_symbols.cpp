// 沉船的矢量图形。尺寸和定位点采用 IHO 符号附册 4.0(.3) 中的毫米值。
#include "wreck_portrayal.h"
#include "nav_parts.h"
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
void dottedEllipse(NavSymbol& symbol, QRectF bounds, int count, bool filled)
{
    QPainterPath body;
    body.addEllipse(bounds);
    if (filled)
        nav::fill(symbol, body, ChartColor::DEPVS);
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

// 从具名符号构造一次，锁定毫米到 96 DPI 的变换和精确笔迹范围。
NavSymbol makeGlyph(WreckGlyph glyph)
{
    NavSymbol symbol;
    switch (glyph) {
    case WreckGlyph::None: break;
    case WreckGlyph::DANGER01: dottedEllipse(symbol, {-3.95, -3.18, 8, 6.32}, 20, true); break;
    case WreckGlyph::DANGER02: dottedEllipse(symbol, {-4.05, -3.28, 8, 6.28}, 20, false); break;
    case WreckGlyph::WRECKS01: exposedHull(symbol); break;
    case WreckGlyph::WRECKS04: submergedHull(symbol); break;
    case WreckGlyph::WRECKS05:
        dottedEllipse(symbol, {-2.97, -2.10, 5.90, 4.10}, 16, true);
        submergedHull(symbol);
        break;
    case WreckGlyph::ISODGR01: isolatedDanger(symbol); break;
    case WreckGlyph::FOULGND1: foulGround(symbol); break;
    case WreckGlyph::LOWACC01: lowAccuracy(symbol); break;
    }
    const auto pixels = QTransform::fromScale(96.0 / 25.4, 96.0 / 25.4);
    for (auto& part : symbol.parts)
        part.shape = pixels.map(part.shape);
    symbol.bounds = pixels.mapRect(symbol.bounds);
    return symbol;
}
}

// 图形只构建一次；调色、缩放和切换安全水深均复用同一组轮廓。
const NavSymbol& wreckSymbol(WreckGlyph glyph)
{
    static const auto symbols = [] {
        std::array<NavSymbol, static_cast<std::size_t>(WreckGlyph::LOWACC01) + 1> result;
        for (std::size_t i = 0; i < result.size(); ++i)
            result[i] = makeGlyph(static_cast<WreckGlyph>(i));
        return result;
    }();
    return symbols[static_cast<std::size_t>(glyph)];
}
}
