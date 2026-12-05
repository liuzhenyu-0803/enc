// 对单个单元编译日间几何和测深索引，根据当前视口及航海员设置绘制。
#include "day_portrayal.h"
#include "depth_symbols.h"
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

// 四色模式默认的浅、深分界是 2、30 米，航海员改变中间分界时保持阈值有序。
QColor waterColor(double lower, double upper, double safetyContour)
{
    const auto above = [=](double threshold) { return lower >= threshold && upper > threshold; };
    if (above(std::max(30.0, safetyContour)))
        return QColor(212, 234, 238); // DEPDW
    if (above(safetyContour))
        return QColor(186, 213, 225); // DEPMD
    if (above(std::min(2.0, safetyContour)))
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
    const auto unknown = std::numeric_limits<double>::quiet_NaN();
    for (const auto type : {DayObject::DepthArea, DayObject::LandArea, DayObject::DepthContour,
                            DayObject::Coastline}) {
        for (const auto& feature : chart.features) {
            if (type != feature.object)
                continue;
            Style style = Style::Land;
            double depth = unknown, upper = unknown;
            bool areaLine = false;
            if (type == DayObject::DepthArea) {
                style = feature.depthMin || feature.depthMax ? Style::Water : Style::Unsurveyed;
                depth = feature.depthMin.value_or(-1.0);
                upper = feature.depthMax.value_or(depth + 0.01);
                if (!(upper > depth))
                    upper = depth + 0.01;
            } else if (type == DayObject::DepthContour) {
                style = feature.positionQuality >= 2 && feature.positionQuality <= 9
                      ? Style::DashedContour : Style::Contour;
                areaLine = !feature.contourDepth && (feature.depthMin || feature.depthMax);
                depth = feature.contourDepth.value_or(feature.depthMin.value_or(unknown));
                upper = feature.depthMax.value_or(depth);
            } else if (type == DayObject::Coastline) {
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
                items_.push_back({std::move(path), bounds, style, depth, upper,
                                  feature.scaleMinimum, false, false, areaLine});
            };
            const auto first = items_.size();
            for (const auto& area : feature.areas)
                append(geo::projectPolygon(area));
            for (const auto& line : feature.lines)
                append(geo::projectLine(line));
            if (type == DayObject::DepthContour && !areaLine && std::isfinite(depth)
                && items_.size() > first)
                contourLevels_.push_back(depth);
        }
    }
    std::sort(contourLevels_.begin(), contourLevels_.end());
    contourLevels_.erase(std::unique(contourLevels_.begin(), contourLevels_.end()), contourLevels_.end());

    const auto firstSounding = items_.size();
    for (const auto& group : chart.soundings) {
        const auto has = [](const std::vector<int>& values, int code) {
            return std::find(values.begin(), values.end(), code) != values.end();
        };
        const bool swept = has(group.technique, 6);
        const bool unreliable = (group.positionQuality >= 2 && group.positionQuality <= 9)
            || has(group.status, 18) || std::any_of(group.quality.begin(), group.quality.end(),
                [](int code) { return code == 3 || code == 4 || code == 5 || code == 8 || code == 9; });
        for (const auto& point : group.points) {
            if (!(std::abs(point.depth) < 100000.0) || !std::isfinite(point.position.lon)
                || !std::isfinite(point.position.lat))
                continue;
            const double x = longitude + std::remainder(point.position.lon - longitude, geo::period);
            items_.push_back({{}, {x, -point.position.lat, 0, 0}, Style::Sounding, point.depth, unknown,
                              group.scaleMinimum, swept, unreliable});
        }
    }
    order_.resize(items_.size());
    std::iota(order_.begin(), order_.end(), std::size_t{0});
    if (firstSounding)
        geometryRoot_ = buildNode(0, firstSounding);
    if (firstSounding < items_.size())
        soundingsRoot_ = buildNode(firstSounding, items_.size() - firstSounding);
}

std::optional<double> DayPortrayal::effectiveSafetyContour(double requested) const
{
    if (!std::isfinite(requested))
        return std::nullopt;
    const auto it = std::lower_bound(contourLevels_.begin(), contourLevels_.end(), requested);
    return it == contourLevels_.end() ? std::nullopt : std::optional<double>{*it};
}

std::size_t DayPortrayal::buildNode(std::size_t first, std::size_t count)
{
    QRectF bounds = items_[order_[first]].bounds;
    int maxScale = items_[order_[first]].scaleMinimum;
    QPointF low = bounds.center(), high = low;
    for (std::size_t i = first + 1; i < first + count; ++i) {
        const auto& item = items_[order_[i]];
        if (maxScale > 0)
            maxScale = item.scaleMinimum > 0 ? std::max(maxScale, item.scaleMinimum) : 0;
        const auto& box = item.bounds;
        // QRectF::united 会丢弃零宽或零高的矩形，岸线需要保留这两种情况。
        bounds.setCoords(std::min(bounds.left(), box.left()), std::min(bounds.top(), box.top()),
                         std::max(bounds.right(), box.right()), std::max(bounds.bottom(), box.bottom()));
        const auto center = box.center();
        low = {std::min(low.x(), center.x()), std::min(low.y(), center.y())};
        high = {std::max(high.x(), center.x()), std::max(high.y(), center.y())};
    }
    const auto index = nodes_.size();
    nodes_.push_back({bounds, first, count, 0, 0, maxScale});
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
    nodes_[index] = {bounds, 0, 0, left, right, maxScale};
    return index;
}

void DayPortrayal::queryNode(std::size_t index, const QRectF& area, int copy, double displayScale,
                             std::vector<std::pair<std::size_t, int>>& result) const
{
    const auto overlaps = [&area](const QRectF& box) {
        return box.left() <= area.right() && box.right() >= area.left() &&
               box.top() <= area.bottom() && box.bottom() >= area.top();
    };
    const auto& node = nodes_[index];
    if ((node.largestScaleMinimum > 0 && displayScale > node.largestScaleMinimum) || !overlaps(node.bounds))
        return;
    if (node.count == 0) {
        queryNode(node.left, area, copy, displayScale, result);
        queryNode(node.right, area, copy, displayScale, result);
        return;
    }
    for (std::size_t i = node.first; i < node.first + node.count; ++i) {
        const auto item = order_[i];
        const auto& entry = items_[item];
        if ((entry.scaleMinimum <= 0 || displayScale <= entry.scaleMinimum) && overlaps(entry.bounds))
            result.emplace_back(item, copy);
    }
}

std::size_t DayPortrayal::estimatedBytes() const
{
    auto bytes = sizeof(*this) + items_.capacity() * sizeof(Item) +
                 nodes_.capacity() * sizeof(Node) + order_.capacity() * sizeof(std::size_t)
                 + contourLevels_.capacity() * sizeof(double);
    for (const auto& item : items_) {
        // 计入 Qt 隐式共享路径的分配容量以及私有对象的包围盒和管理开销估算。
        if (item.style != Style::Sounding)
            bytes += std::size_t(item.path.capacity()) * sizeof(QPainterPath::Element) + 128;
    }
    return bytes;
}

std::size_t DayPortrayal::paint(QPainter& painter, const QPainterPath& coverage,
                                const QRectF& viewport, const DepthDisplaySettings& settings,
                                double displayScale) const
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
    const QRectF screen = projection.mapRect(target);
    std::vector<std::pair<std::size_t, int>> candidates;
    const auto query = [&](std::optional<std::size_t> root, double marginMm, double queryScale) {
        if (!root)
            return;
        const double margin = marginMm * mm / projection.m11();
        const auto visible = target.adjusted(-margin, -margin, margin, margin);
        const auto& bounds = nodes_[*root].bounds;
        const int firstCopy = static_cast<int>(std::ceil((visible.left() - bounds.right()) / geo::period));
        const int lastCopy = static_cast<int>(std::floor((visible.right() - bounds.left()) / geo::period));
        for (int copy = firstCopy; copy <= lastCopy; ++copy)
            queryNode(*root, visible.translated(-copy * geo::period, 0), copy, queryScale, candidates);
    };
    // 安全线可越过 SCAMIN，因此面线树保留候选，在逐项选线后判断比例尺。
    query(geometryRoot_, 4.0, 0);
    if (settings.showSoundings)
        query(soundingsRoot_, soundingMarginMm, displayScale);
    const auto selected = effectiveSafetyContour(settings.safetyContour);
    const auto isSafety = [&](const Item& item) {
        if (item.style != Style::Contour && item.style != Style::DashedContour)
            return false;
        return (selected && item.depth == *selected)
            || (item.depthAreaLine && item.depth <= settings.safetyContour && item.upper >= settings.safetyContour);
    };
    std::sort(candidates.begin(), candidates.end());
    // 安全等深线升至危险物优先级，即使普通等深线或测深文字相交也保持可见。
    std::stable_partition(candidates.begin(), candidates.end(),
        [&](const auto& entry) { return !isSafety(items_[entry.first]); });
    // 投影到 Qt 的逻辑像素后绘制，保证线宽、虚线和图案尺寸随屏幕分辨率取值。
    painter.resetTransform();
    std::size_t drawn = 0;
    for (const auto& candidate : candidates) {
        const auto& item = items_[candidate.first];
        const bool safety = isSafety(item);
        if (item.scaleMinimum > 0 && displayScale > item.scaleMinimum && !safety)
            continue;
        QTransform transform = projection;
        transform.translate(candidate.second * geo::period, 0);
        ++drawn;
        if (item.style == Style::Sounding) {
            painter.setRenderHint(QPainter::Antialiasing);
            drawSounding(painter, transform.map(item.bounds.topLeft()), item.depth,
                         settings.safetyDepth, item.swept, item.unreliable, mm);
            continue;
        }
        const auto path = transform.map(item.path);
        const bool isArea = item.style <= Style::Land;
        painter.setRenderHint(QPainter::Antialiasing, !isArea);
        switch (item.style) {
        case Style::Water:
            painter.fillPath(path, waterColor(item.depth, item.upper, settings.safetyContour));
            break;
        case Style::Land:
            painter.fillPath(path, land);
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
        case Style::Contour:
        case Style::DashedContour:
            painter.strokePath(path, QPen(safety ? coast : surveyMark, safety ? 2 : 1,
                               item.style == Style::Contour ? Qt::SolidLine : Qt::DashLine, Qt::FlatCap));
            break;
        case Style::Sounding:
            break;
        }
    }
    painter.restore();
    return drawn;
}

} // namespace enc::qt
