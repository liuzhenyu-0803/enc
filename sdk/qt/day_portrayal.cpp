// 对选定海图单元应用 DAY_BRIGHT 的水深区、陆地面和岸线规则。
#include "day_portrayal.h"
#include "geo_path.h"
#include <enc/day_chart.h>

#include <QPainter>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace enc::qt {
namespace {

// DAY_BRIGHT 调色表中的具名颜色；RGB 用于桌面显示参考。
const QColor land(201, 185, 122);        // LANDA
const QColor coast(82, 90, 92);         // CSTLN
const QColor radar(211, 166, 233);      // CHMGF
const QColor noData(163, 180, 183);     // NODTA
const QColor surveyMark(125, 137, 140); // CHGRD

// 四色模式的分界固定为 2、10、30 米；跨过分界的面按区间的浅端着色。
QColor waterColor(const DayFeature& feature)
{
    const double lower = feature.depthMin.value_or(-1.0);
    // 同一深度的上下限偶见于源数据，按条件过程将空区间扩展 0.01 米。
    const double rawUpper = feature.depthMax.value_or(lower + 0.01);
    const double upper = rawUpper > lower ? rawUpper : lower + 0.01;
    if (lower >= 30.0 && upper > 30.0)
        return QColor(212, 234, 238); // DEPDW
    if (lower >= 10.0 && upper > 10.0)
        return QColor(186, 213, 225); // DEPMD
    if (lower >= 2.0 && upper > 2.0)
        return QColor(152, 197, 242); // DEPMS
    if (lower >= 0 && upper > 0)
        return QColor(115, 182, 239); // DEPVS
    return QColor(131, 178, 149);     // DEPIT
}

// 在逻辑屏幕坐标中画 PRTSUR01 的交错短横和边线，缩放海图时保持图案的物理尺寸。
void drawSurveyPattern(QPainter& painter, const QPainterPath& shape, const QRectF& screen, double mm)
{
    const QRectF box = shape.boundingRect();
    const QRectF visible = box.intersected(screen);
    const double width = 2.02 * mm;
    const double stepX = width + 10 * mm;
    const double stepY = 10 * mm;
    painter.fillPath(shape, noData);
    painter.save();
    painter.setClipPath(shape, Qt::IntersectClip);
    painter.setPen(QPen(surveyMark, 2, Qt::SolidLine, Qt::FlatCap));
    const auto firstRow = static_cast<int>(std::floor((visible.top() - box.top()) / stepY));
    for (int row = firstRow; box.top() + row * stepY <= visible.bottom(); ++row) {
        const double y = box.top() + row * stepY;
        const double origin = box.left() + (row % 2) * stepX / 2;
        const auto first = std::floor((visible.left() - width - origin) / stepX);
        for (double x = origin + first * stepX; x < visible.right(); x += stepX)
            painter.drawLine(QPointF(x, y), QPointF(x + width, y));
    }
    painter.restore();
    painter.strokePath(shape, QPen(surveyMark, 2));
}

// 沿完整岸线连续布置 LOWACC21，即使每对相邻顶点都很近仍保留图案。
void drawLowAccuracy(QPainter& painter, const QPainterPath& shape, QRectF screen, double mm)
{
    const double period = 3.01 * mm;
    const double centerOffset = 2.36 * mm;
    const int cycles = static_cast<int>(std::floor(shape.length() / period));
    const double tail = cycles * period;
    screen.adjust(-period, -period, period, period);
    painter.setPen(QPen(coast, 1, Qt::SolidLine, Qt::FlatCap));
    painter.setBrush(Qt::NoBrush);
    double distance = 0;
    for (int i = 1; i < shape.elementCount(); ++i) {
        const QPointF start = shape.elementAt(i - 1);
        const QPointF end = shape.elementAt(i);
        const double length = QLineF(start, end).length();
        if (length == 0)
            continue;
        const QPointF along = (end - start) / length;
        const QPointF normal(-along.y(), along.x());
        // 视口投影限定可见周期，仅以图形中心所在边的切线决定旋转角度。
        const double center = QPointF::dotProduct(screen.center() - start, along);
        const double radius = (std::abs(along.x()) * screen.width()
                             + std::abs(along.y()) * screen.height()) / 2;
        const double from = distance + std::max(0.0, center - radius);
        const double to = distance + std::min(length, center + radius);
        const int begin = std::max(0, static_cast<int>(std::ceil((from - centerOffset) / period)));
        const int stop = std::min(cycles, static_cast<int>(std::ceil((to - centerOffset) / period)));
        for (int n = begin; n < stop; ++n) {
            const QPointF corner = start + along * (n * period + 1.71 * mm - distance) - normal * (0.43 * mm);
            const QPointF width = along * (1.30 * mm);
            const QPointF height = normal * (0.79 * mm);
            const QPointF points[] = {corner, corner + width, corner + width + height,
                                      corner + height, corner};
            painter.drawPolyline(points, 5);
        }
        if (distance + length > tail)
            painter.drawLine(start + along * std::max(0.0, tail - distance), end);
        distance += length;
    }
}

} // namespace

DayPortrayal::DayPortrayal(const DayChart& chart, double longitude)
{
    // 存储顺序即绘制顺序，先填水深区和陆地，再叠加岸线。
    for (const auto type : {DayObject::DepthArea, DayObject::LandArea, DayObject::Coastline}) {
        for (const auto& feature : chart.features) {
            if (type != feature.object)
                continue;
            Style style = Style::Land;
            QColor color = land;
            if (type == DayObject::DepthArea) {
                style = feature.depthMin || feature.depthMax ? Style::Water : Style::Unsurveyed;
                color = style == Style::Water ? waterColor(feature) : noData;
            } else if (type == DayObject::Coastline) {
                color = coast;
                if (feature.coastCategory == 6 || feature.coastCategory == 7
                    || feature.coastCategory == 8 || feature.coastCategory == 10)
                    style = Style::DashedCoast;
                else if (feature.positionQuality >= 2 && feature.positionQuality < 10)
                    style = Style::LowAccuracyCoast;
                else if (feature.radarConspicuous == 1)
                    style = Style::RadarCoast;
                else
                    style = Style::Coast;
            }
            const auto append = [&](QPainterPath path) {
                if (path.isEmpty())
                    return;
                path = geo::alignTo(std::move(path), longitude);
                const QRectF bounds = path.boundingRect();
                items_.push_back({std::move(path), bounds, style, color});
            };
            for (const auto& area : feature.areas)
                append(geo::projectPolygon(area));
            for (const auto& line : feature.lines)
                append(geo::projectLine(line));
        }
    }

    order_.resize(items_.size());
    std::iota(order_.begin(), order_.end(), std::size_t{0});
    if (!items_.empty())
        buildNode(0, order_.size());
}

std::size_t DayPortrayal::buildNode(std::size_t first, std::size_t count)
{
    QRectF bounds = items_[order_[first]].bounds;
    QPointF low = bounds.center(), high = low;
    for (std::size_t i = first + 1; i < first + count; ++i) {
        const auto& box = items_[order_[i]].bounds;
        // QRectF::united 会丢弃零宽或零高的矩形，岸线需要保留这两种情况。
        bounds.setCoords(std::min(bounds.left(), box.left()), std::min(bounds.top(), box.top()),
                         std::max(bounds.right(), box.right()), std::max(bounds.bottom(), box.bottom()));
        const auto center = box.center();
        low = {std::min(low.x(), center.x()), std::min(low.y(), center.y())};
        high = {std::max(high.x(), center.x()), std::max(high.y(), center.y())};
    }
    const auto index = nodes_.size();
    nodes_.push_back({bounds, first, count});
    if (count <= 8)
        return index;
    // 一组长平行岸线可能共用经度中心，应按中心分布切割，避免整棵树的经度区间都重合。
    const bool splitX = (high.x() - low.x()) >= (high.y() - low.y());
    const auto mid = first + count / 2;
    std::nth_element(order_.begin() + first, order_.begin() + mid, order_.begin() + first + count,
                     [this, splitX](std::size_t a, std::size_t b) {
        const auto ca = items_[a].bounds.center();
        const auto cb = items_[b].bounds.center();
        return splitX ? ca.x() < cb.x() : ca.y() < cb.y();
    });
    const auto left = buildNode(first, mid - first);
    const auto right = buildNode(mid, first + count - mid);
    nodes_[index] = {bounds, 0, 0, left, right};
    return index;
}

void DayPortrayal::queryNode(std::size_t index, const QRectF& area, int copy,
                             std::vector<std::pair<std::size_t, int>>& result) const
{
    const auto overlaps = [&area](const QRectF& box) {
        return box.left() <= area.right() && box.right() >= area.left() &&
               box.top() <= area.bottom() && box.bottom() >= area.top();
    };
    const auto& node = nodes_[index];
    if (!overlaps(node.bounds))
        return;
    if (node.count == 0) {
        queryNode(node.left, area, copy, result);
        queryNode(node.right, area, copy, result);
        return;
    }
    for (std::size_t i = node.first; i < node.first + node.count; ++i) {
        const auto item = order_[i];
        if (overlaps(items_[item].bounds))
            result.emplace_back(item, copy);
    }
}

std::size_t DayPortrayal::estimatedBytes() const
{
    auto bytes = sizeof(*this) + items_.capacity() * sizeof(Item) +
                 nodes_.capacity() * sizeof(Node) + order_.capacity() * sizeof(std::size_t);
    for (const auto& item : items_) {
        // 计入 Qt 隐式共享路径的分配容量以及私有对象的包围盒和管理开销估算。
        bytes += std::size_t(item.path.capacity()) * sizeof(QPainterPath::Element) + 128;
    }
    return bytes;
}

std::size_t DayPortrayal::paint(QPainter& painter, const QPainterPath& coverage,
                                const QRectF& viewport) const
{
    const QRectF target = viewport.intersected(coverage.boundingRect());
    if (target.isEmpty())
        return 0;
    painter.save();
    painter.setClipRect(viewport, Qt::IntersectClip);
    painter.setClipPath(coverage, Qt::IntersectClip);
    painter.fillPath(coverage, noData);
    const QTransform projection = painter.worldTransform();
    const double mm = painter.device()->logicalDpiX() / 25.4;
    const double margin = (4 * mm) / projection.m11();
    const QRectF visible = target.adjusted(-margin, -margin, margin, margin);
    const QRectF screen = projection.mapRect(visible);
    std::vector<std::pair<std::size_t, int>> candidates;
    if (!nodes_.empty()) {
        const auto& bounds = nodes_.front().bounds;
        const int firstCopy = static_cast<int>(std::ceil((visible.left() - bounds.right()) / geo::period));
        const int lastCopy = static_cast<int>(std::floor((visible.right() - bounds.left()) / geo::period));
        for (int copy = firstCopy; copy <= lastCopy; ++copy)
            queryNode(0, visible.translated(-copy * geo::period, 0), copy, candidates);
    }
    std::sort(candidates.begin(), candidates.end());
    // 投影到 Qt 的逻辑像素后绘制，保证线宽、虚线和图案尺寸随屏幕分辨率取值。
    painter.resetTransform();
    for (const auto& candidate : candidates) {
        const auto& item = items_[candidate.first];
        QTransform transform = projection;
        transform.translate(candidate.second * geo::period, 0);
        const QPainterPath path = transform.map(item.path);
        const bool isArea = item.style <= Style::Land;
        painter.setRenderHint(QPainter::Antialiasing, !isArea);
        switch (item.style) {
        case Style::Water:
        case Style::Land:
            painter.fillPath(path, item.color);
            break;
        case Style::Unsurveyed:
            drawSurveyPattern(painter, path, screen, mm);
            break;
        case Style::LowAccuracyCoast:
            drawLowAccuracy(painter, path, screen, mm);
            break;
        case Style::RadarCoast:
            painter.strokePath(path, QPen(radar, 3));
            painter.strokePath(path, QPen(coast, 1));
            break;
        case Style::DashedCoast:
            painter.strokePath(path, QPen(coast, 1, Qt::DashLine, Qt::FlatCap));
            break;
        case Style::Coast:
            painter.strokePath(path, QPen(coast, 1));
            break;
        }
    }
    painter.restore();
    return candidates.size();
}

} // namespace enc::qt
