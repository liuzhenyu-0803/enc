// OpenCPN 5.14.2 的 AP pass 将原图或离屏 HPGL 图案补齐到二次幂纹理，再按物理像素采样。
#include "gl_area_pattern.h"
#include "gl_chart_primitives.h"
#include "geo_path.h"
#include <QBrush>
#include <QCache>
#include <QOpenGLPaintDevice>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace enc::qt::lookup {
namespace {
constexpr double rad = 0.01745329251994329577;
constexpr double radius = 6378137.0 * .9996;

// 防止损坏的资源尺寸进入图像分配。4096 涵盖固定桌面库的所有原始纹理。
int powerOfTwo(int size)
{
    if (size < 1 || size > 4096) return 0;
    int side = 1;
    while (side < size) side *= 2;
    return side;
}

// 桌面离屏 HPGL 使用设备整数坐标。无参数 PD 向右绘一个物理像素。
QImage vectorTile(const Graphic& graphic, const Palette& palette, float density)
{
    const float fsf = 100.f / density;
    const auto& box = graphic.patternBox;
    const auto toUnits = [](double mm) { return std::round(mm * 100.); };
    const double w = (toUnits(box.width()) + toUnits(graphic.spacing)) / fsf + 1;
    const double h = (toUnits(box.height()) + toUnits(graphic.spacing)) / fsf + 1;
    if (!(w >= 1 && w < 4097 && h >= 1 && h < 4097)) return {};
    QImage tile(int(w), int(h), QImage::Format_ARGB32_Premultiplied);
    tile.fill(Qt::transparent);
    QPainter p(&tile);
    if (!p.isActive()) return {};
    const QPointF offset(1. - toUnits(box.x()) / fsf, 1. - toUnits(box.y()) / fsf);
    const double scaleFactor = 100. / density;
    const auto pixel = [&](QPointF point) {
        return QPoint(int(toUnits(point.x()) / scaleFactor + offset.x()),
                      int(toUnits(point.y()) / scaleFactor + offset.y()));
    };
    QTransform place;
    place.translate(offset.x(), offset.y());
    place.scale(density, density);
    for (const auto& ink : graphic.ink) {
        const auto color = palette.colors.value(ink.color);
        if (!color.isValid()) continue;
        const int width = ink.penWidth * std::max(1, int(std::floor(density / 5)));
        if (ink.patternDot) {
            const auto at = pixel(*ink.patternDot);
            p.fillRect(QRect(at - QPoint(width/2, width/2), QSize(width, width)), color);
        } else if (!ink.centerline.isEmpty()) {
            QPen pen(color, width, Qt::SolidLine, Qt::FlatCap);
            for (const auto& part : ink.centerline.toSubpathPolygons()) {
                QPainterPath line;
                if (part.isEmpty()) continue;
                line.moveTo(pixel(part.front()));
                for (int i = 1; i < part.size(); ++i) line.lineTo(pixel(part[i]));
                p.strokePath(line, pen);
            }
        } else {
            p.fillPath(place.map(ink.path), color);
        }
    }
    return tile;
}

// 有色区域只占原尺寸；补齐到 POT 的区域保持透明。实际桌面着色器每隔一行偏半幅。
QImage repeatTile(const Graphic& graphic, const Palette& palette, float density)
{
    auto source = graphic.raster.isEmpty() ? vectorTile(graphic, palette, density)
                                           : palette.atlas.copy(graphic.raster);
    if (!source.isNull() && !source.hasAlphaChannel()) {
        // CreatePatternBufferSpec 对无 alpha 原图使用 (2,2,2) 色键。
        source = source.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < source.height(); ++y) {
            auto* row = reinterpret_cast<QRgb*>(source.scanLine(y));
            for (int x = 0; x < source.width(); ++x)
                if (row[x] == qRgb(2,2,2)) row[x] = 0;
        }
    }
    const int width = powerOfTwo(source.width()), height = powerOfTwo(source.height());
    if (!width || !height) return {};
    QImage tile(width, 2 * height, QImage::Format_RGBA8888);
    tile.fill(Qt::transparent);
    source=source.convertToFormat(QImage::Format_RGBA8888);
    for(int y=0;y<source.height();++y){
        const auto* row=source.constScanLine(y);
        auto* top=tile.scanLine(y),*bottom=tile.scanLine(y+height);
        for(int x=0;x<source.width();++x){
            const auto* pixel=row+4*x;
            auto* dst=top+4*x;
            const auto alpha=pixel[3];
            for(int c=0;c<3;++c){
                const int premul=(pixel[c]*alpha+127)/255;
                dst[c]=alpha?premul*255/alpha:0;
            }
            dst[3]=alpha;
            std::memcpy(bottom+4*((x+width/2)%width),dst,4);
        }
    }
    return tile;
}
}

std::optional<GeoPoint> patternCellOrigin(const DayChart& chart)
{
    float west = 180, east = -180, south = 90, north = -90;
    for (const auto& shape : chart.lookupFeatures) {
        if (shape.objectIndex < 0 || size_t(shape.objectIndex) >= chart.objects.size()) continue;
        const auto& info = chart.objects[shape.objectIndex];
        if (info.objectClass != "M_COVR" || info.attribute("CATCOV") != "1") continue;
        for (const auto& part : shape.areas) for (const auto& p : part.outer) {
            west = std::min(west, float(p.lon));
            east = std::max(east, float(p.lon));
            south = std::min(south, float(p.lat));
            north = std::max(north, float(p.lat));
        }
    }
    if (west > east || south > north) return std::nullopt;
    return GeoPoint{(west + east)/2., (south + north)/2.};
}

QPointF patternAnchor(const GeoPoint& origin, const QRectF& bounds, double longitude, OverlayProjection projection)
{
    const auto fromNorth = [](double mercator) { return std::atan(std::sinh(mercator)) / rad; };
    const double mid = -bounds.center().y() * rad;
    const float lat = projection == OverlayProjection::WebMercator ? float(fromNorth(mid))
                     : float(std::asin(std::clamp(std::sin(mid) / std::cos(bounds.height()*rad/2.), -1., 1.)) / rad);
    const auto anchor = GeoPoint{origin.lon + lat / radius / rad,
        fromNorth(std::asinh(std::tan(origin.lat * rad)) + lat / radius)};
    return geo::projectAnchor(anchor, longitude, projection);
}

void paintGlAreaPattern(QPainter& painter, const Graphic& graphic, const Palette& palette,
                        const QPainterPath& path, double pixelsPerMm, QPointF origin)
{
    if (path.isEmpty() || !(pixelsPerMm > 0 && std::isfinite(pixelsPerMm))) return;
    const float density = float(pixelsPerMm);
    quint32 densityKey = 0;
    std::memcpy(&densityKey, &density, sizeof(densityKey));
    using CacheKey = QPair<quintptr, QPair<qint64, quint32>>;
    static thread_local QCache<CacheKey, QImage> cache(16 * 1024); // 以 KiB 计费。
    const CacheKey key{quintptr(&graphic), {palette.atlas.cacheKey(), densityKey}};
    QImage tile;
    if (const auto* found = cache.object(key)) tile = *found;
    else {
        tile = repeatTile(graphic, palette, density);
        if (tile.isNull()) return;
        cache.insert(key, new QImage(tile), std::max(1, int(tile.sizeInBytes() / 1024)));
    }
    const auto ratio = painter.device()->devicePixelRatioF();
    const int height = dynamic_cast<QOpenGLPaintDevice*>(painter.device())
                     ? painter.device()->height() : qRound(painter.device()->height() * ratio);
    const QPointF phase(std::remainder(std::round(origin.x()*ratio),double(tile.width())),
                        std::remainder(height+std::round(origin.y()*ratio),double(tile.height())));
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing,false);
    painter.setClipPath(path,Qt::IntersectClip);
    const auto painted=drawChartGlPattern(painter,tile,painter.clipBoundingRect(),phase);
    painter.restore();
    if(painted) return;
    QTransform placement;
    placement.translate(std::remainder(std::round(origin.x()*ratio), double(tile.width())) / ratio,
        std::remainder(height + std::round(origin.y()*ratio), double(tile.height())) / ratio);
    placement.scale(1 / ratio, 1 / ratio);
    QBrush texture(tile);
    texture.setTransform(placement);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter.fillPath(path, texture);
    painter.restore();
}
}
