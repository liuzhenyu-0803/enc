// 在宿主底图上补全外缘的制度字样和航道虚线，避开相邻图幅、排除区和宿主裁剪。
#include "boundary_marks.h"
#include "day_portrayal.h"
#include "geo_path.h"
#include "gl_line_style.h"
#include <QPainter>
#include <QPaintEngine>
#include <algorithm>
#include <cmath>

namespace enc::qt
{
QPainterPath chartFootprint(const Cell& cell, OverlayProjection projection)
{
    QPainterPath mask;
    for (const auto& p : cell.coverage) {
        const auto exterior = geo::projectLine(p.outer, projection, true);
        mask = mask.isEmpty() ? exterior : mask.united(geo::alignTo(exterior, mask.boundingRect().center().x()));
    }
    return mask;
}

// 只组合靠近实际视口的世界副本，保留完整掩膜以测试视口外的源标位。
QPainterPath nearbyCoverage(const QPainterPath& path, const QRectF& view)
{
    const auto box = path.boundingRect();
    if (box.isEmpty() || view.isEmpty() || view.bottom() < box.top() || view.top() > box.bottom())
        return {};
    const auto first = int(std::ceil((view.left() - box.right()) / geo::period));
    const auto last = int(std::floor((view.right() - box.left()) / geo::period));
    QPainterPath mask;
    for (int copy = first; copy <= last; ++copy) {
        const auto part = copy ? path.translated(copy * geo::period, 0) : path;
        mask = mask.isEmpty() ? part : mask.united(part);
    }
    return mask;
}

QPainterPath quiltFootprint(const ChartQuilt& quilt, const std::vector<QuiltLayer>& layers, const QRectF& view)
{
    QPainterPath result;
    if (std::none_of(layers.begin(), layers.end(),
                     [](const auto& l) { return l.portrayal && l.portrayal->hasBoundaryMarks(); }))
        return result;
    for (const auto& layer : layers) {
        const auto p = nearbyCoverage(quilt.footprint(layer.patch.index), view);
        if (!p.isEmpty())
            result = result.isEmpty() ? p : result.united(p);
    }
    return result;
}

void DayPortrayal::visitBoundaryEdges(const QTransform& projection, const QRectF& expandedScreen,
                                      const DepthDisplaySettings& settings, double scale, bool gl,
                                      const std::function<void(const FeatureInfo&, const QPainterPath&, const QString*)>& visit) const
{
    const auto view = projection.inverted().mapRect(expandedScreen);
    for (auto index : boundaryItems_) {
        const auto& item = items_[index];
        const auto& data = lookups_[item.symbolIndex];
        const auto& mode = lookupMode(item, settings);
        const auto& object = objects_[item.objectIndex];
        const bool dash = gl && object.objectClass == "FAIRWY" && mode.commands.contains("LS(DASH,");
        if (mode.category > settings.displayCategory || !settings.showsMetadata(object.objectClass, mode.category) ||
            (mode.category && item.scaleMinimum > 0 && scale > item.scaleMinimum) ||
            (!dash && !mode.commands.contains("LC(MARSYS51)")))
            continue;
        const auto& edges = dash && data.hasDashEdges ? data.dashEdges : data.separateBoundary ? data.edges : item.path;
        const auto box = edges.boundingRect();
        if (edges.isEmpty() || view.top() > box.bottom() || view.bottom() < box.top())
            continue;
        const int first = int(std::ceil((view.left() - box.right()) / geo::period));
        const int last = int(std::floor((view.right() - box.left()) / geo::period));
        for (int copy = first; copy <= last; ++copy) {
            auto transform = projection;
            transform.translate(copy * geo::period, 0);
            visit(object, transform.map(edges), dash ? &mode.commands : nullptr);
        }
    }
}

namespace
{
// 只接受校准显示密度、字号与视口能解释的真实源边。相邻图幅拥有的像素始终保留。
template <class Visit>
void visitMarks(const DayPortrayal& chart, const BoundaryFrame& frame, const DepthDisplaySettings& settings,
                const QRectF& region, double ppmm, bool gl, Visit visit)
{
    if (!chart.hasBoundaryMarks() || region.isEmpty())
        return;
    const auto reach = std::max(lookupEngine().boundaryMarkReach(ppmm), gl ? std::max(1.,ppmm) : 0.);
    if (reach <= 0)
        return;
    const auto expanded = region.adjusted(-reach, -reach, reach, reach);
    const auto nearby = frame.projection.inverted().mapRect(expanded);
    const auto source = frame.projection.map(nearbyCoverage(frame.owned, nearby));
    if (source.isEmpty())
        return;
    QPainterPath area;
    area.addRect(region.intersected(frame.screen));
    if (frame.hostClip)
        area = area.intersected(*frame.hostClip);
    const auto outside = area.subtracted(frame.projection.map(nearbyCoverage(frame.blocked, nearby)));
    if (outside.isEmpty())
        return;
    chart.visitBoundaryEdges(
        frame.projection, expanded, settings, frame.scale, gl,
        [&](const FeatureInfo& object, const QPainterPath& edges, const QString* dash) {
            visit(object, outside, [&](QPainter& painter, ColorScheme scheme) {
                if (!dash)
                    lookupEngine().drawBoundaryMarks(painter, edges, source, region, scheme, ppmm);
                else
                    lookupEngine().drawBoundaryDashes(painter, *dash, edges, source, scheme,
                                                      ppmm * painter.device()->devicePixelRatioF());
            });
        });
}
} // namespace

void paintBoundaryMarks(QPainter& painter, const DayPortrayal& chart, const BoundaryFrame& frame,
                        const DepthDisplaySettings& settings, ColorScheme scheme)
{
    const auto ppmm = physicalPixelsPerMm(painter, settings.displayPixelsPerMm) / painter.device()->devicePixelRatioF();
    visitMarks(chart, frame, settings, frame.screen, ppmm, painter.paintEngine()->type() == QPaintEngine::OpenGL2,
               [&](const auto&, const auto& outside, auto draw) {
                   painter.save();
                   painter.resetTransform();
                   painter.setClipPath(outside, Qt::IntersectClip);
                   painter.setRenderHint(QPainter::Antialiasing);
                   draw(painter,scheme);
                   painter.restore();
               });
}

std::vector<FeatureHit> pickBoundaryMarks(const DayPortrayal& chart, const BoundaryFrame& frame, QPointF screen,
                                          const DepthDisplaySettings& settings, double dpi, double ratio, bool gl)
{
    std::vector<FeatureHit> hits;
    if (!frame.screen.contains(screen) || !std::isfinite(ratio) || ratio <= 0 || ratio > 16 || !std::isfinite(dpi) ||
        dpi <= 0)
        return hits;
    const auto world = frame.projection.inverted().map(screen);
    if (nearbyCoverage(frame.blocked, QRectF(world - QPointF(1e-8, 1e-8), QSizeF(2e-8, 2e-8))).contains(world))
        return hits;
    const double ppmm = (settings.displayPixelsPerMm > 0 ? settings.displayPixelsPerMm : dpi / 25.4) / ratio;
    const QRectF box(std::floor(screen.x()) - 3, std::floor(screen.y()) - 3, 7, 7);
    visitMarks(chart, frame, settings, box, ppmm, gl,
               [&](const FeatureInfo& object, const auto& outside, auto draw) {
                   QImage img((box.size() * ratio).toSize(), QImage::Format_ARGB32_Premultiplied);
                   img.setDevicePixelRatio(ratio);
                   img.fill(Qt::transparent);
                   QPainter painter(&img);
                   painter.translate(-box.topLeft());
                   painter.setRenderHint(QPainter::Antialiasing);
                   painter.setClipPath(outside);
                   draw(painter,ColorScheme::Day);
                   painter.end();
                   for (int y = 0; y < img.height(); ++y) {
                       const auto* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
                       if (std::any_of(row, row + img.width(), [](QRgb p) { return qAlpha(p) > 0; })) {
                           FeatureHit hit;
                           hit.feature = object;
                           hits.push_back(std::move(hit));
                           break;
                       }
                   }
               });
    return hits;
}
} // namespace enc::qt
