// 灯光符号与显示库色名，灯弧和界线按从海上观测的真方位绘制。
#include "nav_parts.h"
#include "../gl/chart_arc.h"
#include <enc/light_procedure.h>
#include "nav_flare.h"
#include "lookup_graphics.h"

namespace enc::qt::nav {
namespace {
constexpr double mm = 96. / 25.4;

// 由外弧和反向内弧封闭色带，径向切口不加圆帽，避免相邻窄扇区互相盖住。
QPainterPath band(const gl::lights::ArcLayout& arc, double width, double pixelsPerUnit)
{
    const auto circle=[&](double radius) {
        const double r=radius/pixelsPerUnit;
        return QRectF(-r,-r,2*r,2*r);
    };
    const auto outer=circle(arc.radius+width*.5);
    const double inner=arc.radius-width*.5, start=90.-arc.start;
    QPainterPath path;
    path.arcMoveTo(outer,start);
    path.arcTo(outer,start,-arc.sweep);
    if (inner>0) path.arcTo(circle(inner),start-arc.sweep,arc.sweep);
    else path.lineTo(0,0);
    path.closeSubpath();
    return path;
}

// 复用原生图层的扇腿分段和色带留空，按两物理像素宽的矩形收集可点选笔迹。
QPainterPath legs(const gl::lights::ArcLayout& arc,double pixelsPerUnit)
{
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    gl::lights::arcDashes(arc,{-arc.legs,-arc.legs,arc.legs,arc.legs},[&](double x,double y,double from,double to) {
        const auto point=[&](double d,double side) {
            return QPointF(d*x-side*y,d*y+side*x)/pixelsPerUnit;
        };
        path.moveTo(point(from,-1));
        path.lineTo(point(to,-1));
        path.lineTo(point(to,1));
        path.lineTo(point(from,1));
        path.closeSubpath();
    });
    return path;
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
void addLight(NavSymbol& symbol, const LightGraphic& graphic, double density, double displayMm,
              double worldPixels, int scamin, double pixelsPerUnit)
{
    if (graphic.symbol) {
        lightSymbol(symbol,graphic.name.c_str(),graphic.bearing);
        return;
    }
    const auto arc=gl::lights::layoutLightArc(graphic,density,displayMm,worldPixels,scamin);
    const auto ink=graphic.faint ? ChartColor::CHBRN : lightInkColor(QString::fromStdString(graphic.name));
    fill(symbol,band(arc,arc.border,pixelsPerUnit),ChartColor::OUTLW);
    fill(symbol,band(arc,arc.width,pixelsPerUnit),ink);
    if (arc.legs>0) fill(symbol,legs(arc,pixelsPerUnit),ChartColor::OUTLW);
}
}
