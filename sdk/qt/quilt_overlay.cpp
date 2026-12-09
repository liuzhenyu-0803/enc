// 归一化 Web Mercator 视口上的多单元叠加，目录覆盖和单元要素使用同一投影。
#include <enc/qt/quilt_overlay.h>
#include "day_portrayal.h"
#include "geo_path.h"
#include "boundary_marks.h"
#include "gl_line_style.h"
#include "overlay_frame_p.h"

#include <QPainter>
#include <cmath>
#include <utility>

namespace enc::qt {
namespace {

// 相机规约经度后可能和旧掩膜相差一整圈，只移动相机，保持已发布的所有掩膜对齐。
detail::LocalFrame drawingFrame(const OverlayFrame& frame, const ViewportCharts& charts)
{
    if (charts.layers.empty())
        return {};
    auto local = detail::localFrame(frame, OverlayProjection::WebMercator);
    const QuiltViewport viewport{local.view, frame.scaleDenominator, local.projection.m11()};
    if (local.view.isEmpty() || !charts.layers.front().patch.scales.contains(viewport))
        return {};
    if (!charts.viewport.bounds.isEmpty()) {
        const double shift = geo::period * std::round(
            (charts.viewport.bounds.center().x() - local.view.center().x()) / geo::period);
        local.view.translate(shift, 0);
        local.projection.translate(-shift, 0);
    }
    return local;
}

} // namespace

QuiltOverlay::QuiltOverlay(std::shared_ptr<const Catalog> catalog)
    : QuiltOverlay(std::move(catalog),{}) {}

// 普通拼图与预读沿用宿主在 UI 线程取得的建库显示密度。
QuiltOverlay::QuiltOverlay(std::shared_ptr<const Catalog> catalog,SencBuildSettings build)
    : catalog_(catalog ? std::move(catalog) : std::make_shared<const Catalog>()),
      quilt_(*catalog_, OverlayProjection::WebMercator),
      cache_(ChartCache::defaultBudgetBytes, OverlayProjection::WebMercator,build)
{
}

ViewportCharts QuiltOverlay::prepare(const OverlayFrame& frame, const std::function<bool()>& cancelled,
                                     const DepthDisplaySettings& settings, double physicalDpi)
{
    const auto local = detail::localFrame(frame, OverlayProjection::WebMercator);
    const double ppmm =
        (settings.displayPixelsPerMm > 0 ? settings.displayPixelsPerMm : physicalDpi / 25.4) / frame.devicePixelRatio;
    const double margin = std::isfinite(ppmm) && ppmm > 0 ? lookupEngine().boundaryMarkReach(ppmm) : 0;
    return readViewportCharts(*catalog_, quilt_, {local.view, frame.scaleDenominator, local.projection.m11(), margin,frame.quiltDenominator},
                              cache_, cancelled);
}

void QuiltOverlay::paint(QPainter& painter, const OverlayFrame& frame, const ViewportCharts& charts,
                         const DepthDisplaySettings& settings, ColorScheme scheme) const
{
    paint(painter,frame,charts,settings,scheme,ChartPass::All);
}

// 两个颜色附件共享规划结果、宿主裁剪和图幅优先级。
void QuiltOverlay::paint(QPainter& painter, const OverlayFrame& frame, const ViewportCharts& charts,
                         const DepthDisplaySettings& settings, ColorScheme scheme, ChartPass pass) const
{
    if (!painter.isActive())
        return;
    const auto local = drawingFrame(frame, charts);
    if (local.view.isEmpty())
        return;
    painter.save();
    painter.resetTransform();
    painter.setClipRect(frame.screenRect, Qt::IntersectClip);
    if (frame.screenClip)
        painter.setClipPath(*frame.screenClip, Qt::IntersectClip);
    painter.setWorldTransform(local.projection);
    // 拼接边界按像素裁剪，避免两幅相邻海图的半透明裁剪边在同一像素漏出底图。
    // 单元内部的线、符号和文字仍由 DayPortrayal 按各自的绘制方式抗锯齿。
    painter.setRenderHint(QPainter::Antialiasing, false);
    const auto blocked = pass == ChartPass::Text ? QPainterPath{} : quiltFootprint(quilt_, charts.layers, local.view);
    // 规划结果按优先级从高到低；高优先图最后落笔，点选从它开始。
    for (auto layer = charts.layers.rbegin(); layer != charts.layers.rend(); ++layer) {
        if (layer->portrayal) {
            layer->portrayal->paint(painter, layer->patch.drawingMask(), local.view, settings,
                                    frame.scaleDenominator, scheme, {}, true, pass);
            if (pass != ChartPass::Text) paintBoundaryMarks(
                painter, *layer->portrayal,
                {local.projection, frame.screenRect, layer->patch.drawingMask(), blocked, frame.scaleDenominator},
                settings, scheme);
        }
    }
    painter.restore();
}

std::vector<FeatureHit> QuiltOverlay::featuresAt(const QPointF& screen, const OverlayFrame& frame,
                                                const ViewportCharts& charts, double dpi,
                                                const DepthDisplaySettings& settings) const
{
    if (!frame.screenRect.contains(screen) || (frame.screenClip && !frame.screenClip->contains(screen)) ||
        !std::isfinite(dpi) || dpi <= 0)
        return {};
    const auto local = drawingFrame(frame, charts);
    if (local.view.isEmpty())
        return {};
    const auto world = local.projection.inverted().map(screen);
    for (const auto& layer : charts.layers) {
        const auto& mask = layer.patch.drawingMask();
        if (layer.portrayal && mask.contains(world)) {
            const auto pickMask =
                frame.screenClip ? mask.intersected(local.projection.inverted().map(*frame.screenClip)) : mask;
            auto hits = layer.portrayal->hitTest(screen, local.projection, pickMask, local.view, settings,
                                                 frame.scaleDenominator, dpi, frame.devicePixelRatio, frame.openGlSurface);
            for (auto& hit : hits)
                hit.cellId = quilt_.cellId(layer.patch.index);
            return hits;
        }
    }
    const auto blocked = quiltFootprint(quilt_, charts.layers, local.view);
    for (const auto& layer : charts.layers)
        if (layer.portrayal) {
            auto hits = pickBoundaryMarks(*layer.portrayal,
                                          {local.projection, frame.screenRect, layer.patch.drawingMask(), blocked,
                                           frame.scaleDenominator, frame.screenClip ? &*frame.screenClip : nullptr},
                                          screen, settings, dpi, frame.devicePixelRatio, frame.openGlSurface);
            if (!hits.empty()) {
                for (auto& hit : hits)
                    hit.cellId = quilt_.cellId(layer.patch.index);
                return hits;
            }
        }
    return {};
}

} // namespace enc::qt
