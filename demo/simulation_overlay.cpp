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

// 优先把标签放在标位上方。只用相邻航段选方向，给经过标位的船留出空间。
QPointF labelOffset(const QPolygonF& path, int index)
{
    const auto direction = [&](int neighbor) {
        if (neighbor < 0 || neighbor >= path.size()) return QPointF();
        const QLineF leg(path[index], path[neighbor]);
        return leg.isNull() ? QPointF() : leg.unitVector().p2() - leg.p1();
    };
    const auto before = direction(index - 1);
    const auto after = direction(index + 1);
    // 半径约 34，沿航段投影不超过 14 时，标签中心与该航段至少相隔 30 个逻辑像素。
    static const QPointF offsets[] = {{0,-34}, {34,0}, {-34,0}, {0,34},
                                      {24,-24}, {-24,-24}, {24,24}, {-24,24}};
    for (auto offset : offsets) {
        if (QPointF::dotProduct(offset, before) <= 14 && QPointF::dotProduct(offset, after) <= 14)
            return offset;
    }
    return offsets[0];
}

// 小圆点始终位于实际航点，短引线连接固定标签，船从标位上方通过。
void mark(QPainter& painter, QPointF point, QPointF offset, int index, int count)
{
    const bool finish = index > 0 && index == count - 1;
    const auto label = !index ? QStringLiteral("起") : finish ? QStringLiteral("终") : QString::number(index);
    const QColor color(finish ? "#a63515" : index ? "#1554b2" : "#103b48");
    const auto center = point + offset;
    painter.setPen(QPen(Qt::white, 4));
    painter.drawLine(point, center);
    painter.setPen(QPen(color, 2));
    painter.drawLine(point, center);
    const double size = std::max(24, painter.fontMetrics().horizontalAdvance(label) + 8);
    const QRectF badge(center.x() - size * .5, center.y() - 12, size, 24);
    painter.setPen(QPen(Qt::white, 2));
    painter.setBrush(color);
    painter.drawEllipse(point, 4, 4);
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
    connect(map_, &enc::qt::MapView::viewportChanged, this, [this] {
        riskShapes_.reset();
        update();
    });
}

enc::GeoPoint SimulationOverlay::coordinateAt(const enc::qt::MapView* map, QPointF screen)
{
    const auto view = map->nativeView();
    const auto pixel = screen * map->devicePixelRatioF();
    const double x = view.centerX + (pixel.x() - view.width * .5) / view.worldPixels;
    const double y = view.centerY + (pixel.y() - view.height * .5) / view.worldPixels;
    return {std::remainder(360 * (x - .5), 360.), std::atan(std::sinh((.5 - y) * 2 * pi)) * 180 / pi};
}

// 只有正式换线才撤下原检查报告和规划失败标记。
void SimulationOverlay::setRoute(const std::vector<enc::GeoPoint>& points)
{
    conflict_.reset();
    setReport(nullptr);
    previewDrag(points,std::nullopt);
}

// 拖动过程中冻结已有标签方向，让抓住的标签始终跟随指针。松开后再按新航段避让。
void SimulationOverlay::previewDrag(const enc::Ring& points,std::optional<std::size_t> active)
{
    const auto previous=std::move(waypoints_);
    dragged_=active;
    riskShapes_.reset();
    path_.clear();
    distances_.clear();
    waypoints_.clear();
    if (!points.empty()) {
        path_ << enc::qt::geo::projectAnchor(points.front(), points.front().lon, mercator);
        distances_.push_back(0);
        waypoints_.push_back({0, {}});
    }
    // 沿模拟器球面短弧细分，缩小长航段风险区间与实际船位的投影误差。
    for (std::size_t i = 1; i < points.size(); ++i) {
        const std::vector<enc::GeoPoint> leg{points[i - 1], points[i]};
        const double length = enc::nav::simulate(leg, 1, 0).totalMeters;
        const double start = distances_.back();
        const int parts = static_cast<int>(std::ceil(length / 1000.));
        for (int part = 1; part <= parts; ++part) {
            const double meters = length * part / parts;
            const auto point = part == parts ? points[i] : enc::nav::simulate(leg, 1, meters * 3600 / 1852).position;
            path_ << enc::qt::geo::projectAnchor(point, path_.last().x(), mercator);
            distances_.push_back(start + meters);
        }
        waypoints_.push_back({path_.size() - 1, {}});
    }
    const bool inserted=active && previous.size()+1==waypoints_.size();
    for (std::size_t i=0;i<waypoints_.size();++i) {
        auto& point=waypoints_[i];
        if (active && previous.size()==waypoints_.size()) point.labelOffset=previous[i].labelOffset;
        else if (inserted && i!=*active) point.labelOffset=previous[i>*active?i-1:i].labelOffset;
        else point.labelOffset=labelOffset(path_,point.pathIndex);
    }
    rebuildCorridor();
    setSample(std::nullopt);
}

// 输入的是单侧实距。亚像素宽度按实际比例绘制，不人为设定最小线宽。
void SimulationOverlay::setCorridor(double meters)
{
    const double value = std::isfinite(meters) && meters > 0 ? meters : 0;
    if (value == corridorMeters_) return;
    corridorMeters_ = value;
    rebuildCorridor();
    riskShapes_.reset();
    update();
}

// 墨卡托在当地的放大倍率为 1/cos(纬度)，即 cosh(投影纵坐标的弧度值)。
// 同向闭合面按非零绕数填色，转角、折返和自交处不会叠加透明度。
void SimulationOverlay::rebuildCorridor()
{
    corridor_ = QPainterPath();
    if (corridorMeters_ <= 0 || waypoints_.size() < 2) return;
    corridor_.setFillRule(Qt::WindingFill);
    const auto radius = [&](int i) {
        return corridorMeters_ * 180. / (6371008.8 * pi) * std::cosh(path_[i].y() * pi / 180.);
    };
    for (const auto& waypoint : waypoints_) {
        const double r = radius(waypoint.pathIndex);
        corridor_.addEllipse(path_[waypoint.pathIndex], r, r);
    }
    for (std::size_t leg = 1; leg < waypoints_.size(); ++leg) {
        const int first = waypoints_[leg - 1].pathIndex, last = waypoints_[leg].pathIndex;
        QPolygonF band(2 * (last - first + 1));
        for (int i = first; i <= last; ++i) {
            const QLineF tangent(path_[std::max(i - 1, first)], path_[std::min(i + 1, last)]);
            const auto normal = tangent.isNull() ? QPointF() :
                (tangent.normalVector().unitVector().p2() - tangent.p1()) * radius(i);
            band[i - first] = path_[i] + normal;
            band[band.size() - 1 - (i - first)] = path_[i] - normal;
        }
        corridor_.addPolygon(band);
        corridor_.closeSubpath();
    }
}

void SimulationOverlay::setSample(const std::optional<enc::nav::Sample>& sample)
{
    sample_ = sample;
    update();
}

// 船位、航迹、标注与离线检查结果共用相同的投影和世界副本。
std::vector<QTransform> SimulationOverlay::projections() const
{
    return projections(corridor_.isEmpty() ? path_.boundingRect() : corridor_.controlPointRect());
}

// 选中的限制面可能比航线大。独立取各自的可见副本，平移到航线以外仍能看到边界。
std::vector<QTransform> SimulationOverlay::projections(const QRectF& bounds) const
{
    const auto view = map_->nativeView();
    if (!(view.worldPixels > 0)) return {};
    const double ratio = map_->devicePixelRatioF();
    const double scale = view.worldPixels / (360 * ratio);
    const QPointF center((view.centerX - .5) * 360, (view.centerY - .5) * 360);
    const QPointF origin = QPointF(view.width, view.height) / (2 * ratio) - center * scale;
    const double span = (width() * .5 + 48) / scale;
    // 航线先连续展开，再按视口决定世界副本，避免跨日期线的段从地图中央穿过。
    const int first = qCeil((center.x() - span - bounds.right()) / 360);
    const int last = qFloor((center.x() + span - bounds.left()) / 360);
    std::vector<QTransform> copies;
    for (int copy = first; copy <= last; ++copy)
        copies.emplace_back(scale, 0, 0, scale, origin.x() + copy * 360. * scale, origin.y());
    return copies;
}

// 取景使用展开日期线后的世界坐标。屏幕空间不足时仍可手动平移和缩放。
void SimulationOverlay::fitRoute()
{
    if (path_.size()<2) return;
    auto view=map_->nativeView();
    if (!(view.worldPixels>0)) return;
    const auto bounds=corridor_.isEmpty()?path_.boundingRect():corridor_.controlPointRect();
    QRectF area(rect());
    const auto* sheet=parentWidget()->findChild<QWidget*>("routeCheckPanel");
    const auto* panel=parentWidget()->findChild<QWidget*>("simulationPanel");
    if (sheet && sheet->isVisible() && sheet->x()>220) area.setRight(sheet->x());
    if (panel && panel->isVisible()) area.setBottom(panel->y());
    if (area.width()<150 || area.height()<50) return;
    // 常规窗口两端各留 61 像素。小窗按标签方向留边，优先保证实际航点和短引线可见。
    if (area.height()<210) {
        double top=15.,bottom=15.;
        for (const auto& point:waypoints_) {
            top=std::max(top,15.-point.labelOffset.y());
            bottom=std::max(bottom,15.+point.labelOffset.y());
        }
        const double factor=std::min(1.,(area.height()-28.)/(top+bottom));
        area.adjust(0,top*factor,0,-bottom*factor);
    } else area.adjust(0,61,0,-61);
    const auto ratio=map_->devicePixelRatioF();
    const auto pixels=360.*ratio*std::min((area.width()-122.)/std::max(.0001,bounds.width()),
                                        area.height()/std::max(.0001,bounds.height()));
    const auto shift=QPointF(view.width*.5,view.height*.5)-area.center()*ratio;
    const auto center=bounds.center()+shift*(360./pixels);
    const auto lat=std::atan(std::sinh(-center.y()*pi/180.))*180./pi;
    map_->setNativeViewPixels({std::remainder(center.x(),360.),lat},pixels,
                              view.scaleDenominator*view.worldPixels/pixels);
}

// 选中环和菜单同步出现，帮助区分紧邻的多个航点。
void SimulationOverlay::selectPoint(std::optional<std::size_t> index)
{
    selectedPoint_=index;
    update();
}

// 按播放进度绘制计划航线、已走航迹和固定航点标记。
void SimulationOverlay::paintEvent(QPaintEvent*)
{
    if (path_.isEmpty()) return;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    auto font = painter.font();
    font.setPixelSize(13);
    font.setBold(true);
    painter.setFont(font);
    const auto copies = projections();
    if (!dragged_) drawRiskAreas(painter);
    if (!corridor_.isEmpty()) {
        for (const auto& screen : copies)
            painter.fillPath(screen.map(corridor_), QColor(0, 75, 176, 35));
    }
    const double sailed = sample_ ? std::max(0., sample_->totalMeters - sample_->remainingMeters) : 0;
    const auto cut = std::upper_bound(distances_.begin(), distances_.end(), sailed);
    const int split = static_cast<int>(cut - distances_.begin());
    const auto boat = sample_ ? enc::qt::geo::projectAnchor(sample_->position, path_[split - 1].x(), mercator) : QPointF();
    for (const auto& screen : copies) {
        QPolygonF route, trail;
        if (sample_) {
            for (int i = 0; i < split; ++i) trail << screen.map(path_[i]);
            trail << screen.map(boat);
            route << screen.map(boat);
        }
        for (int i = sample_ ? split : 0; i < path_.size(); ++i) route << screen.map(path_[i]);
        stroke(painter, route, false);
        stroke(painter, trail, true);
    }
    if (!dragged_) {
        if (conflict_) drawConflict(painter);
        else drawRisks(painter);
    }
    for (const auto& screen : copies) {
        const int count = static_cast<int>(waypoints_.size());
        for (int i = 0; i < count; ++i) {
            const auto& point = waypoints_[i];
            const auto anchor=screen.map(path_[point.pathIndex]);
            if (dragged_==std::size_t(i) || selectedPoint_==std::size_t(i)) {
                painter.setPen(QPen(QColor("#07495c"),2));
                painter.setBrush(QColor(136,232,202,165));
                painter.drawEllipse(anchor,12,12);
            }
            mark(painter,anchor,point.labelOffset,i,count);
        }
        if (sample_) drawBoat(painter, screen.map(boat), sample_->bearingDegrees);
    }
}
