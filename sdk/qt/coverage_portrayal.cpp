// 只对已发布覆盖求公共线，屏幕裁掉的图廓不会成为尺度分界。
#include "coverage_portrayal.h"
#include "chart_palette.h"
#include "day_portrayal.h"
#include "geo_path.h"
#include "font_surface.h"
#include <QFontDatabase>
#include <QApplication>
#include "lookup_engine.h"
#include <enc/day_chart.h>
#include <ogr_geometry.h>
#include <QPainter>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <memory>

namespace enc::qt {
namespace {
// 一个闭合面的每条子环都参与接边，不能将孔洞与外圈串起来。
OGRMultiLineString perimeter(const QPainterPath& area)
{
    OGRMultiLineString edges;
    for (const auto& ring : area.toSubpathPolygons()) {
        if (ring.size() < 3) continue;
        OGRLineString line;
        for (const auto& p : ring)
            line.addPoint(std::round(p.x()*1e9)/1e9, std::round(p.y()*1e9)/1e9);
        if (!line.get_IsClosed()) line.addPoint(line.getX(0),line.getY(0));
        edges.addGeometry(&line);
    }
    return edges;
}

// 精确求交可能返回点、线或混合几何，点接触没有可绘制边长。
void addLines(const OGRGeometry& geometry, QPainterPath& result)
{
    const auto type = wkbFlatten(geometry.getGeometryType());
    if (type == wkbLineString) {
        const auto& line = *geometry.toLineString();
        if (line.getNumPoints() < 2 || !line.get_Length()) return;
        result.moveTo(line.getX(0),line.getY(0));
        for (int i = 1; i < line.getNumPoints(); ++i) result.lineTo(line.getX(i),line.getY(i));
    } else if (type == wkbMultiLineString || type == wkbGeometryCollection) {
        for (const auto* part : *geometry.toGeometryCollection()) addLines(*part,result);
    }
}

// 将局部编图比例尺面移到已分配覆盖的连续经度，包括横跨日期线的副本。
QPainterPath intersectCopies(const QPainterPath& source, const QPainterPath& mask)
{
    QPainterPath result;
    const auto box = source.boundingRect(), target = mask.boundingRect();
    const int first = int(std::ceil((target.left()-box.right())/geo::period));
    const int last = int(std::floor((target.right()-box.left())/geo::period));
    for (int i = first; i <= last; ++i)
        result = result.united(source.translated(i*geo::period,0).intersected(mask));
    return result;
}

// 对每根真实线段测试可见性，孔洞或相距很远的两段边线不会用外包矩形补成边。
bool visibleLine(const QPainterPath& path,const QRectF& view)
{
    if (!path.boundingRect().adjusted(-1e-9,-1e-9,1e-9,1e-9).intersects(view)) return false;
    const QLineF sides[] = {{view.topLeft(),view.topRight()},{view.topRight(),view.bottomRight()},
                            {view.bottomRight(),view.bottomLeft()},{view.bottomLeft(),view.topLeft()}};
    QPointF last;
    for (int i=0;i<path.elementCount();++i) {
        const auto node = path.elementAt(i);
        const QPointF next(node.x,node.y);
        if (node.isLineTo()) {
            if (view.contains(next) || view.contains(last)) return true;
            const QLineF segment(last,next);
            for (const auto& side : sides)
                if (segment.intersects(side,nullptr) == QLineF::BoundedIntersection) return true;
        }
        last = next;
    }
    return false;
}
}

ScaleAreas compilationScaleAreas(const DayChart& chart, double longitude, OverlayProjection projection)
{
    ScaleAreas areas;
    for (const auto& shape : chart.lookupFeatures) {
        if (shape.areas.empty() || shape.objectIndex < 0 || size_t(shape.objectIndex) >= chart.objects.size()) continue;
        const auto& object = chart.objects[shape.objectIndex];
        if (object.objectClass != "M_CSCL") continue;
        const auto scale = object.attribute("CSCALE");
        if (scale.empty()) continue;
        int denominator = 0;
        const auto parsed = std::from_chars(scale.data(),scale.data()+scale.size(),denominator);
        if (parsed.ec != std::errc{} || parsed.ptr != scale.data()+scale.size() || denominator <= 0) continue;
        QPainterPath area;
        for (const auto& polygon : shape.areas)
            area = area.united(geo::alignTo(geo::projectPolygon(polygon, projection),longitude));
        if (!area.isEmpty()) areas.emplace_back(denominator,std::move(area));
    }
    return areas;
}

CoveragePortrayal::CoveragePortrayal(const std::vector<CoverageSource>& sources)
{
    for (const auto& source : sources) {
        if (!source.chart || source.mask.isEmpty() || source.scale <= 0) continue;
        boundaries_.emplace_back(source.index,QPainterPath{});
        auto remaining = source.mask;
        for (const auto& local : source.chart->scaleOverrides()) {
            auto patch = intersectCopies(local.second,remaining);
            if (patch.isEmpty()) continue;
            remaining = remaining.subtracted(patch);
            regions_.push_back({source.index,local.first,source.usage,std::move(patch),{}});
        }
        if (!remaining.isEmpty()) regions_.push_back({source.index,source.scale,source.usage,std::move(remaining),{}});
    }
    std::vector<std::unique_ptr<OGRMultiLineString>> edges(regions_.size());
    const auto get = [&](size_t index) -> const OGRMultiLineString& {
        if (!edges[index]) edges[index] = std::make_unique<OGRMultiLineString>(perimeter(regions_[index].area));
        return *edges[index];
    };
    for (size_t i = 0; i < regions_.size(); ++i) {
        auto& a = regions_[i];
        for (size_t j = i+1; j < regions_.size(); ++j) {
            auto& b = regions_[j];
            const bool change = a.usage && b.usage && a.usage != b.usage;
            if (!change) continue;
            if (!a.area.boundingRect().adjusted(-1e-9,-1e-9,1e-9,1e-9).intersects(b.area.boundingRect())) continue;
            std::unique_ptr<OGRGeometry> common(get(i).Intersection(&get(j)));
            if (!common || common->IsEmpty()) continue;
            QPainterPath border;
            addLines(*common,border);
            if (border.isEmpty()) continue;
            if (a.scale != b.scale) (a.scale > b.scale ? a : b).finerBoundary.addPath(border);
            for (auto& entry : boundaries_)
                if (entry.first == a.cell || entry.first == b.cell) entry.second.addPath(border);
        }
    }
}

const QPainterPath& CoveragePortrayal::boundary(int index) const
{
    for (const auto& entry : boundaries_) if (entry.first == index) return entry.second;
    static const QPainterPath empty;
    return empty;
}

int CoveragePortrayal::finestScale(const QRectF& viewport) const
{
    int finest = 0;
    for (const auto& region : regions_)
        if ((!finest || finest > region.scale) && region.area.boundingRect().intersects(viewport) &&
            region.area.intersects(viewport)) finest = region.scale;
    return finest;
}

void CoveragePortrayal::draw(QPainter& painter, int index, const QTransform& transform, const QRectF& screen,
                             double displayScale, int finest, double dpi, ColorScheme scheme) const
{
    if (!finest || displayScale <= 0) return;
    const auto& engine = lookupEngine();
    const auto viewport = transform.inverted().mapRect(screen);
    for (const auto& region : regions_) {
        if (region.cell != index || region.scale <= finest || region.scale/displayScale + 1e-9 < 2 ||
            region.finerBoundary.isEmpty() || !region.area.intersects(viewport)) continue;
        if (!visibleLine(region.finerBoundary,viewport)) continue;
        engine.draw(painter,"AP(OVERSC01)",{}, transform.map(region.area),{},screen,dpi,scheme,{});
    }
    engine.draw(painter,"LS(SOLD,1,CHGRD)",{}, transform.map(boundary(index)),{},screen,dpi,scheme,{});
}

void CoveragePortrayal::noData(QPainter& painter, const QRectF& screen, double dpi, ColorScheme scheme)
{
    painter.fillRect(screen,chartColor(scheme,ChartColor::NODTA));
    QPainterPath path;
    path.addRect(screen);
    lookupEngine().draw(painter,"AP(NODATA03)",{},path,{},screen,dpi,scheme,{});
}

// 上游画布用系统对话框粗体生成浮雕。黑白采样的对角差分决定阴影方向与透明度。
QImage CoveragePortrayal::overzoomImage(double screenDpi,ColorScheme scheme)
{
    const QString text = QCoreApplication::translate("ChartCanvas", "OverZoom");
    auto dialogFont = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
#ifdef Q_OS_WIN
    if (qobject_cast<QApplication*>(QCoreApplication::instance())) dialogFont = QApplication::font("QMessageBox");
#endif
    const QString face = dialogFont.family();
    struct Cached { QString face,text; double dpi=0; ColorScheme scheme{}; QImage image; };
    static thread_local Cached cache;
    if (cache.dpi != screenDpi || cache.scheme != scheme || cache.text != text || cache.face != face) {
        int points = 40;
        font::FontDesc glyph{face,0,7};
        for (;;) {
            glyph.pixels = qRound(points * screenDpi / 72.);
            const auto metrics = font::measure(text,glyph);
            if (points <= 10 || (metrics.width <= 500 && metrics.height <= 100)) break;
            --points;
        }
#ifdef Q_OS_WIN
        // wxMemoryDC 的字体度量位于 96 DPI 的内存设备上。
        glyph.pixels = qRound(points * 96. / 72.);
#endif
        const auto metrics = font::measure(text,glyph);
        const QSize size(std::min(metrics.width+10,metrics.width*105/100),
                         std::min(metrics.height+10,metrics.height*105/100));
        const auto ink = font::glyphSurface(text,glyph,size,true);
        QImage tile(size,QImage::Format_ARGB32_Premultiplied);
        tile.fill(Qt::transparent);
        const int divisor = scheme == ColorScheme::Day ? 1 : scheme == ColorScheme::Dusk ? 2 : 4;
        for (int y=1; !ink.isNull() && y<size.height()-1; ++y)
            for (int x=1; x<size.width()-1; ++x) {
                const int diff = (qRed(ink.pixel(x+1,y+1))-qRed(ink.pixel(x-1,y-1))) / divisor;
                const int shade = diff>0 ? 0 : 255;
                tile.setPixel(x,y,qPremultiply(qRgba(shade,shade,shade,std::abs(diff))));
            }
        cache = {face,text,screenDpi,scheme,std::move(tile)};
    }
    return cache.image;
}

// 软件对照工具以逻辑坐标定位，使用与原生窗口相同的物理像素字形。
void CoveragePortrayal::overzoom(QPainter& painter, QPoint origin, ColorScheme scheme)
{
    const double dpr=painter.device()->devicePixelRatioF();
    const auto image=overzoomImage(painter.device()->logicalDpiY()*dpr,scheme);
    painter.save();
    painter.resetTransform();
    painter.setRenderHint(QPainter::SmoothPixmapTransform,false);
    painter.drawImage(QRectF(origin.x()+4/dpr,origin.y(),image.width()/dpr,image.height()/dpr),image);
    painter.restore();
}

void CoveragePortrayal::indication(QPainter& painter, const QRectF& screen, double scale, int finest, ColorScheme scheme)
{
    if (scale <= 0 || !finest || finest <= scale * (1. + 1e-9)) return;
    const double factor = finest/scale;
    const QString ratio = factor < 1.005 ? QStringLiteral(">1.00") :
                          QString::number(factor,'f',factor < 1.05 ? 2 : 1);
    const QString value = QStringLiteral("过比例 ×") + ratio;
    const QColor color = scheme == ColorScheme::Day ? QColor(235,125,54) :
                         scheme == ColorScheme::Dusk ? QColor(75,38,19) : QColor(52,28,12);
    painter.save();
    painter.resetTransform();
    painter.setPen(color); // SCLBR，基本显示，不随文字组关闭。
    painter.drawText(screen.adjusted(8,5,-8,-5),Qt::AlignTop|Qt::AlignLeft,value);
    painter.restore();
}
}
