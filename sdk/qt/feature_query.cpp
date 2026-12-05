// 航标、线、面和测深的屏幕命中与绘图候选共用一个索引和显示次序。
#include "day_portrayal.h"
#include "depth_symbols.h"
#include "geo_path.h"
#include <enc/day_chart.h>

#include <QImage>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace enc::qt {
namespace {

// 返回点要素在连续经度坐标中的位置，保留原始经纬度作为同位要素的连接键。
QPointF projectedAnchor(const GeoPoint& point, double longitude)
{
    return {longitude + std::remainder(point.lon - longitude, geo::period), -point.lat};
}

// 顶标或灯光可能偏离所属的海图位置。点击锚点仍可选择任何实际伸入可见覆盖的部分。
bool hasVisibleSymbol(const NavSymbol& symbol, const QPointF& anchor, double dpi,
                      const QPainterPath& visibleScreen)
{
    QTransform placement;
    placement.translate(anchor.x(), anchor.y());
    placement.scale(dpi / 96.0, dpi / 96.0);
    const auto localClip = placement.inverted().map(visibleScreen);
    if (localClip.contains(symbol.bounds))
        return true;
    for (const auto& part : symbol.parts) {
        if (localClip.intersects(part.shape))
            return true;
    }
    return false;
}

// 对可点击的实际轮廓应用最后的视口和接边裁剪，掩膜外的笔迹不能通过余量命中。
bool navHitInClip(const NavSymbol& symbol, const QPointF& anchor, const QPointF& screen, double dpi,
                  double radius, const QPainterPath& visibleScreen)
{
    const auto offset = screen - anchor;
    if (!hitNavSymbol(symbol, offset, dpi, radius))
        return false;
    // 标位本身代表同一位置上的所有可见符号，包含移到支架上方的顶标。
    if (QPointF::dotProduct(offset, offset) <= radius * radius)
        return hasVisibleSymbol(symbol, anchor, dpi, visibleScreen);
    QPainterPath probe;
    probe.addEllipse(screen, radius, radius);
    return hasVisibleSymbol(symbol, anchor, dpi, visibleScreen.intersected(probe));
}

} // namespace

void DayPortrayal::addNavigation(const DayChart& chart, double longitude)
{
    using Position = std::pair<double, double>;
    std::map<Position, int> lightCounts;
    const auto start = items_.size();
    for (const auto& point : chart.navPoints) {
        if (!std::isfinite(point.position.lon) || !std::isfinite(point.position.lat) ||
            point.objectIndex < 0 || static_cast<std::size_t>(point.objectIndex) >= objects_.size())
            continue;
        const auto& object = objects_[point.objectIndex];
        const int lightIndex = object.objectClass == "LIGHTS" ? lightCounts[{point.position.lon, point.position.lat}]++ : 0;
        auto symbol = compileNavSymbol(object, lightIndex);
        if (symbol.parts.empty())
            continue;
        const auto& box = symbol.bounds;
        navReach96_ = std::max({navReach96_, std::abs(box.left()), std::abs(box.right()),
                                std::abs(box.top()), std::abs(box.bottom())});
        Item item;
        item.style = Style::Navigation;
        item.objectIndex = point.objectIndex;
        item.scaleMinimum = point.scaleMinimum;
        item.symbolIndex = static_cast<int>(navSymbols_.size());
        item.bounds = QRectF(projectedAnchor(point.position, longitude), QSizeF(0, 0));
        navSymbols_.push_back(std::move(symbol));
        items_.push_back(std::move(item));
    }
    // 同优先级且同位时让灯光叠在基础标记上，其余航标保持源记录的相对顺序。
    std::stable_partition(items_.begin() + start, items_.end(), [this](const Item& item) {
        return objects_[item.objectIndex].objectClass != "LIGHTS";
    });
}

bool DayPortrayal::isSafety(const Item& item, double requested, std::optional<double> selected)
{
    if (item.style != Style::Contour && item.style != Style::DashedContour)
        return false;
    return (selected && item.depth == *selected)
        || (item.depthAreaLine && item.depth <= requested && item.upper >= requested);
}

std::vector<DayPortrayal::Candidate> DayPortrayal::visibleItems(const QRectF& target,
    const QTransform& projection, const DepthDisplaySettings& settings, double displayScale, double dpi) const
{
    std::vector<Candidate> candidates;
    const auto query = [&](std::optional<std::size_t> root, double pixelMargin, double queryScale) {
        if (!root)
            return;
        const auto screen = projection.mapRect(target).adjusted(-pixelMargin, -pixelMargin, pixelMargin, pixelMargin);
        const auto visible = projection.inverted().mapRect(screen);
        const auto& bounds = nodes_[*root].bounds;
        const int firstCopy = static_cast<int>(std::ceil((visible.left() - bounds.right()) / geo::period));
        const int lastCopy = static_cast<int>(std::floor((visible.right() - bounds.left()) / geo::period));
        for (int copy = firstCopy; copy <= lastCopy; ++copy)
            queryNode(*root, visible.translated(-copy * geo::period, 0), copy, queryScale, candidates);
    };
    query(geometryRoot_, 4.0 * dpi / 25.4, 0);
    if (settings.showSoundings)
        query(soundingsRoot_, soundingMarginMm * dpi / 25.4, displayScale);
    const auto targetScreen = projection.mapRect(target).adjusted(-1, -1, 1, 1);
    const auto selected = effectiveSafetyContour(settings.safetyContour);
    const auto safety = [&](const Candidate& entry) {
        return isSafety(items_[entry.first], settings.safetyContour, selected);
    };
    // 安全等深线独立于 SCAMIN，普通面线用原始要素的 SCAMIN。
    candidates.erase(std::remove_if(candidates.begin(), candidates.end(), [&](const Candidate& entry) {
        const auto& item = items_[entry.first];
        return item.scaleMinimum > 0 && displayScale > item.scaleMinimum && !safety(entry);
    }), candidates.end());
    // 孤立危险的比例尺豁免取决于航海员当前设置，先按视口查询，再用实际样式筛选。
    const auto firstWreck = candidates.size();
    query(wreckRoot_, wreckMarginMm * dpi / 25.4 + 1.0, 0);
    candidates.erase(std::remove_if(candidates.begin() + firstWreck, candidates.end(), [&](const Candidate& entry) {
        return !visibleWreck(items_[entry.first], entry.second, projection, targetScreen, settings, displayScale, dpi);
    }), candidates.end());
    const auto navStart = candidates.size();
    query(navigationRoot_, navReach96_ * dpi / 96.0 + 1.0, displayScale);
    // 搜索半径由最长名称决定，再用每个符号的实际屏幕范围剔除短名称的远处锚点。
    candidates.erase(std::remove_if(candidates.begin() + navStart, candidates.end(), [&](const Candidate& entry) {
        const auto& item = items_[entry.first];
        const auto anchor = projection.map(item.bounds.topLeft() + QPointF(entry.second * geo::period, 0));
        const auto bounds = QTransform::fromScale(dpi / 96.0, dpi / 96.0)
                            .mapRect(navSymbols_[item.symbolIndex].bounds).translated(anchor);
        return !targetScreen.contains(anchor) && !targetScreen.intersects(bounds);
    }), candidates.end());
    // 显示库优先级：面、水深数字、点符号、线、航路标记、危险物。
    // 同优先级按先前编译的绘制次序，灯光在同位浮标之上。
    const auto priority = [&](const Candidate& entry) {
        const auto& item = items_[entry.first];
        if (item.style == Style::Navigation)
            return navSymbols_[item.symbolIndex].priority;
        if (item.style == Style::Wreck)
            return wreckStyle(wrecks_[item.symbolIndex].rules, settings).priority;
        if (item.style <= Style::Land)
            return 1;
        if (item.style == Style::Sounding)
            return 4;
        if (item.style == Style::Contour || item.style == Style::DashedContour)
            return safety(entry) ? 8 : 6;
        return 7;
    };
    std::sort(candidates.begin(), candidates.end(), [&](const Candidate& a, const Candidate& b) {
        const int left = priority(a), right = priority(b);
        return left == right ? a < b : left < right;
    });
    return candidates;
}

std::vector<FeatureHit> DayPortrayal::hitTest(const QPointF& screen, const QTransform& projection,
    const QPainterPath& coverage, const QRectF& viewport, const DepthDisplaySettings& settings,
    double displayScale, double dpi) const
{
    bool invertible = false;
    const auto inverse = projection.inverted(&invertible);
    const auto world = inverse.map(screen);
    if (!invertible || !viewport.contains(world) || !coverage.contains(world) || dpi <= 0)
        return {};
    // 窄线、数字和符号留三个逻辑像素的点击余量，面内查询始终取点击点本身。
    constexpr int radius = 3;
    const QRect pickBox(QPoint(static_cast<int>(std::floor(screen.x())) - radius,
                               static_cast<int>(std::floor(screen.y())) - radius),
                        QSize(2 * radius + 1, 2 * radius + 1));
    const auto candidates = visibleItems(inverse.mapRect(QRectF(pickBox)), projection, settings, displayScale, dpi);
    QPainterPath viewBox;
    viewBox.addRect(viewport);
    const auto visibleScreen = projection.map(coverage.intersected(viewBox));
    const auto selected = effectiveSafetyContour(settings.safetyContour);
    QImage ink(pickBox.size(), QImage::Format_ARGB32_Premultiplied);
    std::vector<FeatureHit> hits;
    std::set<int> returned;
    for (auto it = candidates.rbegin(); it != candidates.rend(); ++it) {
        const auto& item = items_[it->first];
        if (item.objectIndex < 0 || static_cast<std::size_t>(item.objectIndex) >= objects_.size() ||
            returned.count(item.objectIndex))
            continue;
        const double offset = it->second * geo::period;
        auto placement = projection;
        placement.translate(offset, 0);
        bool matched = false;
        if (item.style <= Style::Land) {
            matched = item.path.contains(world - QPointF(offset, 0));
        } else if (item.style == Style::Navigation) {
            matched = navHitInClip(navSymbols_[item.symbolIndex], placement.map(item.bounds.topLeft()),
                                   screen, dpi, radius, visibleScreen);
        } else {
            // 空心沉船符号的标位也可点选，仅当符号确有部分在有效覆盖内时生效。
            if (item.style == Style::Wreck && item.path.isEmpty()) {
                const auto& wreck = wrecks_[item.symbolIndex];
                const auto anchor = placement.map(wreck.anchor);
                const auto offsetFromAnchor = screen - anchor;
                if (QPointF::dotProduct(offsetFromAnchor, offsetFromAnchor) <= radius * radius) {
                    const auto style = wreckStyle(wreck.rules, settings);
                    matched = style.glyph != WreckGlyph::None &&
                              hasVisibleSymbol(wreckSymbol(style.glyph), anchor, dpi, visibleScreen);
                }
            }
            // 重放同一绘制命令到点击小窗，得到虚线间隙、实际字形、定位质量图案和裁剪后的墨迹。
            ink.fill(Qt::transparent);
            QPainter painter(&ink);
            painter.translate(-pickBox.topLeft());
            painter.setClipPath(visibleScreen, Qt::IntersectClip);
            // 三张色表中的笔色都不透明，命中只取覆盖率，各配色共用同一份几何判定。
            drawItem(painter, item, placement, pickBox, settings, selected, dpi, ColorScheme::Day);
            painter.end();
            for (int y = 0; y < ink.height() && !matched; ++y) {
                for (int x = 0; x < ink.width(); ++x) {
                    if (qAlpha(ink.pixel(x, y)) > 8) {
                        matched = true;
                        break;
                    }
                }
            }
        }
        if (matched) {
            FeatureHit hit;
            hit.feature = objects_[item.objectIndex];
            if (item.style == Style::Sounding)
                hit.soundingDepth = item.depth;
            returned.insert(item.objectIndex);
            hits.push_back(std::move(hit));
        }
    }
    return hits;
}

} // namespace enc::qt
