// 由航线检查报告生成标注。图面绘制和拾取共享同一份屏幕几何。
#include "simulation_overlay.h"
#include "../sdk/qt/geo_path.h"
#include <enc/gl/chart_base.h>
#include <enc/qt/map_view.h>
#include <QLineF>
#include <QPainter>
#include <QRegion>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace {
using enc::nav::RiskLevel;

// 目录级读取错误没有可确定的地理范围，不能用默认的零里程冒充风险位置。
bool hasPosition(const enc::nav::RiskItem& item)
{
    return item.kind != enc::nav::RiskKind::DataError || !item.cellId.empty();
}

// 各级别配合颜色、图形和线型，数据缺口不显示为普通计划航线。
QColor riskColor(RiskLevel level)
{
    if (level == RiskLevel::Danger) return QColor("#be2c1e");
    if (level == RiskLevel::Clear) return QColor("#00865d");
    if (level == RiskLevel::Caution) return QColor("#f6cb30");
    return QColor("#ed7b18");
}

// 同位问题先呈现最高级别。
int priority(RiskLevel level)
{
    if (level == RiskLevel::Danger) return 0;
    if (level == RiskLevel::Unknown) return 1;
    return level == RiskLevel::Caution ? 2 : 3;
}

// 取点在线段上的最近投影，退化为一点的航段也可命中。
bool touches(QPointF point, QPointF a, QPointF b, double radius)
{
    const auto ab = b - a;
    const auto squared = QPointF::dotProduct(ab, ab);
    const auto t = squared > 0 ? std::clamp(QPointF::dotProduct(point - a, ab) / squared, 0., 1.) : 0.;
    const auto delta = point - (a + ab * t);
    return QPointF::dotProduct(delta, delta) <= radius * radius;
}

// 选中项增加独立外环，放大后仍能辨识原级别。
void drawIcon(QPainter& painter, QPointF center, RiskLevel level, bool selected)
{
    painter.save();
    painter.translate(center);
    painter.setBrush(Qt::NoBrush);
    if (selected) {
        painter.setPen(QPen(Qt::white, 4));
        painter.drawEllipse(QPointF(), 15, 15);
        painter.setPen(QPen(QColor("#102b36"), 2));
        painter.drawEllipse(QPointF(), 15, 15);
    }
    painter.setPen(QPen(Qt::white, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(riskColor(level));
    if (level == RiskLevel::Caution) {
        static const QPointF triangle[] = {{0, -14}, {13, 10}, {-13, 10}};
        painter.drawPolygon(triangle, 3);
        painter.translate(0, 1);
    } else if (level == RiskLevel::Unknown) {
        painter.drawRoundedRect(QRectF(-11, -11, 22, 22), 4, 4);
    } else {
        painter.drawEllipse(QPointF(), 12, 12);
    }
    if (level == RiskLevel::Clear) {
        // 直接绘制对勾，不依赖系统字体是否包含此字符。
        static const QPointF check[] = {{-6, 0}, {-2, 4}, {6, -4}};
        painter.setPen(QPen(Qt::white, 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(check, 3);
    } else {
        if (level != RiskLevel::Danger) painter.setPen(QColor("#102b36"));
        painter.drawText(QRectF(-10, -10, 20, 20), Qt::AlignCenter,
                         level == RiskLevel::Unknown ? QStringLiteral("?") : QStringLiteral("!"));
    }
    painter.restore();
}
} // namespace

// 更换报告时一起清空选择和屏幕缓存，取消或失败不展示部分结果。
void SimulationOverlay::setReport(std::shared_ptr<const enc::nav::RiskReport> report)
{
    report_ = report && !report->cancelled && report->error.empty() ? std::move(report) : nullptr;
    selectedRisk_ = -1;
    if (!conflict_) rebuildRiskAreas();
    riskShapes_.reset();
    update();
}

// 优先排布选中项，列表可逐个查看挤在同一位置的标记。
void SimulationOverlay::selectRisk(int index)
{
    if (!report_ || index < 0 || index >= static_cast<int>(report_->items.size())) index = -1;
    if (selectedRisk_ == index) return;
    selectedRisk_ = index;
    if (!conflict_) rebuildRiskAreas();
    riskShapes_.reset();
    update();
}

// 复算只途经指定点，原稿可能含旧自动转向点。两份结果分开保存，失败标记不进入报告拾取。
void SimulationOverlay::setConflict(const enc::nav::RiskItem* item)
{
    if (!item && !conflict_) return;
    if (item) conflict_ = *item;
    else conflict_.reset();
    rebuildRiskAreas();
    update();
}

// 当前只展示一条记录的原始海图面，未选择时保留沿线标记。
const enc::nav::RiskItem* SimulationOverlay::activeRisk() const
{
    if (conflict_) return &*conflict_;
    return selectedRisk_ >= 0 ? &report_->items[selectedRisk_] : nullptr;
}

// 海图工具会将内外环展开到同一日期线副本，逐面保存奇偶填充，避免不同面相交时抵消。
void SimulationOverlay::rebuildRiskAreas()
{
    riskAreas_.clear();
    const auto* item = activeRisk();
    if (!item || !item->areas) return;
    for (const auto& area : *item->areas) {
        auto path = enc::qt::geo::projectPolygon(area, enc::qt::OverlayProjection::WebMercator);
        if (!path.isEmpty()) riskAreas_.push_back(std::move(path));
    }
}

// 原始边界压在航线下方，半透明填充保留底图、内洞和浅水区的可读性。
void SimulationOverlay::drawRiskAreas(QPainter& painter) const
{
    if (riskAreas_.empty()) return;
    const auto color = riskColor(activeRisk()->level);
    auto fill = color;
    fill.setAlpha(57);
    const auto viewport = QRectF(rect()).adjusted(-3, -3, 3, 3);
    painter.save();
    for (const auto& area : riskAreas_) {
        const auto bounds = area.controlPointRect();
        for (const auto& screen : projections(bounds)) {
            if (!viewport.intersects(screen.mapRect(bounds))) continue;
            const auto outline = screen.map(area);
            painter.fillPath(outline, fill);
            painter.strokePath(outline, QPen(QColor(255, 255, 255, 211), 4.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.strokePath(outline, QPen(color, 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        }
    }
    painter.restore();
}

// 仅在两端做里程插值，内部保留全部转折和跨日期线展开后的经度。
QPolygonF SimulationOverlay::subPath(double from, double to) const
{
    const auto locate = [&](double meters) {
        const auto end = std::upper_bound(distances_.begin(), distances_.end(), meters);
        return std::clamp(static_cast<int>(end - distances_.begin()), 1, path_.size() - 1);
    };
    const auto interpolate = [&](int i, double meters) {
        const double f = (meters - distances_[i - 1]) / (distances_[i] - distances_[i - 1]);
        return path_[i - 1] + (path_[i] - path_[i - 1]) * std::clamp(f, 0., 1.);
    };
    const int first = locate(from), last = locate(to);
    QPolygonF line;
    line << interpolate(first, from);
    for (int i = first; i < last; ++i) line << path_[i];
    if (to > from) line << interpolate(last, to);
    return line;
}

// 更换相机或报告时计算可见副本，避免船位每一帧都触发标注排布。
const std::vector<SimulationOverlay::RiskShape>& SimulationOverlay::riskShapes() const
{
    if (riskShapes_) return *riskShapes_;
    auto& shapes = riskShapes_.emplace();
    if (!report_ || report_->items.empty() || path_.size() < 2) return shapes;

    const auto copies = projections();
    const auto area = QRectF(rect()).adjusted(-18, -18, 18, 18);
    QRegion occupied;
    const auto reserve = [&](QPointF center, int radius) {
        occupied += QRect(center.toPoint() - QPoint(radius, radius), QSize(2 * radius + 1, 2 * radius + 1));
    };
    for (const auto& screen : copies) {
        for (const auto& waypoint : waypoints_) {
            const auto anchor = screen.map(path_[waypoint.pathIndex]);
            if (!area.adjusted(-48,-48,48,48).contains(anchor)) continue;
            reserve(anchor, 20);
            reserve(anchor + waypoint.labelOffset, 30);
        }
    }
    for (int index = 0; index < static_cast<int>(report_->items.size()); ++index) {
        const auto& item = report_->items[index];
        if (!hasPosition(item)) continue;
        const auto section = subPath(item.fromMeters, item.toMeters);
        const auto anchor = enc::qt::geo::projectAnchor(item.position, section.first().x(),
                                                        enc::qt::OverlayProjection::WebMercator);
        // 物标按投影点所在的世界副本展开，跨日期线的细引线不会穿过整幅图。
        const auto feature = item.featurePosition
            ? enc::qt::geo::projectAnchor(*item.featurePosition, anchor.x(), enc::qt::OverlayProjection::WebMercator)
            : anchor;
        for (const auto& screen : copies) {
            const auto point = screen.map(anchor);
            const auto object = screen.map(feature);
            if (!area.intersects(QRectF(point, object).normalized().adjusted(-1,-1,1,1)) &&
                !area.intersects(screen.mapRect(section.boundingRect()).adjusted(-1,-1,1,1))) continue;
            shapes.push_back({index, item.level, screen.map(section), point, std::nullopt, std::nullopt});
            if (item.featurePosition) {
                shapes.back().feature = object;
                if (area.contains(object)) reserve(object, 21);
            }
        }
    }
    // 保留相同级别的航程顺序。图标冲突时仍可点选各自的线段和实心点。
    std::stable_sort(shapes.begin(), shapes.end(), [](const RiskShape& a, const RiskShape& b) {
        return priority(a.level) < priority(b.level);
    });
    const auto inner = QRectF(rect()).adjusted(17, 17, -17, -17);
    const auto place = [&](RiskShape& shape) {
        const auto origin = shape.feature.value_or(shape.anchor);
        if (!area.contains(origin)) return;
        const auto leg = report_->items[shape.index].leg;
        if (leg >= waypoints_.size() - 1) return;
        const QLineF line(path_[waypoints_[leg].pathIndex], path_[waypoints_[leg + 1].pathIndex]);
        auto normal = line.isNull() ? QPointF(0, -1) : line.normalVector().unitVector().p2() - line.p1();
        // 点状风险尽量将图标放在实位外侧，不遮挡物标和投影点之间的关系。
        if (QPointF::dotProduct(normal, origin - shape.anchor) < 0) normal = -normal;
        for (double offset : {32., -32., 0.}) {
            const auto pos = origin + normal * offset;
            if (shape.feature && QLineF(pos, shape.anchor).length() < 21) continue;
            if (!inner.contains(pos) || occupied.contains(pos.toPoint())) continue;
            shape.icon = pos;
            reserve(pos, 32);
            break;
        }
    };
    for (auto& shape : shapes) if (shape.index == selectedRisk_) place(shape);
    for (auto& shape : shapes) if (shape.index != selectedRisk_) place(shape);
    return shapes;
}

// 区间覆盖计划航线和航迹，危险实线优先于待核实点线、注意虚线和已核对段。
void SimulationOverlay::drawRisks(QPainter& painter) const
{
    const auto& shapes = riskShapes();
    if (shapes.empty()) return;
    painter.save();
    painter.setBrush(Qt::NoBrush);
    for (const auto& shape : shapes) {
        if (shape.index != selectedRisk_) continue;
        painter.setPen(QPen(QColor("#102b36"), 12, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(shape.line);
        painter.setPen(QPen(Qt::white, 9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(shape.line);
    }
    for (auto it = shapes.rbegin(); it != shapes.rend(); ++it) {
        QPen pen(riskColor(it->level), 5.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        if (it->level == RiskLevel::Caution) pen.setDashPattern({2., 1.6});
        if (it->level == RiskLevel::Unknown) pen.setDashPattern({.2, 1.6});
        painter.setPen(pen);
        painter.drawPolyline(it->line);
    }
    for (auto it = shapes.rbegin(); it != shapes.rend(); ++it) {
        const auto color = riskColor(it->level);
        const auto object = it->feature.value_or(it->anchor);
        if (it->feature) {
            painter.setPen(QPen(QColor(255,255,255,185), 3));
            painter.drawLine(it->anchor, object);
            painter.setPen(QPen(color, 1.5, Qt::DashLine));
            painter.drawLine(it->anchor, object);
        }
        if (it->icon) {
            painter.setPen(QPen(Qt::white, 3.5));
            painter.drawLine(object, *it->icon);
            painter.setPen(QPen(color, 1.8));
            painter.drawLine(object, *it->icon);
        }
        painter.setPen(QPen(Qt::white, 1.5));
        painter.setBrush(color);
        const double radius = it->feature ? 3 : 4;
        painter.drawEllipse(it->anchor, radius, radius);
        if (it->feature) {
            // 实位空心圈露出底图符号，与航线上的实心投影点相区别。
            const double r = it->index == selectedRisk_ ? 9 : 7;
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(Qt::white, 4));
            painter.drawEllipse(object, r, r);
            painter.setPen(QPen(color, 2));
            painter.drawEllipse(object, r, r);
        }
    }
    painter.setBrush(Qt::NoBrush);
    for (const auto& shape : shapes)
        if (shape.icon) drawIcon(painter, *shape.icon, shape.level, shape.index == selectedRisk_);
    painter.restore();
}

// 失败位置保留醒目空心环。图标优先避开航点与标签，拥挤时仍能看清实际受阻点。
void SimulationOverlay::drawConflict(QPainter& painter) const
{
    const auto anchor = enc::qt::geo::projectAnchor(conflict_->position, 0, enc::qt::OverlayProjection::WebMercator);
    const auto color = riskColor(conflict_->level);
    const auto free = visibleMap().adjusted(20, 20, -20, -20);
    QRegion occupied;
    for (const auto& screen : projections()) {
        for (const auto& waypoint : waypoints_) {
            const auto point = screen.map(path_[waypoint.pathIndex]);
            if (!QRectF(rect()).adjusted(-60, -60, 60, 60).contains(point)) continue;
            occupied += QRect(point.toPoint() - QPoint(23,23), QSize(47,47));
            occupied += QRect((point + waypoint.labelOffset).toPoint() - QPoint(34,30), QSize(69,61));
        }
    }
    painter.save();
    for (const auto& screen : projections(QRectF(anchor, anchor))) {
        const auto point = screen.map(anchor);
        if (!QRectF(rect()).adjusted(-16,-16,16,16).contains(point)) continue;
        static const QPointF offsets[] = {{-43,0},{43,0},{0,-43},{0,43},{-34,-34},{34,-34},{-34,34},{34,34}};
        for (const auto& offset : offsets) {
            const auto icon = point + offset;
            if (!free.contains(icon) || occupied.contains(icon.toPoint())) continue;
            const auto start = point + offset * (13. / QLineF(point, icon).length());
            painter.setPen(QPen(Qt::white, 4));
            painter.drawLine(start, icon);
            painter.setPen(QPen(color, 2));
            painter.drawLine(start, icon);
            drawIcon(painter, icon, conflict_->level, true);
            break;
        }
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(Qt::white, 6));
        painter.drawEllipse(point, 13, 13);
        painter.setPen(QPen(color, 3.5));
        painter.drawEllipse(point, 13, 13);
    }
    painter.restore();
}

// 标记优先于航段，点选容差采用逻辑像素。
int SimulationOverlay::riskAt(QPointF screen) const
{
    if (dragged_ || conflict_) return -1;
    const auto& shapes = riskShapes();
    for (const auto& shape : shapes)
        if (shape.icon && QLineF(*shape.icon, screen).length() <= 16) return shape.index;
    // 点测深与浅水区会重合。两端的精确标记应能直接选中对应点状记录。
    for (const auto& shape : shapes)
        if (shape.feature && (QLineF(*shape.feature, screen).length() <= 10 ||
                             QLineF(shape.anchor, screen).length() <= 7)) return shape.index;
    for (const auto& shape : shapes) {
        if (QLineF(shape.anchor, screen).length() <= 10) return shape.index;
        for (int i = 1; i < shape.line.size(); ++i)
            if (touches(screen, shape.line[i - 1], shape.line[i], 8)) return shape.index;
    }
    return -1;
}

// 浮层共用地图原点。定位和失败标记均给右侧面板、底部工具栏留白。
QRectF SimulationOverlay::visibleMap() const
{
    QRectF visible(rect());
    if (const auto* workspace = parentWidget()) {
        const auto* results = workspace->findChild<QWidget*>("routeCheckPanel");
        const auto* controls = workspace->findChild<QWidget*>("simulationPanel");
        if (results && results->isVisible() && results->x() > 90) visible.setRight(results->x());
        if (controls && controls->isVisible() && controls->y() > 90) visible.setBottom(controls->y());
    }
    return visible;
}

// 显式定位才移动相机。冲突高亮期间不响应旧报告的定位。
void SimulationOverlay::focusRisk(int index)
{
    if (conflict_) return;
    selectRisk(index);
    const auto* item = activeRisk();
    if (item && hasPosition(*item)) focusPosition(item->position, item->featurePosition);
}

// 以受阻点本身为中心，不因限制区范围很大而把用户缩回全图。
void SimulationOverlay::focusConflict()
{
    if (conflict_) focusPosition(conflict_->position, std::nullopt);
}

// 仅在实位和投影点放不进剩余可用区域时缩小图面。
void SimulationOverlay::focusPosition(enc::GeoPoint position, std::optional<enc::GeoPoint> feature)
{
    const auto visible = visibleMap();
    const auto view = map_->nativeView();
    if (!(view.worldPixels > 0)) return;
    auto center = enc::qt::geo::projectAnchor(position, 0, enc::qt::OverlayProjection::WebMercator);
    const auto ratio = map_->devicePixelRatioF();
    double zoomOut = 1.;
    if (feature) {
        const auto object = enc::qt::geo::projectAnchor(*feature, center.x(),
                                                       enc::qt::OverlayProjection::WebMercator);
        const auto size = (object - center) * (view.worldPixels / (360. * ratio));
        zoomOut = std::max({1., std::abs(size.x()) / std::max(60., visible.width() - 104.),
                                std::abs(size.y()) / std::max(60., visible.height() - 104.)});
        center = (center + object) * .5;
    }
    const double pixels = view.worldPixels / zoomOut;
    const auto shift = QPointF(std::floor(view.width * .5), std::floor(view.height * .5))
                       - visible.center() * ratio;
    const auto point = center + shift * (360. / pixels);
    const double lat = qRadiansToDegrees(std::atan(std::sinh(-qDegreesToRadians(point.y()))));
    map_->setNativeViewPixels({std::remainder(point.x(), 360.), lat}, pixels, view.scaleDenominator * zoomOut);
}
