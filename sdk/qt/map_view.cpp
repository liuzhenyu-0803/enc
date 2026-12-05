// 海图单元覆盖多边形的投影、显示和选取。
#include <enc/qt/map_view.h>
#include <enc/catalog.h>
#include "day_portrayal.h"
#include "geo_path.h"

#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace {
using enc::qt::geo::alignTo;
using enc::qt::geo::projectPolygon;
using enc::qt::geo::period;
constexpr double maxZoom = 10000000.0;

// 合并有效覆盖多边形，再扣除与之相交的无数据区及其跨日界线副本。
QPainterPath coveragePath(const enc::Cell& cell)
{
    QPainterPath path;
    for (const auto& polygon : cell.coverage) {
        QPainterPath part = projectPolygon(polygon);
        if (path.isEmpty())
            path = part;
        else
            path = path.united(alignTo(part, path.boundingRect().center().x()));
    }
    for (const auto& excluded : cell.exclusions) {
        const auto mask = alignTo(projectPolygon(excluded), path.boundingRect().center().x());
        for (int copy = -1; copy <= 1; ++copy) {
            const auto shifted = mask.translated(copy * period, 0);
            if (path.boundingRect().intersects(shifted.boundingRect()))
                path = path.subtracted(shifted);
        }
    }
    return path;
}

// 在经度圆上寻找最长空隙，截取它的补集作目录视野，避免跨日界线时缩到全球。
QRectF catalogBounds(const std::vector<QPainterPath>& paths)
{
    std::vector<std::pair<double, double>> spans;
    double north = 90, south = -90;
    for (const auto& path : paths) {
        const QRectF box = path.boundingRect();
        if (box.isEmpty())
            continue;
        north = std::min(north, box.top());
        south = std::max(south, box.bottom());
        double start = std::fmod(box.left(), period);
        if (start < 0)
            start += period;
        const double end = start + std::min(box.width(), period);
        spans.emplace_back(start, std::min(end, period));
        if (end > period)
            spans.emplace_back(0, end - period);
    }
    if (spans.empty())
        return {};
    std::sort(spans.begin(), spans.end());
    double gap = 0, left = 0, right = spans.front().second;
    for (const auto& span : spans) {
        if (span.first - right > gap) {
            gap = span.first - right;
            left = span.first;
        }
        right = std::max(right, span.second);
    }
    const double wrappedGap = spans.front().first + period - right;
    if (wrappedGap > gap) {
        gap = wrappedGap;
        left = spans.front().first;
    }
    return QRectF(left, north, period - gap, south - north);
}

// 在地图上用经纬度网格给真实覆盖边界提供位置参照。
void drawGraticule(QPainter& painter, const QTransform& transform, const QRectF& viewport)
{
    const QRectF area = transform.inverted().mapRect(viewport);
    const double target = 110.0 / transform.m11();
    const double magnitude = std::pow(10.0, std::floor(std::log10(target)));
    const double ratio = target / magnitude;
    const double step = magnitude * (ratio < 2 ? 2 : ratio < 5 ? 5 : 10);
    const int precision = std::max(0, static_cast<int>(-std::floor(std::log10(step))));
    painter.setPen(QColor("#c4d6da"));
    for (double x = std::ceil(area.left() / step) * step; x <= area.right(); x += step) {
        const double px = transform.map(QPointF(x, 0)).x();
        painter.drawLine(QPointF(px, 0), QPointF(px, viewport.height()));
        painter.save();
        painter.setPen(QColor("#476970"));
        const double longitude = std::remainder(x, period);
        painter.drawText(QPointF(px + 4, 16), QString::number(std::abs(longitude), 'f', precision) +
                         (longitude < 0 ? QStringLiteral("°W") : QStringLiteral("°E")));
        painter.restore();
    }
    const double top = std::max(-90.0, area.top());
    const double bottom = std::min(90.0, area.bottom());
    for (double y = std::ceil(top / step) * step; y <= bottom; y += step) {
        const double py = transform.map(QPointF(0, y)).y();
        painter.drawLine(QPointF(0, py), QPointF(viewport.width(), py));
        painter.save();
        painter.setPen(QColor("#476970"));
        painter.drawText(QPointF(5, py - 3), QString::number(std::abs(y), 'f', precision) +
                         (y > 0 ? QStringLiteral("°S") : QStringLiteral("°N")));
        painter.restore();
    }
}

// 保持 Qt 5 和 Qt 6 鼠标事件位置的浮点精度。
QPointF mousePosition(const QMouseEvent* event)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return event->position();
#else
    return event->localPos();
#endif
}
} // namespace

namespace enc::qt {

MapView::MapView(QWidget* parent) : QWidget(parent)
{
    setMinimumSize(240, 180);
    setCursor(Qt::OpenHandCursor);
    setAttribute(Qt::WA_OpaquePaintEvent);
}

// 绘制缓存独立于解码结果，目录变化或清除时立刻释放。
MapView::~MapView() = default;

void MapView::setDayChart(int cellIndex, const enc::DayChart* chart)
{
    dayChart_.reset();
    dayIndex_ = -1;
    if (chart && cellIndex >= 0 && static_cast<std::size_t>(cellIndex) < paths_.size()
        && !paths_[cellIndex].isEmpty()) {
        const double longitude = paths_[cellIndex].boundingRect().center().x();
        dayChart_ = std::make_unique<DayPortrayal>(*chart, longitude);
        dayIndex_ = cellIndex;
    }
    update();
}

void MapView::setCatalog(const enc::Catalog* catalog, bool keepManualView)
{
    dayChart_.reset();
    dayIndex_ = -1;
    paths_.clear();
    drawOrder_.clear();
    selected_ = -1;
    if (catalog) {
        paths_.reserve(catalog->cells.size());
        for (const auto& cell : catalog->cells)
            paths_.push_back(coveragePath(cell));
        drawOrder_.resize(paths_.size());
        std::iota(drawOrder_.begin(), drawOrder_.end(), 0);
        // 详细单元最后绘制；命中测试按相反次序查询。
        std::stable_sort(drawOrder_.begin(), drawOrder_.end(), [catalog](int left, int right) {
            return catalog->cells[left].scale > catalog->cells[right].scale;
        });
    }
    catalogBounds_ = catalogBounds(paths_);
    awaitingFirstFrame_ = !catalogBounds_.isEmpty();
    if (keepManualView && !autoFit_) {
        fitIndex_ = -1;
        update();
    } else {
        fitAll();
    }
}

void MapView::focusCell(int index, bool keepManualView)
{
    if (index < 0) {
        selected_ = -1;
        update();
        return;
    }
    if (static_cast<std::size_t>(index) >= paths_.size())
        return;
    selected_ = index;
    fitIndex_ = index;
    if (keepManualView && !autoFit_)
        update();
    else
        fitBounds(paths_[index].boundingRect());
}

void MapView::fitAll()
{
    fitIndex_ = -1;
    fitBounds(catalogBounds_.isEmpty() ? QRectF(-180, -90, 360, 180) : catalogBounds_);
}

void MapView::fitBounds(const QRectF& bounds)
{
    if (bounds.isEmpty())
        return;
    autoFit_ = true;
    center_ = bounds.center();
    pixelsPerDegree_ = std::min(maxZoom, 0.9 * std::min(width() / bounds.width(),
                                                        height() / bounds.height()));
    update();
}

QTransform MapView::mapTransform() const
{
    QTransform transform;
    transform.translate(width() * 0.5, height() * 0.5);
    transform.scale(pixelsPerDegree_, pixelsPerDegree_);
    transform.translate(-center_.x(), -center_.y());
    return transform;
}

int MapView::pickCell(const QPointF& screen) const
{
    const QPointF world = mapTransform().inverted().map(screen);
    const auto contains = [&world](const QPainterPath& path) {
        const QRectF box = path.boundingRect();
        const int first = static_cast<int>(std::ceil((world.x() - box.right()) / period));
        const int last = static_cast<int>(std::floor((world.x() - box.left()) / period));
        for (int copy = first; copy <= last; ++copy) {
            const QPointF point(world.x() - copy * period, world.y());
            if (box.contains(point) && path.contains(point))
                return true;
        }
        return false;
    };
    // 当前日间单元置于概览之上，查询时保持相同的可见优先级。
    if (dayIndex_ >= 0 && contains(paths_[dayIndex_]))
        return dayIndex_;
    for (auto it = drawOrder_.rbegin(); it != drawOrder_.rend(); ++it) {
        if (contains(paths_[*it]))
            return *it;
    }
    return -1;
}

void MapView::paintEvent(QPaintEvent*)
{
    const QTransform transform = mapTransform();
    const QRectF area = transform.inverted().mapRect(QRectF(rect()).adjusted(-2, -2, 2, 2));
    bool drewCoverage = false;
    QPainter painter(this);
    painter.fillRect(rect(), QColor("#edf4f5"));
    drawGraticule(painter, transform, rect());
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setTransform(transform);
    for (int index : drawOrder_) {
        if (index == dayIndex_)
            continue;
        const auto& path = paths_[index];
        const QRectF box = path.boundingRect();
        if (box.isEmpty() || area.top() > box.bottom() || area.bottom() < box.top())
            continue;
        const bool active = index == selected_;
        QPen pen(active ? QColor("#9d520c") : QColor("#266478"));
        pen.setCosmetic(true);
        pen.setWidthF(active ? 2.4 : 1.25);
        painter.setPen(pen);
        painter.setBrush(active ? QColor(228, 152, 69, 86) : QColor(62, 149, 151, 55));
        const int first = static_cast<int>(std::ceil((area.left() - box.right()) / period));
        const int last = static_cast<int>(std::floor((area.right() - box.left()) / period));
        for (int copy = first; copy <= last; ++copy) {
            painter.save();
            painter.translate(copy * period, 0);
            painter.drawPath(path);
            painter.restore();
            drewCoverage = true;
        }
    }
    // 日间单元最后绘制，用其真实有效覆盖裁剪，概览描边不会压在海图颜色之上。
    if (dayChart_) {
        const auto& coverage = paths_[dayIndex_];
        const QRectF box = coverage.boundingRect();
        if (area.bottom() >= box.top() && area.top() <= box.bottom()) {
            const int first = static_cast<int>(std::ceil((area.left() - box.right()) / period));
            const int last = static_cast<int>(std::floor((area.right() - box.left()) / period));
            for (int copy = first; copy <= last; ++copy) {
                const double shift = copy * period;
                painter.save();
                painter.translate(shift, 0);
                dayChart_->paint(painter, coverage, area.translated(-shift, 0));
                painter.restore();
                drewCoverage = true;
            }
        }
    }
    painter.end();
    if (awaitingFirstFrame_ && drewCoverage) {
        awaitingFirstFrame_ = false;
        emit coverageFramePainted();
    }
}

void MapView::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (autoFit_) {
        if (fitIndex_ >= 0)
            fitBounds(paths_[fitIndex_].boundingRect());
        else
            fitAll();
    }
}

void MapView::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    pressPosition_ = mousePosition(event);
    pressCenter_ = center_;
    dragging_ = false;
    setCursor(Qt::ClosedHandCursor);
}

void MapView::mouseMoveEvent(QMouseEvent* event)
{
    if (!(event->buttons() & Qt::LeftButton))
        return;
    const QPointF delta = mousePosition(event) - pressPosition_;
    if (!dragging_ && delta.manhattanLength() < QApplication::startDragDistance())
        return;
    dragging_ = true;
    autoFit_ = false;
    center_ = pressCenter_ - delta / pixelsPerDegree_;
    center_.setX(std::remainder(center_.x(), period));
    center_.setY(std::clamp(center_.y(), -90.0, 90.0));
    update();
}

void MapView::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    setCursor(Qt::OpenHandCursor);
    if (!dragging_) {
        selected_ = pickCell(mousePosition(event));
        update();
        emit cellPicked(selected_);
    }
    dragging_ = false;
}

void MapView::wheelEvent(QWheelEvent* event)
{
    const double steps = event->pixelDelta().y() ? event->pixelDelta().y() / 80.0
                                                  : event->angleDelta().y() / 120.0;
    if (steps == 0)
        return;
    const QPointF screen = event->position();
    const QPointF anchor = mapTransform().inverted().map(screen);
    autoFit_ = false;
    pixelsPerDegree_ = std::clamp(pixelsPerDegree_ * std::pow(1.35, steps),
                                  width() / (2.0 * period), maxZoom);
    center_ = anchor - (screen - QPointF(width() * 0.5, height() * 0.5)) / pixelsPerDegree_;
    center_.setX(std::remainder(center_.x(), period));
    center_.setY(std::clamp(center_.y(), -90.0, 90.0));
    update();
    event->accept();
}

} // namespace enc::qt
