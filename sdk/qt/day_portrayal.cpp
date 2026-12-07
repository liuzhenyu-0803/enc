// 对单个单元编译几何和测深索引，根据当前视口、配色及航海员设置绘制。
#include "day_portrayal.h"
#include "portrayal_profile.h"
#include "coverage_portrayal.h"
#include "chart_palette.h"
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

// 在逻辑屏幕坐标中画 PRTSUR01 的交错短横和边线，缩放海图时保持图案的物理尺寸。
void drawSurveyPattern(QPainter& painter, const QPainterPath& shape, const QRectF& screen, double mm,
                       ColorScheme scheme)
{
    const QRectF box = shape.boundingRect();
    const QRectF visible = box.intersected(screen);
    const double width = 2.02 * mm;
    const double stepX = width + 10 * mm;
    const double stepY = 10 * mm;
    const auto surveyMark = chartColor(scheme, ChartColor::CHGRD);
    painter.fillPath(shape, chartColor(scheme, ChartColor::NODTA));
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

} // namespace

// 沿完整空间边连续布置 LOWACC21，即使每对相邻顶点都很近仍保留图案。
void DayPortrayal::drawLowAccuracy(QPainter& painter, const QPainterPath& shape, QRectF screen,
                                   double mm, ColorScheme scheme, ChartColor color)
{
    const double period = 3.01 * mm;
    const double centerOffset = 2.36 * mm;
    const int cycles = static_cast<int>(std::floor(shape.length() / period));
    const double tail = cycles * period;
    screen.adjust(-period, -period, period, period);
    painter.setPen(QPen(chartColor(scheme, color), 1, Qt::SolidLine, Qt::FlatCap));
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

DayPortrayal::DayPortrayal(const DayChart& chart, double longitude, OverlayProjection projection)
    : objects_(chart.objects)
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
                const auto area = prepareDepthArea(feature);
                style = area.unsurveyed ? Style::Unsurveyed : Style::Water;
                depth = area.lower;
                upper = area.upper;
            } else if (type == DayObject::DepthContour) {
                const auto contour = prepareDepthContour(feature);
                style = contour.lowAccuracy ? Style::DashedContour : Style::Contour;
                areaLine = contour.areaLine;
                depth = contour.lower;
                upper = contour.upper;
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
                                  feature.scaleMinimum, false, false, areaLine, feature.objectIndex});
            };
            const auto first = items_.size();
            for (const auto& area : feature.areas)
                append(geo::projectPolygon(area, projection));
            for (const auto& line : feature.lines)
                append(geo::projectLine(line, projection));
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
            const auto anchor = geo::projectAnchor(point.position, longitude, projection);
            items_.push_back({{}, QRectF(anchor, QSizeF(0, 0)), Style::Sounding, point.depth, unknown,
                              group.scaleMinimum, swept, unreliable, false, group.objectIndex});
        }
    }
    const auto firstNavigation = items_.size();
    addNavigation(chart, longitude, projection);
    const auto firstHazard = items_.size();
    addHazards(chart, longitude, projection);
    const auto firstLookup = items_.size();
    addLookups(chart, longitude, projection);
    scaleOverrides_ = compilationScaleAreas(chart, longitude, projection);
    for (const auto& edge : chart.seabedEdges) {
        auto path = geo::alignTo(geo::projectLine(edge.points, projection), longitude);
        if (path.isEmpty()) continue;
        const QRectF bounds = path.boundingRect();
        Item item{std::move(path), bounds, Style::SeabedBoundary, edge.shallowLimit, edge.deepLimit};
        item.objectIndex = edge.objectIndex;
        item.unreliable = edge.positionQuality >= 2 && edge.positionQuality <= 9;
        item.sharedContour = edge.contourDepth;
        items_.push_back(std::move(item));
    }
    order_.resize(items_.size());
    std::iota(order_.begin(), order_.end(), std::size_t{0});
    if (firstSounding)
        geometryRoot_ = buildNode(0, firstSounding);
    if (firstSounding < firstNavigation)
        soundingsRoot_ = buildNode(firstSounding, firstNavigation - firstSounding);
    if (firstNavigation < firstHazard)
        navigationRoot_ = buildNode(firstNavigation, firstHazard - firstNavigation);
    if (firstHazard < firstLookup)
        hazardRoot_ = buildNode(firstHazard, firstLookup - firstHazard);
    if (firstLookup < items_.size())
        lookupRoot_ = buildNode(firstLookup, items_.size() - firstLookup);
}

std::optional<double> DayPortrayal::effectiveSafetyContour(double requested) const
{
    return selectSafetyContour(contourLevels_, requested);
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
                 + contourLevels_.capacity() * sizeof(double) + objects_.capacity() * sizeof(FeatureInfo)
                 + navSymbols_.capacity() * sizeof(NavSymbol) + hazards_.capacity() * sizeof(CompiledHazard);
    for (const auto& hazard : hazards_) {
        bytes += hazard.edges.capacity() * sizeof(CompiledHazard::Edge);
        for (const auto& edge : hazard.edges)
            bytes += std::size_t(edge.path.capacity()) * sizeof(QPainterPath::Element) + 128;
    }
    for (const auto& item : items_) {
        // 计入 Qt 隐式共享路径的分配容量以及私有对象的包围盒和管理开销估算。
        if (item.style != Style::Sounding && item.style != Style::Navigation)
            bytes += std::size_t(item.path.capacity()) * sizeof(QPainterPath::Element) + 128;
    }
    for (const auto& object : objects_) {
        bytes += object.objectClass.capacity() + object.name.capacity();
        bytes += object.attributes.capacity() * sizeof(object.attributes.front());
        for (const auto& field : object.attributes)
            bytes += field.first.capacity() + field.second.capacity();
    }
    for (const auto& symbol : navSymbols_)
        bytes += navSymbolBytes(symbol);
    bytes += lookups_.capacity() * sizeof(CompiledLookup);
    bytes += scaleOverrides_.capacity() * sizeof(decltype(scaleOverrides_)::value_type);
    for (const auto& area : scaleOverrides_) bytes += area.second.capacity() * sizeof(QPainterPath::Element);
    for (const auto& item : lookups_) {
        bytes += (item.edges.capacity() + item.lowAccuracyEdges.capacity()) * sizeof(QPainterPath::Element);
        for (const auto* mode : {&item.normal, &item.alternate})
            bytes += (mode->commands.capacity() + mode->text.capacity() + mode->lowAccuracyLines.capacity()) * sizeof(QChar);
    }
    return bytes;
}

std::size_t DayPortrayal::paint(QPainter& painter, const QPainterPath& coverage,
                                const QRectF& viewport, const DepthDisplaySettings& settings,
                                double displayScale, ColorScheme scheme,
                                const std::function<void(QPainter&)>& priorityThree, bool basePainted) const
{
    const QRectF target = viewport.intersected(coverage.boundingRect());
    if (target.isEmpty())
        return 0;
    painter.save();
    painter.setClipRect(viewport, Qt::IntersectClip);
    painter.setClipPath(coverage, Qt::IntersectClip);
    // 宿主已绘无数据底色与纹理，只让真实面覆盖它；独立图层仍有自己的底色。
    if (!basePainted) painter.fillPath(coverage, chartColor(scheme, ChartColor::NODTA));
    const QTransform projection = painter.worldTransform();
    const double dpi = painter.device()->logicalDpiX();
    const QRectF screen = projection.mapRect(target);
    QPainterPath viewBox;
    viewBox.addRect(viewport);
    const auto visibleScreen = projection.map(coverage.intersected(viewBox));
    auto* const timing = profile::frame;
    const auto prepareStart = timing ? profile::Clock::now() : profile::Time{};
    const auto candidates = visibleItems(target, projection, settings, displayScale, dpi);
    const auto selected = effectiveSafetyContour(settings.safetyContour);
    const auto drawStart = timing ? profile::Clock::now() : profile::Time{};
    if (timing) timing->prepareMs += profile::milliseconds(prepareStart, drawStart);
    painter.resetTransform();
    const auto draw = [&](const Item& item, const QTransform& transform) {
        drawItem(painter, item, transform, screen, settings, selected, dpi, scheme, visibleScreen);
    };
    // 每个图层只选择一次绘制方式，普通窗口的要素循环中不插入计时判断。
    const auto paintCandidates = [&](const auto& paintItem) {
        bool pending = bool(priorityThree);
        for (const auto& candidate : candidates) {
            const auto& item = items_[candidate.first];
            if (pending && priorityOf(item,settings,selected) > 3) {
                priorityThree(painter);
                pending = false;
            }
            QTransform transform = projection;
            transform.translate(candidate.second * geo::period, 0);
            paintItem(item,transform);
        }
        if (pending) priorityThree(painter);
    };
    if (timing) {
        paintCandidates([&](const Item& item, const QTransform& transform) {
            const auto itemStart = profile::Clock::now();
            draw(item,transform);
            const double duration = profile::milliseconds(itemStart);
            static_assert(static_cast<int>(Style::SeabedBoundary) + 1 == std::tuple_size<decltype(timing->styles)>::value);
            timing->styles[static_cast<unsigned>(item.style)].add(duration);
            if (item.objectIndex >= 0 && static_cast<std::size_t>(item.objectIndex) < objects_.size())
                timing->objects[objects_[item.objectIndex].objectClass].add(duration);
        });
        timing->drawMs += profile::milliseconds(drawStart);
    } else {
        paintCandidates(draw);
    }
    painter.restore();
    return candidates.size();
}

void DayPortrayal::drawItem(QPainter& painter, const Item& item, const QTransform& transform,
                            const QRectF& screen, const DepthDisplaySettings& settings,
                            std::optional<double> selected, double dpi, ColorScheme scheme, const QPainterPath& visibleScreen) const
{
    const double mm = dpi / 25.4;
    const bool isArea = item.style <= Style::Land;
    painter.setRenderHint(QPainter::Antialiasing, !isArea);
    if (item.style == Style::Lookup) {
        drawLookup(painter, item, transform, screen, visibleScreen, settings, dpi, scheme);
        return;
    }
    if (item.style == Style::Navigation) {
        drawNavSymbol(painter, navSymbols_[item.symbolIndex], transform.map(item.bounds.topLeft()), dpi, scheme,
                      &settings.textGroups);
        return;
    }
    if (item.style == Style::Hazard) {
        drawHazard(painter, item, transform, screen, settings, dpi, scheme);
        return;
    }
    if (item.style == Style::Sounding) {
        drawSounding(painter, transform.map(item.bounds.topLeft()), item.depth,
                     settings.safetyDepth, item.swept, item.unreliable, mm, scheme);
        return;
    }
    const auto path = transform.map(item.path);
    switch (item.style) {
        case Style::Water:
            painter.fillPath(path, chartColor(scheme, depthAreaStyle(item.depth, item.upper, settings.safetyContour).color));
            break;
        case Style::Land:
            painter.fillPath(path, chartColor(scheme, ChartColor::LANDA));
            break;
        case Style::Unsurveyed:
            drawSurveyPattern(painter, path, screen, mm, scheme);
            break;
        case Style::LowAccuracyCoast:
            drawLowAccuracy(painter, path, screen, mm, scheme, ChartColor::CSTLN);
            break;
        case Style::RadarCoast:
            painter.strokePath(path, QPen(chartColor(scheme, ChartColor::CHMGF), 3));
            painter.strokePath(path, QPen(chartColor(scheme, ChartColor::CSTLN), 1));
            break;
        case Style::DashedCoast:
            painter.strokePath(path, QPen(chartColor(scheme, ChartColor::CSTLN), 1, Qt::DashLine, Qt::FlatCap));
            break;
        case Style::Coast:
            painter.strokePath(path, QPen(chartColor(scheme, ChartColor::CSTLN), 1));
            break;
        case Style::Contour:
        case Style::DashedContour:
        case Style::SeabedBoundary: {
            const auto line = item.style == Style::SeabedBoundary ? DepthContourStyle{true, item.unreliable}
                : item.contourStyle(settings.safetyContour, selected);
            painter.strokePath(path, QPen(chartColor(scheme, line.color()), line.width(),
                               line.lowAccuracy ? Qt::DashLine : Qt::SolidLine, Qt::FlatCap));
            break;
        }
        case Style::Sounding:
        case Style::Navigation:
        case Style::Hazard:
        case Style::Lookup:
            break;
    }
}

} // namespace enc::qt
