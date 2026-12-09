// 根据 S-57 航海用途、编图比例尺及扣除无数据区的覆盖面规划接边。
#include <enc/qt/chart_quilt.h>
#include <enc/catalog.h>
#include "geo_path.h"
#include "boundary_marks.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace enc::qt {
namespace {
using geo::period;

// 在经度圆上寻找最长空隙，截取它的补集作目录视野，避免跨日界线时缩到全球。
QRectF catalogBounds(const std::vector<QPainterPath>& paths)
{
    std::vector<std::pair<double, double>> spans;
    double north = std::numeric_limits<double>::infinity(), south = -north;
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

// 矩形初筛通过后只对相交的世界副本进行面布尔运算；保留用户视口的连续经度。
QPainterPath availableCoverage(const QPainterPath& coverage, const QPainterPath& remaining)
{
    QPainterPath result;
    const QRectF box = coverage.boundingRect();
    const QRectF view = remaining.boundingRect();
    if (box.isEmpty() || box.top() >= view.bottom() || box.bottom() <= view.top())
        return result;
    const int first = static_cast<int>(std::ceil((view.left() - box.right()) / period));
    const int last = static_cast<int>(std::floor((view.right() - box.left()) / period));
    for (int copy = first; copy <= last; ++copy) {
        const QPainterPath shifted = coverage.translated(copy * period, 0);
        // Qt 对完全重合的外圈和孔洞可能留下两条抵消的闭合线；归并后才有实际填充面积。
        const auto piece = remaining.intersected(shifted).simplified();
        if (!piece.boundingRect().isEmpty())
            result = result.isEmpty() ? piece : result.united(piece);
    }
    return result;
}

} // namespace

ChartQuilt::ChartQuilt(const Catalog& catalog, OverlayProjection projection) : projection_(projection)
{
    for (const auto& cell : catalog.cells) {
        entries_.push_back({cell.id, cell.scale, cell.usage});
        paths_.push_back(geo::coveragePath(cell, projection));
        centers_.emplace_back(cell);
        footprints_.push_back(chartFootprint(cell, projection));
    }
    bounds_ = catalogBounds(paths_);
    overviewOrder_.resize(paths_.size());
    std::iota(overviewOrder_.begin(), overviewOrder_.end(), 0);
    std::stable_sort(overviewOrder_.begin(), overviewOrder_.end(), [this](int a, int b) {
        return entries_[a].scale > entries_[b].scale;
    });
}

double ChartQuilt::referenceLongitude(int index) const
{
    return paths_.at(index).boundingRect().center().x();
}

QuiltPlan ChartQuilt::plan(const QuiltViewport& viewport, const std::vector<int>& unavailable,
                           const std::function<bool()>& cancelled) const
{
    QuiltPlan plan;
    if (viewport.bounds.isEmpty() || !std::isfinite(viewport.scale) || viewport.scale <= 0)
        return plan;
    double ppd = viewport.pixelsPerDegree;
    if (ppd <= 0) {
        constexpr double radiansPerDegree = 0.0174532925199433;
        const double y = viewport.bounds.center().y();
        const double cosLatitude = projection_ == OverlayProjection::WebMercator
            ? 1.0 / std::cosh(y * radiansPerDegree)
            : std::cos(std::clamp(y, -89.0, 89.0) * radiansPerDegree);
        ppd = 111319.49 * cosLatitude * 96.0 / (0.0254 * viewport.scale);
    }
    const double markMargin = std::max(0., viewport.boundaryMarkMargin) / ppd;
    const double dx = std::max(viewport.bounds.width() / 8, markMargin);
    const double dy = std::max(viewport.bounds.height() / 8, markMargin);
    const auto buffered = viewport.bounds.adjusted(-dx,-dy,dx,dy);
    const auto center=viewport.bounds.center();
    constexpr double radians=0.0174532925199433;
    const double latitude=projection_==OverlayProjection::WebMercator
        ? std::atan(std::sinh(-center.y()*radians))/radians : -center.y();
    QPainterPath screen;
    screen.addRect(viewport.bounds);
    std::vector<enc::quilt::Candidate> candidates;
    for (std::size_t i=0;i<paths_.size();++i) {
        if (cancelled && cancelled()) return {};
        const int index=int(i);
        if (std::find(unavailable.begin(),unavailable.end(),index)!=unavailable.end()) continue;
        const auto box=paths_[i].boundingRect();
        const double offset=period*std::round((center.x()-box.center().x())/period);
        if (!buffered.intersects(box.translated(offset,0))) continue;
        candidates.push_back({index,entries_[i].scale,!availableCoverage(paths_[i],screen).isEmpty(),
                              centers_[i].contains({center.x(),latitude})});
    }
    const double projectionFactor=projection_==OverlayProjection::WebMercator
        ? std::cosh(center.y()*radians) : 1./std::cos(std::clamp(center.y(),-89.,89.)*radians);
    const double denominator=viewport.quiltDenominator>0 ? viewport.quiltDenominator : viewport.scale*projectionFactor;
    enc::quilt::Selection chosen;
    {
        const std::lock_guard<std::mutex> lock(selectionMutex_);
        chosen=enc::quilt::select(candidates,selection_,denominator,ppd*360.);
    }
    const auto factor=denominator/viewport.scale;
    const QuiltScaleBand band{chosen.minDenominator/factor,chosen.maxDenominator/factor};
    const int reference=chosen.next.reference;
    if (reference>=0 && std::find(unavailable.begin(),unavailable.end(),reference)==unavailable.end() && screen.subtracted(availableCoverage(paths_[reference],screen)).isEmpty())
        chosen.order={reference};
    plan.selection=std::move(chosen.next);
    // 缓冲带可先为邻图留出地理空间，避免平移待帧期间用上一张图误绘。
    // 缓冲图从不参与参考图决策，并且只有进入视口后才会成为可见图。
    std::vector<int> order;
    for (const auto& candidate:candidates)
        if (!candidate.intersects && candidate.scale/denominator>.004 &&
            enc::quilt::scaleAtLeast(candidate.scale,chosen.allocationScale) &&
            std::find(chosen.order.begin(),chosen.order.end(),candidate.index)==chosen.order.end())
            order.push_back(candidate.index);
    order.insert(order.end(),chosen.order.begin(),chosen.order.end());
    std::stable_sort(order.begin(),order.end(),[&](int a,int b){return entries_[a].scale<entries_[b].scale;});
    // 在带缓冲的视野中只分配一次覆盖，随后裁到屏幕；仅落在缓冲带的图进入预读。
    QPainterPath remaining;
    remaining.addRect(buffered);
    for (int index : order) {
        if (index!=reference && !enc::quilt::scaleAtLeast(entries_[index].scale,chosen.allocationScale)) continue;
        if (cancelled && cancelled())
            return {};
        const auto owned = availableCoverage(paths_[index], remaining);
        if (owned.isEmpty())
            continue;
        const auto visible = viewport.bounds.contains(owned.boundingRect())
            ? owned : owned.intersected(screen).simplified();
        if (!visible.boundingRect().isEmpty() ||
            (markMargin > 0 &&
             owned.intersects(viewport.bounds.adjusted(-markMargin, -markMargin, markMargin, markMargin))))
            plan.visible.push_back({index, visible, owned, band});
        else if (plan.prefetch.size()<2)
            plan.prefetch.push_back(index);
        remaining = remaining.subtracted(owned);
        if (remaining.isEmpty()) break;
    }
    if (!plan.visible.empty() && reference>=0) plan.referenceCell=entries_[reference].id;
    return plan;
}

void ChartQuilt::accept(enc::quilt::State state) const
{
    const std::lock_guard<std::mutex> lock(selectionMutex_);
    selection_=std::move(state);
}

} // namespace enc::qt
