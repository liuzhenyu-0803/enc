// 将已编译海图投到宿主指定的视口；绘制和点选共用覆盖掩膜与日期线处理。
#include <enc/qt/chart_overlay.h>
#include "day_portrayal.h"
#include "boundary_marks.h"
#include "geo_path.h"
#include "overlay_frame_p.h"

#include <QPainter>
#include <cmath>

namespace enc::qt {
// 将宿主的连续经度规约到附近的世界，反复越过日期线后仍只查询本帧的副本。
detail::LocalFrame detail::localFrame(const OverlayFrame& frame, OverlayProjection space)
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

// 与自动接边的海图使用同一覆盖几何及参考经度，保留源要素身份和条件图示。
ChartOverlay::ChartOverlay(const Cell& cell, const DayChart& chart, OverlayProjection projection)
    : projection_(projection), cellId_(cell.id), coverage_(geo::coveragePath(cell, projection)),
      footprint_(chartFootprint(cell, projection)),
      portrayal_(std::make_unique<DayPortrayal>(chart, coverage_.boundingRect().center().x(), projection))
{
}

ChartOverlay::~ChartOverlay() = default;

// 使用设备逻辑像素独立于宿主当前的世界变换；其既有裁剪区域仍在设备上生效。
void ChartOverlay::paint(QPainter& painter, const OverlayFrame& frame, const DepthDisplaySettings& settings,
                         ColorScheme scheme) const
{
    paint(painter,frame,settings,scheme,ChartPass::All);
}

// 图面通路负责边界笔迹；文字通路沿用同一视口的图幅归属。
void ChartOverlay::paint(QPainter& painter, const OverlayFrame& frame, const DepthDisplaySettings& settings,
                         ColorScheme scheme, ChartPass pass) const
{
    if (!painter.isActive())
        return;
    const auto local = detail::localFrame(frame, projection_);
    const auto mask = nearbyCoverage(coverage_, local.view);
    if (local.view.isEmpty())
        return;
    painter.save();
    painter.resetTransform();
    painter.setClipRect(frame.screenRect, Qt::IntersectClip);
    if (frame.screenClip)
        painter.setClipPath(*frame.screenClip, Qt::IntersectClip);
    painter.setWorldTransform(local.projection);
    painter.setRenderHint(QPainter::Antialiasing);
    // 底图已经由宿主画好，只提交海图图元，不铺满无数据背景。
    if (!mask.isEmpty())
        portrayal_->paint(painter, mask, local.view, settings, frame.scaleDenominator, scheme, {}, true, pass);
    if (pass != ChartPass::Text) paintBoundaryMarks(painter, *portrayal_,
                       {local.projection, frame.screenRect, coverage_, footprint_, frame.scaleDenominator}, settings,
                       scheme);
    painter.restore();
}

// 取与本帧绘制相同的覆盖和符号尺寸，从实际命中对象恢复其单元标识。
std::vector<FeatureHit> ChartOverlay::featuresAt(const QPointF& screen, const OverlayFrame& frame,
                                                double logicalDpi, const DepthDisplaySettings& settings) const
{
    if (!frame.screenRect.contains(screen) || (frame.screenClip && !frame.screenClip->contains(screen)) ||
        !std::isfinite(logicalDpi) || logicalDpi <= 0)
        return {};
    const auto local = detail::localFrame(frame, projection_);
    const auto mask = nearbyCoverage(coverage_, local.view);
    if (local.view.isEmpty())
        return {};
    const auto pickMask =
        frame.screenClip ? mask.intersected(local.projection.inverted().map(*frame.screenClip)) : mask;
    auto hits = portrayal_->hitTest(screen, local.projection, pickMask, local.view, settings, frame.scaleDenominator,
                                    logicalDpi, frame.devicePixelRatio, frame.openGlSurface);
    if (hits.empty())
        hits = pickBoundaryMarks(*portrayal_,
                                 {local.projection, frame.screenRect, coverage_, footprint_, frame.scaleDenominator,
                                  frame.screenClip ? &*frame.screenClip : nullptr},
                                 screen, settings, logicalDpi, frame.devicePixelRatio, frame.openGlSurface);
    for (auto& hit : hits)
        hit.cellId = cellId_;
    return hits;
}

} // namespace enc::qt
