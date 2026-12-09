// 灯光符号与显示库色名，灯弧和界线按从海上观测的真方位绘制。
#include "nav_parts.h"
#include <enc/light_procedure.h>
#include "nav_flare.h"
#include "lookup_graphics.h"
#include <algorithm>
#include <cmath>

namespace enc::qt::nav {
namespace {
constexpr double mm = 96. / 25.4;

// 方位从真北顺时针量取，海图投影已经转换成屏幕向下的纵轴。
QPointF bearingPoint(double radius, double degrees)
{
    const double r = degrees * 3.14159265358979323846 / 180.;
    return {radius * std::sin(r), -radius * std::cos(r)};
}

// 以固定的显示尺寸画灯光范围示意弧，只有边界的方向具有地理意义。
void arc(NavSymbol& symbol, double radius, double start, double sweep, ChartColor colour, bool faint = false)
{
    const QRectF circle(-radius, -radius, 2 * radius, 2 * radius);
    QPainterPath path;
    path.arcMoveTo(circle, 90 - start);
    path.arcTo(circle, 90 - start, -sweep);
    stroke(symbol,path,ChartColor::OUTLW,4 + (faint ? 1 : 2) * mm);
    stroke(symbol,path,colour,(faint ? 1 : 2) * mm);
}

// 方位线使用分段笔迹，让绘制和点选同时保留虚线空隙。
void leg(NavSymbol& symbol, double angle, double lengthMm)
{
    QPainterPath path;
    const double length=lengthMm*mm;
    const double dash=std::max(4.,2.*int(3.6*mm/3.)), gap=std::max(4.,2.*int(1.8*mm/3.));
    for (double r=0; r<length; r+=dash+gap) {
        path.moveTo(bearingPoint(r,angle));
        path.lineTo(bearingPoint(std::min(length,r+dash),angle));
    }
    stroke(symbol,path,ChartColor::OUTLW,2);
}

// 直接复用显示库矢量的真实笔迹、定位点及透明度；点选使用相同轮廓。
void lightSymbol(NavSymbol& symbol, const char* name, double bearing = 0)
{
    const auto* graphic = lookupEngine().symbolGraphic(QString::fromLatin1(name));
    if (graphic && graphic->vectorPivot.isNull()) {
        symbol.lightSymbolCommand="SY("+QString::fromLatin1(name)+")";
        if (graphic->raster.isEmpty()) symbol.vectorLightRotation=bearing;
    }
    if (graphic && !graphic->raster.isEmpty()) {
        // 原版 SY 优先使用位图。原像素轮廓供拾取，实际绘图取当前配色的同一图集矩形。
        const auto& atlas=lookupEngine().symbolAtlas(ColorScheme::Day);
        QPainterPath ink;
        ink.setFillRule(Qt::WindingFill);
        for (int y=0; y<graphic->raster.height(); ++y) {
            for (int x=0; x<graphic->raster.width(); ++x) {
                if (qAlpha(atlas.pixel(graphic->raster.topLeft()+QPoint(x,y)))>0)
                    ink.addRect(x-graphic->rasterPivot.x(),y-graphic->rasterPivot.y(),1.,1.);
            }
        }
        fill(symbol,ink,ChartColor::CHMGD);
        return;
    }
    if (!graphic || graphic->ink.isEmpty()) {
        question(symbol,{});
        return;
    }
    QTransform transform;
    transform.rotate(bearing);
    transform.scale(mm,mm);
    const bool flare = !graphic->vectorPivot.isNull();
    if (flare) {
        symbol.flareName = QString::fromLatin1(name);
        symbol.flareBearing = bearing;
    }
    for (const auto& part : graphic->ink) {
        fill(symbol,transform.map(part.path),lightInkColor(part.color));
        symbol.parts.back().transparency = part.transparency;
        symbol.parts.back().lightFlare = flare;
    }
}
}

// Qt 命中轮廓和灯光图示都使用同一组便携条件过程输出。
void addLight(NavSymbol& symbol, const LightGraphic& graphic)
{
    if (graphic.symbol) {
        lightSymbol(symbol,graphic.name.c_str(),graphic.bearing);
        return;
    }
    const double sweep=graphic.end>graphic.start ? graphic.end-graphic.start : graphic.end+360-graphic.start;
    const auto ink=graphic.faint ? ChartColor::CHBRN : lightInkColor(QString::fromStdString(graphic.name));
    arc(symbol,graphic.radiusMm*mm,graphic.start,sweep,ink,graphic.faint);
    if (graphic.legsMm > 0) {
        leg(symbol,graphic.start,graphic.legsMm);
        leg(symbol,graphic.end,graphic.legsMm);
    }
}
}
