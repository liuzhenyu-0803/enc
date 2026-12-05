// 将水下危险物编译进同一空间索引，按当前安全设置绘制轮廓、水深和条件符号。
#include "day_portrayal.h"
#include "depth_symbols.h"
#include "geo_path.h"
#include <enc/day_chart.h>
#include <QPainter>
#include <cmath>

namespace enc::qt {

namespace {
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
void DayPortrayal::addHazards(const DayChart& chart, double longitude)
{
    const auto add = [&](const UnderwaterHazard& hazard) {
        if (!std::isfinite(hazard.position.lon) || !std::isfinite(hazard.position.lat) ||
            hazard.objectIndex < 0 || static_cast<std::size_t>(hazard.objectIndex) >= objects_.size())
            return;
        const double x = longitude + std::remainder(hazard.position.lon - longitude, geo::period);
        CompiledHazard compiled{prepareHazard(hazard), {x, -hazard.position.lat}, {}};
        Item item;
        item.style = Style::Hazard;
        item.objectIndex = hazard.objectIndex;
        item.scaleMinimum = hazard.scaleMinimum;
        item.symbolIndex = static_cast<int>(hazards_.size());
        for (const auto& area : hazard.areas)
            item.path.addPath(geo::alignTo(geo::projectPolygon(area), x));
        item.bounds = hazard.areas.empty() ? QRectF(compiled.anchor, QSizeF(0, 0)) : item.path.boundingRect();
        for (const auto& edge : hazard.edges) {
            auto path = geo::projectLine(edge.points);
            if (path.isEmpty())
                continue;
            path = geo::alignTo(std::move(path), x);
            // 线的锚点可以远在视口外，索引仍须收纳水平、垂直及跨视口的每条边。
            if (compiled.rules.geometry == HazardGeometry::Line) {
                const auto box = path.boundingRect();
                item.bounds.setCoords(std::min(item.bounds.left(), box.left()), std::min(item.bounds.top(), box.top()),
                                      std::max(item.bounds.right(), box.right()), std::max(item.bounds.bottom(), box.bottom()));
            }
            compiled.edges.push_back({std::move(path), edge.positionQuality >= 2 && edge.positionQuality <= 9});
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
    if (item.scaleMinimum > 0 && displayScale > item.scaleMinimum && !style.ignoreScaleMinimum)
        return false;
    const QPointF shift(copy * geo::period, 0);
    if (hazard.rules.geometry != HazardGeometry::Point) {
        const double edgeMargin = 2.0 * dpi / 25.4;
        if (projection.mapRect(item.bounds.translated(shift))
                .adjusted(-edgeMargin, -edgeMargin, edgeMargin, edgeMargin).intersects(targetScreen))
            return true;
    }
    auto mark = hazardSymbol(style.glyph).bounds;
    if (style.lowAccuracy)
        mark = mark.united(hazardSymbol(HazardGlyph::LOWACC01).bounds);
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
                             double dpi, ColorScheme scheme) const
{
    const auto& hazard = hazards_[item.symbolIndex];
    const auto style = hazardStyle(hazard.rules, settings);
    const double mm = dpi / 25.4;
    // 固定表的四个直接面规则在符号化边界模式改用 NAVARE51，中心符号及掩蔽边不变。
    const auto& rules = hazard.rules;
    const bool symbolized = settings.symbolizedBoundaries && rules.geometry == HazardGeometry::Area &&
        ((rules.kind == HazardKind::Wreck && rules.category == 3) ||
         (rules.kind == HazardKind::Obstruction && rules.category == 7));
    if (style.fill || style.foulPattern) {
        const auto area = transform.map(item.path);
        if (style.fill)
            painter.fillPath(area, chartColor(scheme, *style.fill));
        if (style.foulPattern)
            drawFoulPattern(painter, area, screen, mm, scheme);
    }
    const double widthMm = style.boundaryWidth * 0.32;
    QPen boundary(chartColor(scheme, style.boundaryColor), widthMm * mm, style.boundaryStyle, Qt::FlatCap);
    // S-52 简单线的虚实距离与笔宽独立；Qt 的自定义间隔以笔宽为单位。
    if (style.boundaryStyle == Qt::DashLine)
        boundary.setDashPattern({3.6 / widthMm, 1.8 / widthMm});
    else if (style.boundaryStyle == Qt::DotLine)
        boundary.setDashPattern({0.6 / widthMm, 1.2 / widthMm});
    const auto visible = screen.adjusted(-2 * mm, -2 * mm, 2 * mm, 2 * mm);
    for (const auto& edge : hazard.edges) {
        const auto box = transform.mapRect(edge.path.boundingRect());
        if (box.right() < visible.left() || box.left() > visible.right() ||
            box.bottom() < visible.top() || box.top() > visible.bottom())
            continue;
        const auto path = transform.map(edge.path);
        if (symbolized) {
            lookupEngine().draw(painter,"LC(NAVARE51)",objects_[item.objectIndex],path,{},screen,dpi,scheme,{});
        } else if (edge.lowAccuracy && style.useEdgeQuality) {
            const auto ink = hazard.rules.geometry == HazardGeometry::Line && style.glyph != HazardGlyph::ISODGR01
                ? ChartColor::CHGRD : ChartColor::CHBLK;
            drawLowAccuracy(painter, path, screen, mm, scheme, ink);
        } else {
            painter.strokePath(path, boundary);
        }
    }
    drawHazardMark(painter, hazard.rules, style, transform.map(hazard.anchor), dpi, settings.safetyDepth, scheme);
}

} // namespace enc::qt
