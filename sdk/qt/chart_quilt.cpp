// 根据 S-57 航海用途、编图比例尺及扣除无数据区的覆盖面规划接边。
#include <enc/qt/chart_quilt.h>
#include <enc/catalog.h>
#include "geo_path.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace enc::qt {
namespace {
using geo::alignTo;
using geo::projectPolygon;
using geo::period;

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

ChartQuilt::ChartQuilt(const Catalog& catalog)
{
    for (const auto& cell : catalog.cells) {
        entries_.push_back({cell.id, cell.scale, cell.usage});
        paths_.push_back(coveragePath(cell));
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
    const double ppd = viewport.pixelsPerDegree > 0 ? viewport.pixelsPerDegree :
        111319.49 * std::cos(std::clamp(viewport.bounds.center().y(), -89.0, 89.0) *
                             0.0174532925199433) * 96.0 / (0.0254 * viewport.scale);
    const auto eligible = [&](int index) { return viewport.scale <= 2.0 * entries_[index].scale; };
    const double dx = viewport.bounds.width() / 8;
    const double dy = viewport.bounds.height() / 8;
    const auto buffered = viewport.bounds.adjusted(-dx, -dy, dx, dy);
    std::vector<int> order;
    QuiltScaleBand band;
    for (int index : overviewOrder_) {
        if (cancelled && cancelled())
            return {};
        if (std::find(unavailable.begin(), unavailable.end(), index) != unavailable.end())
            continue;
        const QRectF box = paths_[index].boundingRect();
        // 优先级排序仅处理缓冲视口附近的单元，跨日界线时用最近的世界副本初筛。
        const double offset = period * std::round((buffered.center().x() - box.center().x()) / period);
        if (!buffered.intersects(box.translated(offset, 0)))
            continue;
        // 仅有细图时允许补空；缩成几个像素的港图在世界概览中无需解码。
        const auto scaleLimit = 2.0 * entries_[index].scale;
        if (eligible(index)) {
            band.maxScale = std::min(band.maxScale,scaleLimit);
            order.push_back(index);
        } else {
            band.minScale = std::max(band.minScale,scaleLimit);
            const auto resolution = 32.0 / std::max(box.width(), box.height());
            if (ppd >= resolution) {
                band.minPixels = std::max(band.minPixels,resolution);
                order.push_back(index);
            } else {
                band.maxPixels = std::min(band.maxPixels,resolution);
            }
        }
    }
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        const bool fit = eligible(a);
        if (fit != eligible(b))
            return fit;
        const auto& left = entries_[a];
        const auto& right = entries_[b];
        // 满足显示比例尺时优先靠泊、港口等较详细航海用途；过细的备选图优先接近当前比例尺。
        if (fit && left.usage != right.usage)
            return left.usage > right.usage;
        if (left.scale != right.scale)
            return fit ? left.scale < right.scale : left.scale > right.scale;
        if (left.usage != right.usage)
            return left.usage > right.usage;
        if (left.id != right.id)
            return left.id < right.id;
        return a < b;
    });
    QPainterPath screen;
    screen.addRect(viewport.bounds);
    // 在带缓冲的视野中只分配一次覆盖，随后裁到屏幕；仅落在缓冲带的图进入预读。
    QPainterPath remaining;
    remaining.addRect(buffered);
    for (int index : order) {
        if (cancelled && cancelled())
            return {};
        const auto owned = availableCoverage(paths_[index], remaining);
        if (owned.isEmpty())
            continue;
        const auto visible = viewport.bounds.contains(owned.boundingRect())
            ? owned : owned.intersected(screen).simplified();
        if (!visible.boundingRect().isEmpty())
            plan.visible.push_back({index, visible, owned, band});
        else if (plan.prefetch.size() < 2)
            plan.prefetch.push_back(index);
        remaining = remaining.subtracted(owned);
        if (remaining.isEmpty())
            break;
    }
    return plan;
}

} // namespace enc::qt
