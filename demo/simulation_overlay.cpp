// 在 Qt 逻辑像素中叠画航线、航迹、航点和模拟船位。
#include "simulation_overlay.h"
#include "../sdk/qt/geo_path.h"
#include <enc/gl/chart_base.h>
#include <enc/qt/map_view.h>
#include <QLineF>
#include <QPainter>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace {
constexpr double pi = 3.14159265358979323846;
constexpr auto mercator = enc::qt::OverlayProjection::WebMercator;

// 浅色外沿将航线与海图原有的等深线和文字分开。
void stroke(QPainter& painter, const QPolygonF& line, bool sailed)
{
    if (line.size() < 2) return;
    painter.setPen(QPen(QColor(255, 255, 255, 218), 5.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPolyline(line);
    QPen pen(sailed ? QColor("#00715c") : QColor("#1554b2"), 3.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    if (!sailed) pen.setDashPattern({3, 2.5});
    painter.setPen(pen);
    painter.drawPolyline(line);
}

// 船位靠近航点时让出中心，仍保留航点的编号。
void mark(QPainter& painter, QPointF point, int index, int count, bool nearBoat)
{
    const bool finish = index > 0 && index == count - 1;
    const auto label = !index ? QStringLiteral("起") : finish ? QStringLiteral("终") : QString::number(index);
    const QColor color(finish ? "#a63515" : index ? "#1554b2" : "#103b48");
    if (nearBoat) point.ry() -= 32;
    const double size = std::max(24, painter.fontMetrics().horizontalAdvance(label) + 8);
    const QRectF badge(point.x() - size * .5, point.y() - 12, size, 24);
    painter.setPen(QPen(Qt::white, 2));
    painter.setBrush(color);
    painter.drawRoundedRect(badge, 12, 12);
    painter.drawText(badge, Qt::AlignCenter, label);
}

// 正北向上的图面允许直接按模拟方位顺时针旋转箭头。
void drawBoat(QPainter& painter, QPointF point, double bearing)
{
    painter.save();
    painter.translate(point);
    painter.rotate(bearing);
    painter.setPen(QPen(QColor("#103b48"), 1.5));
    painter.setBrush(QColor(255, 255, 255, 190));
    painter.drawEllipse(QPointF(), 16, 16);
    painter.setBrush(QColor("#00d8bc"));
    static const QPointF arrow[] = {{0, -14}, {10, 10}, {0, 6}, {-10, 10}};
    painter.drawPolygon(arrow, 4);
    painter.restore();
}
} // namespace

SimulationOverlay::SimulationOverlay(enc::qt::MapView* map, QWidget* parent)
    : QWidget(parent), map_(map)
{
    setObjectName("simulationOverlay");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    connect(map_, &enc::qt::MapView::viewportChanged, this, [this] { update(); });
}

enc::GeoPoint SimulationOverlay::coordinateAt(const enc::qt::MapView* map, QPointF screen)
{
    const auto view = map->nativeView();
    const auto pixel = screen * map->devicePixelRatioF();
    const double x = view.centerX + (pixel.x() - view.width * .5) / view.worldPixels;
    const double y = view.centerY + (pixel.y() - view.height * .5) / view.worldPixels;
    return {std::remainder(360 * (x - .5), 360.), std::atan(std::sinh((.5 - y) * 2 * pi)) * 180 / pi};
}

void SimulationOverlay::setRoute(const std::vector<enc::GeoPoint>& points)
{
    path_.clear();
    distances_.clear();
    waypoints_.clear();
    if (!points.empty()) {
        path_ << enc::qt::geo::projectAnchor(points.front(), points.front().lon, mercator);
        distances_.push_back(0);
        waypoints_.push_back(0);
    }
    // 长航段沿核心的球面短弧每十公里以内加一点，近海短段只存端点。
    for (std::size_t i = 1; i < points.size(); ++i) {
        const std::vector<enc::GeoPoint> leg{points[i - 1], points[i]};
        const double length = enc::nav::simulate(leg, 1, 0).totalMeters;
        const double start = distances_.back();
        const int parts = static_cast<int>(std::ceil(length / 10000.));
        for (int part = 1; part <= parts; ++part) {
            const double meters = length * part / parts;
            const auto point = part == parts ? points[i] : enc::nav::simulate(leg, 1, meters * 3600 / 1852).position;
            path_ << enc::qt::geo::projectAnchor(point, path_.last().x(), mercator);
            distances_.push_back(start + meters);
        }
        waypoints_.push_back(path_.size() - 1);
    }
    setSample(std::nullopt);
}

void SimulationOverlay::setSample(const std::optional<enc::nav::Sample>& sample)
{
    sample_ = sample;
    update();
}

void SimulationOverlay::paintEvent(QPaintEvent*)
{
    if (path_.isEmpty()) return;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    auto font = painter.font();
    font.setPixelSize(13);
    font.setBold(true);
    painter.setFont(font);
    const auto view = map_->nativeView();
    const double ratio = map_->devicePixelRatioF();
    const double scale = view.worldPixels / (360 * ratio);
    const QPointF center((view.centerX - .5) * 360, (view.centerY - .5) * 360);
    const QPointF origin = QPointF(view.width, view.height) / (2 * ratio) - center * scale;
    const auto bounds = path_.boundingRect();
    const double span = (width() * .5 + 48) / scale;
    // 航线先连续展开，再按视口决定世界副本，避免跨日期线的段从地图中央穿过。
    const int first = qCeil((center.x() - span - bounds.right()) / 360);
    const int last = qFloor((center.x() + span - bounds.left()) / 360);
    const double sailed = sample_ ? std::max(0., sample_->totalMeters - sample_->remainingMeters) : 0;
    const auto cut = std::upper_bound(distances_.begin(), distances_.end(), sailed);
    const int split = static_cast<int>(cut - distances_.begin());
    for (int copy = first; copy <= last; ++copy) {
        const auto offset = origin + QPointF(copy * 360. * scale, 0);
        const auto screen = [&](QPointF point) { return offset + point * scale; };
        QPolygonF route, trail;
        QPointF boat;
        if (sample_) {
            boat = screen(enc::qt::geo::projectAnchor(sample_->position, path_[split - 1].x(), mercator));
            for (int i = 0; i < split; ++i) trail << screen(path_[i]);
            trail << boat;
            route << boat;
        }
        for (int i = sample_ ? split : 0; i < path_.size(); ++i) route << screen(path_[i]);
        stroke(painter, route, false);
        stroke(painter, trail, true);
        const int count = static_cast<int>(waypoints_.size());
        for (int i = 0; i < count; ++i) {
            const auto point = screen(path_[waypoints_[i]]);
            mark(painter, point, i, count, sample_ && QLineF(point, boat).length() < 28);
        }
        if (sample_) drawBoat(painter, boat, sample_->bearingDegrees);
    }
}
