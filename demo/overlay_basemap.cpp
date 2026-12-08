// 独立的经纬网底图使用归一化 Web Mercator 或原等经纬度坐标，均由宿主计算。
#include "overlay_basemap.h"

#include <QPainter>
#include <algorithm>
#include <cmath>

namespace {
using enc::qt::OverlayProjection;
constexpr double pi = 3.14159265358979323846;
constexpr double radians = pi / 180.;
constexpr double mercatorMaxLat = 85.0511287798066;

// 选 1、2 或 5 的十进倍数，维持不同缩放级别的经纬网间距。
double gridStep(double degrees)
{
    const double magnitude = std::pow(10., std::floor(std::log10(degrees)));
    const double ratio = degrees / magnitude;
    return magnitude * (ratio < 2 ? 2 : ratio < 5 ? 5 : 10);
}

// 用四周刻度保留控制点的屏幕参照，图内的十字仅在底图上绘制。
void drawControl(QPainter& painter, const QRectF& plot, const QPointF& p, const QColor& color)
{
    painter.setPen(QPen(color, 2));
    if (p.x() >= plot.left() && p.x() <= plot.right()) {
        painter.drawLine(QPointF(p.x(), plot.top() - 7), QPointF(p.x(), plot.top()));
        painter.drawLine(QPointF(p.x(), plot.bottom()), QPointF(p.x(), plot.bottom() + 7));
    }
    if (p.y() >= plot.top() && p.y() <= plot.bottom()) {
        painter.drawLine(QPointF(plot.left() - 7, p.y()), QPointF(plot.left(), p.y()));
        painter.drawLine(QPointF(plot.right(), p.y()), QPointF(plot.right() + 7, p.y()));
    }
    painter.save();
    painter.setClipRect(plot);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.drawEllipse(p, 7, 7);
    painter.drawLine(p - QPointF(12, 0), p + QPointF(12, 0));
    painter.drawLine(p - QPointF(0, 12), p + QPointF(0, 12));
    painter.restore();
}
}

OverlayBasemap::OverlayBasemap(OverlayProjection projection, enc::GeoPoint anchor, Marks marks)
    : projection_(projection), fitControls_(projection == OverlayProjection::WebMercator && marks == Marks::Chart)
{
    if (marks == Marks::Quilt) {
        controls_.push_back({worldPoint(-76.576, 39.222), QColor("#ad2949")});
        controls_.push_back({worldPoint(-76.574, 39.222), QColor("#08754a")});
        controls_.push_back({worldPoint(-76.575, 39.227), QColor("#6546ab")});
    } else {
        controls_.push_back({worldPoint(anchor.lon, anchor.lat), QColor("#ad2949")});
        if (fitControls_) {
            controls_.push_back({worldPoint(-76.5773056, 39.2145106), QColor("#08754a")});
            controls_.push_back({worldPoint(-76.5753935, 39.2203875), QColor("#6546ab")});
        }
    }
    auto low = controls_.front().world, high = low;
    for (const auto& control : controls_) {
        low = {std::min(low.x(), control.world.x()), std::min(low.y(), control.world.y())};
        high = {std::max(high.x(), control.world.x()), std::max(high.y(), control.world.y())};
    }
    controlsBounds_ = {low, high};
    initialCenter_ = marks == Marks::Quilt ? worldPoint(anchor.lon, anchor.lat) : controlsBounds_.center();
}

double OverlayBasemap::period() const
{
    return projection_ == OverlayProjection::Geographic ? 360. : 1.;
}

QPointF OverlayBasemap::worldPoint(double lon, double lat) const
{
    if (projection_ == OverlayProjection::Geographic)
        return {lon, -lat};
    const double phi = radians * std::clamp(lat, -mercatorMaxLat, mercatorMaxLat);
    return {(lon + 180.) / 360., .5 - std::asinh(std::tan(phi)) / (2 * pi)};
}

double OverlayBasemap::latitude(double worldY) const
{
    if (projection_ == OverlayProjection::Geographic)
        return std::clamp(-worldY, -90., 90.);
    return std::atan(std::sinh(pi * (1. - 2. * std::clamp(worldY, 0., 1.)))) / radians;
}

double OverlayBasemap::longitude(double worldX) const
{
    return projection_ == OverlayProjection::Geographic ? worldX : worldX * 360. - 180.;
}

QPointF OverlayBasemap::boundedCenter(const QPointF& world) const
{
    if (projection_ == OverlayProjection::Geographic)
        return {std::remainder(world.x(), 360.), std::clamp(world.y(), -90., 90.)};
    return {world.x() - std::floor(world.x()), std::clamp(world.y(), 0., 1.)};
}

double OverlayBasemap::scaleAt(double worldY, int dpi) const
{
    const double phi = radians * std::clamp(latitude(worldY), -89., 89.);
    return (360. / period()) * 111319.49 * std::cos(phi) * dpi / .0254;
}

double OverlayBasemap::initialZoom(const QRectF& plot, double scaleDenominator, int dpi) const
{
    const double requested = scaleAt(initialCenter().y(), dpi) / scaleDenominator;
    if (!fitControls_)
        return requested;
    return std::min({requested, (plot.width() - 60.) / controlsBounds_.width(),
                     (plot.height() - 60.) / controlsBounds_.height()});
}

void OverlayBasemap::paint(QPainter& painter, const QRectF& canvas, const enc::qt::OverlayFrame& frame) const
{
    const auto& plot = frame.screenRect;
    const auto& transform = frame.worldToScreen;
    const auto bounds = transform.inverted().mapRect(plot);
    const double lonStep = gridStep(115. / transform.m11() * 360. / period());
    const double latitudeSpan = latitude(bounds.top()) - latitude(bounds.bottom());
    const double latStep = latitudeSpan > 0 ? gridStep(115. * latitudeSpan / plot.height()) : lonStep;
    const QColor grid("#a6bfbd"), ink("#305355");
    painter.fillRect(canvas, QColor("#e2ebe7"));
    painter.fillRect(plot, QColor("#f3f6ef"));
    for (double x = std::ceil(longitude(bounds.left()) / lonStep) * lonStep; x <= longitude(bounds.right()); x += lonStep) {
        const double px = transform.map(worldPoint(x, 0)).x();
        const double lon = std::remainder(x, 360.);
        painter.setPen(grid);
        painter.drawLine(QPointF(px, plot.top() - 3), QPointF(px, plot.bottom()));
        painter.setPen(ink);
        const int precision = std::max(0, int(-std::floor(std::log10(lonStep))));
        painter.drawText(QRectF(px - 50, 0, 100, plot.top() - 2), Qt::AlignCenter,
                         QString::number(std::abs(lon), 'f', precision) + (lon < 0 ? "°W" : "°E"));
    }
    for (double lat = std::ceil(latitude(bounds.bottom()) / latStep) * latStep; lat <= latitude(bounds.top()); lat += latStep) {
        const double py = transform.map(worldPoint(0, lat)).y();
        painter.setPen(grid);
        painter.drawLine(QPointF(plot.left() - 3, py), QPointF(plot.right(), py));
        painter.save();
        painter.setPen(ink);
        painter.translate(plot.left() * .5, py);
        painter.rotate(-90.);
        const int precision = std::max(0, int(-std::floor(std::log10(latStep))));
        painter.drawText(QRectF(-45, -10, 90, 20), Qt::AlignCenter,
                         QString::number(std::abs(lat), 'f', precision) + (lat >= 0 ? "°N" : "°S"));
        painter.restore();
    }
    for (const auto& control : controls_) {
        const double wrap = std::round((bounds.center().x() - control.world.x()) / period()) * period();
        drawControl(painter, plot, transform.map(control.world + QPointF(wrap, 0)), control.color);
    }
}
