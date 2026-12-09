// 将水下危险物编译进同一空间索引，按当前安全设置绘制轮廓、水深和条件符号。
#include "day_portrayal.h"
#include "../src/senc_coordinates.h"
#include "depth_symbols.h"
#include "geo_path.h"
#include "gl_area_pattern.h"
#include "gl_chart_color.h"
#include "gl_line_style.h"
#include <enc/day_chart.h>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <set>
#include <unordered_set>

namespace enc::qt {

namespace {
// 对应 OpenCPN 的 VE、CE、EC、CC 三类连接线及内部边。反向引用共用 VE，独立判定两端。
struct CoastSegments {
    std::unordered_set<int> interiors;
    std::set<std::pair<int,int>> starts, ends, direct;

    // 同一条真实岸线的连续空间边共享连接节点，但分别持有各自的内部节点序列。
    explicit CoastSegments(const DayChart& chart)
    {
        const auto hasBoundary = [](const auto& objects) {
            return std::any_of(objects.begin(),objects.end(),[](const auto& object) { return !object.edges.empty(); });
        };
        if (!hasBoundary(chart.wrecks) && !hasBoundary(chart.obstructions)) return;
        for (const auto& feature : chart.features) {
            if (feature.object != DayObject::Coastline) continue;
            for (const auto& line : feature.lineEdges) {
                std::size_t first = 0;
                for (const auto& edge : line) {
                    if (edge.recordId && edge.end > first + 1) {
                        interiors.insert(edge.recordId);
                        starts.emplace(edge.startNode, edge.recordId);
                        ends.emplace(edge.recordId, edge.endNode);
                    } else if (edge.recordId) {
                        direct.emplace(edge.startNode, edge.endNode);
                    }
                    first = edge.end;
                }
            }
        }
    }

    // 空 optional 表示整边可绘。空路径表示整边均被占用，非空路径保留可见连接线。
    std::optional<QPainterPath> remaining(const HazardEdge& edge, OverlayProjection projection, double anchor) const
    {
        if (!edge.recordId || edge.points.size() < 2) return {};
        if (edge.points.size() == 2) {
            if (direct.count({edge.startNode, edge.endNode})) return QPainterPath{};
            return {};
        }
        if (!interiors.count(edge.recordId)) return {};
        QPainterPath path;
        const auto append = [&](std::size_t i) {
            path.addPath(geo::alignTo(geo::projectLine({edge.points[i],edge.points[i+1]},projection),anchor));
        };
        if (!starts.count({edge.startNode,edge.recordId})) append(0);
        if (!ends.count({edge.recordId,edge.endNode})) append(edge.points.size()-2);
        return path;
    }
};

// FOULAR01 的两个斜叉组成固定尺寸的重复图案。相位相对面固定，只枚举屏内的平铺单元。
void drawFoulPattern(QPainter& painter, const QPainterPath& area, QRectF screen, double mm, ColorScheme scheme)
{
    const QRectF bounds = area.boundingRect();
    const QRectF visible = screen.intersected(bounds);
    if (visible.isEmpty())
        return;
    const double dx = 7.20 * mm, dy = 8.34 * mm;
    const double firstX = bounds.left() + dx * std::floor((visible.left() - bounds.left()) / dx);
    const double firstY = bounds.top() + dy * std::floor((visible.top() - bounds.top()) / dy);
    painter.save();
    painter.setClipPath(area, Qt::IntersectClip);
    painter.setPen(QPen(chartColor(scheme, ChartColor::CHGRD), 0.30 * mm, Qt::SolidLine, Qt::FlatCap));
    for (double y = firstY; y <= visible.bottom(); y += dy) {
        for (double x = firstX; x <= visible.right(); x += dx) {
            for (QPointF offset : {QPointF(), QPointF(3.90 * mm, 4.44 * mm)}) {
                const QPointF start = QPointF(x, y) + offset;
                painter.drawLine(start, start + QPointF(1.8 * mm, 2.4 * mm));
                painter.drawLine(start + QPointF(1.8 * mm, 0), start + QPointF(0, 2.4 * mm));
            }
        }
    }
    painter.restore();
}
}

// 面锚点及边以同一经度副本投影，保留填充内环和掩蔽边的区别。
void DayPortrayal::addHazards(const DayChart& chart, double longitude, OverlayProjection projection,
                              const std::optional<GeoPoint>& patternCenter)
{
    const CoastSegments coast(chart);
    const auto add = [&](const UnderwaterHazard& hazard) {
        if (!std::isfinite(hazard.position.lon) || !std::isfinite(hazard.position.lat) ||
            hazard.objectIndex < 0 || static_cast<std::size_t>(hazard.objectIndex) >= objects_.size())
            return;
        const auto center=hazard.sourceExtent ? senc::hazardCenter(*hazard.sourceExtent,hazard.geometry) : hazard.position;
        const auto anchor=sencLines_ ? sencLines_->projectPoint(center) : geo::projectAnchor(center,longitude,projection);
        CompiledHazard compiled{prepareHazard(hazard), anchor, {}};
        Item item;
        item.style = Style::Hazard;
        item.objectIndex = hazard.objectIndex;
        item.scaleMinimum = hazard.scaleMinimum;
        item.symbolIndex = static_cast<int>(hazards_.size());
        for (const auto& area : hazard.areas)
            item.path.addPath(geo::alignTo(geo::projectPolygon(area, projection), anchor.x()));
        item.bounds = hazard.areas.empty() ? QRectF(compiled.anchor, QSizeF(0, 0)) : item.path.boundingRect();
        if (patternCenter && !hazard.areas.empty())
            compiled.patternAnchor = lookup::patternAnchor(*patternCenter, item.bounds, longitude, projection);
        for (const auto& edge : hazard.edges) {
            auto path = geo::projectLine(edge.points, projection);
            if (path.isEmpty())
                continue;
            path = geo::alignTo(std::move(path), anchor.x());
            // 线的锚点可以远在视口外，索引仍须收纳水平、垂直及跨视口的每条边。
            if (compiled.rules.geometry == HazardGeometry::Line) {
                const auto box = path.boundingRect();
                item.bounds.setCoords(std::min(item.bounds.left(), box.left()), std::min(item.bounds.top(), box.top()),
                                      std::max(item.bounds.right(), box.right()), std::max(item.bounds.bottom(), box.bottom()));
            }
            QPainterPath glDashPath;
            if (edge.reversed && edge.points.size() > 3)
                geo::appendDashEdge(glDashPath, edge.points, true, projection, anchor.x());
            compiled.edges.push_back({std::move(path), edge.positionQuality >= 2 && edge.positionQuality <= 9,
                                      std::move(glDashPath), coast.remaining(edge,projection,anchor.x())});
        }
        hazards_.push_back(std::move(compiled));
        items_.push_back(std::move(item));
    };
    for (const auto& wreck : chart.wrecks)
        add(wreck);
    for (const auto& obstruction : chart.obstructions)
        add(obstruction);
}

// 空间索引预留最大笔迹半径，再按实际符号和水深数字收紧屏边查询。
bool DayPortrayal::visibleHazard(const Item& item, int copy, const QTransform& projection, const QRectF& targetScreen,
                                const DepthDisplaySettings& settings, double displayScale, double dpi) const
{
    const auto& hazard = hazards_[item.symbolIndex];
    const auto style = hazardStyle(hazard.rules, settings);
    if (!style.showBoundary && hazard.rules.geometry == HazardGeometry::Line) return false;
    if (item.scaleMinimum > 0 && displayScale > item.scaleMinimum && !style.ignoreScaleMinimum)
        return false;
    const QPointF shift(copy * geo::period, 0);
    if (hazard.rules.geometry != HazardGeometry::Point) {
        const double edgeMargin = 2.0 * dpi / 25.4;
        if (projection.mapRect(item.bounds.translated(shift))
                .adjusted(-edgeMargin, -edgeMargin, edgeMargin, edgeMargin).intersects(targetScreen))
            return true;
    }
    const auto markBounds = [](HazardGlyph glyph) {
        const auto* bitmap = hazardBitmap(glyph, ColorScheme::Day);
        return bitmap ? bitmap->bounds96 : QRectF{};
    };
    auto mark = markBounds(style.glyph);
    if (style.showWreckLabel && (settings.textGroups.count(-1) || settings.textGroups.count(21)))
        mark = mark.united(QTransform::fromScale(96./dpi,96./dpi).mapRect(wreckLabel(dpi,1,ColorScheme::Day,false).bounds));
    if (style.showSafeClearance)
        mark = mark.united(markBounds(HazardGlyph::WRECKS07));
    if (style.lowAccuracy)
        mark = mark.united(markBounds(style.qualityGlyph));
    if (style.showDepth) {
        constexpr double half = soundingMarginMm * 96. / 25.4;
        mark = mark.united(QRectF(-half, -half, 2 * half, 2 * half));
    }
    const auto anchor = projection.map(hazard.anchor + shift);
    return targetScreen.intersects(QTransform::fromScale(dpi / 96., dpi / 96.).mapRect(mark).translated(anchor));
}

// 直接指令的透明符号保留底图；条件图案、边线和中心水深属于同一源对象。
void DayPortrayal::drawHazard(QPainter& painter, const Item& item, const QTransform& transform,
                             const QRectF& screen, const DepthDisplaySettings& settings,
                             double dpi, ColorScheme scheme, PaintPass pass, bool glHit) const
{
    const auto& hazard = hazards_[item.symbolIndex];
    const auto style = hazardStyle(hazard.rules, settings);
    if (!style.showBoundary && hazard.rules.geometry == HazardGeometry::Line) return;
    const double mm = dpi / 25.4;
    const bool openGl = painter.paintEngine()->type() == QPaintEngine::OpenGL2;
    if (pass != PaintPass::Details && (style.fill || style.foulPattern)) {
        const auto area = transform.map(item.path);
        if (style.fill) {
            painter.save();
            if (openGl) painter.setRenderHint(QPainter::Antialiasing, false);
            painter.fillPath(area, glChartColor(painter, chartColor(scheme, *style.fill)));
            painter.restore();
        }
        if (style.foulPattern) {
            if (openGl) {
                const QPointF origin = hazard.patternAnchor ? transform.map(*hazard.patternAnchor) : QPointF{};
                lookupEngine().draw(painter, "AP(FOULAR01)", objects_[item.objectIndex], area, {}, screen,
                                    dpi, scheme, {}, nullptr, settings.displayPixelsPerMm, origin);
            } else drawFoulPattern(painter, area, screen, mm, scheme);
        }
    }
    if (pass == PaintPass::AreaFill) return;
    const double widthMm = style.boundaryWidthMm();
    QPen boundary(chartColor(scheme, style.boundaryColor), widthMm * mm, Qt::SolidLine, Qt::FlatCap);
    // S-52 简单线的虚实距离与笔宽独立；Qt 的自定义间隔以笔宽为单位。
    if (const auto dash = style.dashPatternMm())
        boundary.setDashPattern({(*dash)[0] / widthMm, (*dash)[1] / widthMm});
    const auto visible = screen.adjusted(-2 * mm, -2 * mm, 2 * mm, 2 * mm);
    for (const auto& edge : hazard.edges) {
        const bool coastWins = (openGl || glHit) && style.priority < 7 && edge.afterCoast.has_value();
        const auto& visibleEdge = coastWins ? *edge.afterCoast : edge.path;
        if (visibleEdge.isEmpty()) continue;
        const auto box = transform.mapRect(visibleEdge.boundingRect());
        if (box.right() < visible.left() || box.left() > visible.right() ||
            box.bottom() < visible.top() || box.top() > visible.bottom())
            continue;
        if (style.symbolizedBoundary) {
            lookupEngine().draw(painter,"LC(NAVARE51)",objects_[item.objectIndex],transform.map(visibleEdge),{},screen,dpi,scheme,{},
                                nullptr,settings.displayPixelsPerMm);
        } else if (style.useEdgeQuality && (edge.lowAccuracy ||
                   (hazard.rules.kind == HazardKind::Wreck && style.lowAccuracy))) {
            drawLowAccuracy(painter, transform.map(visibleEdge), screen, mm, scheme, style.lowAccuracyEdgeColor(hazard.rules.geometry));
        } else if (openGl) {
            const auto type = style.boundaryStyle == StrokePattern::Dots ? Qt::DotLine
                            : style.boundaryStyle == StrokePattern::Dashes ? Qt::DashLine : Qt::SolidLine;
            const auto& path = !coastWins && type != Qt::SolidLine && !edge.glDashPath.isEmpty() ? edge.glDashPath : visibleEdge;
            strokeGlCartographicLine(painter, transform.map(path), glChartColor(painter, chartColor(scheme, style.boundaryColor)),
                                     style.boundaryWidth, type, settings.displayPixelsPerMm);
        } else {
            painter.strokePath(transform.map(visibleEdge), boundary);
        }
    }
    drawHazardMark(painter, hazard.rules, style, transform.map(hazard.anchor), dpi, settings.safetyDepth, scheme,
                   &settings.textGroups, hazard.rules.geometry==HazardGeometry::Area ? transform.mapRect(item.bounds) : QRectF{});
}

} // namespace enc::qt
