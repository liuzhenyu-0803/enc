// 将已编译海图投到宿主指定的视口；绘制和点选共用覆盖掩膜与日期线处理。
#include <enc/qt/chart_overlay.h>
#include "day_portrayal.h"
#include "geo_path.h"

#include <QPainter>
#include <cmath>

namespace enc::qt {
namespace {

// 内部渲染的局部世界副本及与之严格配套的屏幕变换。
struct LocalFrame {
    QTransform projection;
    QRectF view;
};

// 将宿主的连续经度规约到附近的世界，反复越过日期线后仍只查询本帧的副本。
LocalFrame localFrame(const OverlayFrame& frame, OverlayProjection space)
{
    auto projection = frame.worldToScreen;
    const auto& screen = frame.screenRect;
    const double worldWidth = space == OverlayProjection::WebMercator ? 1.0 : geo::period;
    const double unitsPerDegree = worldWidth / geo::period;
    if (screen.width() < 1 || screen.height() < 1 || !std::isfinite(frame.scaleDenominator) ||
        frame.scaleDenominator <= 0 || projection.type() > QTransform::TxScale ||
        projection.m11() * unitsPerDegree < screen.width() / geo::maxViewportDegrees || projection.m22() <= 0 ||
        projection.m11() * unitsPerDegree > geo::maxPixelsPerDegree ||
        projection.m22() * unitsPerDegree > geo::maxPixelsPerDegree)
        return {};
    const double periodPixels = worldWidth * projection.m11();
    const double offset = projection.dx() - screen.center().x();
    if (std::abs(offset) > periodPixels / 2) {
        const double dx = screen.center().x() + std::remainder(offset, periodPixels);
        projection = QTransform(projection.m11(), 0, 0, projection.m22(), dx, projection.dy());
    }
    // 单元索引用以赤道和本初子午线为原点的 360 宽度。每帧只组合一次归一化变换。
    if (space == OverlayProjection::WebMercator) {
        projection.translate(0.5, 0.5);
        projection.scale(unitsPerDegree, unitsPerDegree);
    }
    bool invertible = false;
    const auto inverse = projection.inverted(&invertible);
    const auto view = inverse.mapRect(screen);
    if (!invertible || !std::isfinite(view.left()) || !std::isfinite(view.right()) ||
        !std::isfinite(view.top()) || !std::isfinite(view.bottom()))
        return {};
    return {projection, view};
}

// 只拼入本帧相交的世界副本；普通视口直接共享原路径，避免逐帧重做覆盖面的布尔运算。
QPainterPath visibleCoverage(const QPainterPath& coverage, const QRectF& view)
{
    const auto bounds = coverage.boundingRect();
    if (view.isEmpty() || bounds.isEmpty() || view.bottom() <= bounds.top() || view.top() >= bounds.bottom())
        return {};
    const int first = static_cast<int>(std::ceil((view.left() - bounds.right()) / geo::period));
    const int last = static_cast<int>(std::floor((view.right() - bounds.left()) / geo::period));
    if (first > last)
        return {};
    auto mask = first == 0 ? coverage : coverage.translated(first * geo::period, 0);
    for (int copy = first; copy < last; ++copy)
        mask = mask.united(coverage.translated((copy + 1) * geo::period, 0));
    return mask;
}
}

// 与自动接边的海图使用同一覆盖几何及参考经度，保留源要素身份和条件图示。
ChartOverlay::ChartOverlay(const Cell& cell, const DayChart& chart, OverlayProjection projection)
    : projection_(projection), cellId_(cell.id), coverage_(geo::coveragePath(cell, projection)),
      portrayal_(std::make_unique<DayPortrayal>(chart, coverage_.boundingRect().center().x(), projection))
{
}

ChartOverlay::~ChartOverlay() = default;

// 使用设备逻辑像素独立于宿主当前的世界变换；其既有裁剪区域仍在设备上生效。
void ChartOverlay::paint(QPainter& painter, const OverlayFrame& frame, const DepthDisplaySettings& settings,
                         ColorScheme scheme) const
{
    if (!painter.isActive())
        return;
    const auto local = localFrame(frame, projection_);
    const auto mask = visibleCoverage(coverage_, local.view);
    if (mask.isEmpty())
        return;
    painter.save();
    painter.resetTransform();
    painter.setClipRect(frame.screenRect, Qt::IntersectClip);
    painter.setWorldTransform(local.projection);
    painter.setRenderHint(QPainter::Antialiasing);
    // 底图已经由宿主画好，只提交海图图元，不铺满无数据背景。
    portrayal_->paint(painter, mask, local.view, settings, frame.scaleDenominator, scheme, {}, true);
    painter.restore();
}

// 取与本帧绘制相同的覆盖和符号尺寸，从实际命中对象恢复其单元标识。
std::vector<FeatureHit> ChartOverlay::featuresAt(const QPointF& screen, const OverlayFrame& frame,
                                                double logicalDpi, const DepthDisplaySettings& settings) const
{
    if (!frame.screenRect.contains(screen) || !std::isfinite(logicalDpi) || logicalDpi <= 0)
        return {};
    const auto local = localFrame(frame, projection_);
    const auto mask = visibleCoverage(coverage_, local.view);
    if (mask.isEmpty())
        return {};
    auto hits = portrayal_->hitTest(screen, local.projection, mask, local.view, settings,
                                    frame.scaleDenominator, logicalDpi);
    for (auto& hit : hits)
        hit.cellId = cellId_;
    return hits;
}

} // namespace enc::qt
