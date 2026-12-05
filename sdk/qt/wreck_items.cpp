// 将沉船的地理几何编译一次，按当前安全设置绘制轮廓、水深和危险符号。
#include "day_portrayal.h"
#include "depth_symbols.h"
#include "geo_path.h"
#include <enc/day_chart.h>
#include <QPainter>
#include <cmath>

namespace enc::qt {

// 面锚点及边以同一经度副本投影，保留填充内环和掩蔽边的区别。
void DayPortrayal::addWrecks(const DayChart& chart, double longitude)
{
    for (const auto& wreck : chart.wrecks) {
        if (!std::isfinite(wreck.position.lon) || !std::isfinite(wreck.position.lat) ||
            wreck.objectIndex < 0 || static_cast<std::size_t>(wreck.objectIndex) >= objects_.size())
            continue;
        const double x = longitude + std::remainder(wreck.position.lon - longitude, geo::period);
        CompiledWreck compiled{prepareWreck(wreck), {x, -wreck.position.lat}, {}};
        Item item;
        item.style = Style::Wreck;
        item.objectIndex = wreck.objectIndex;
        item.scaleMinimum = wreck.scaleMinimum;
        item.symbolIndex = static_cast<int>(wrecks_.size());
        for (const auto& area : wreck.areas)
            item.path.addPath(geo::alignTo(geo::projectPolygon(area), x));
        item.bounds = wreck.areas.empty() ? QRectF(compiled.anchor, QSizeF(0, 0)) : item.path.boundingRect();
        for (const auto& edge : wreck.edges) {
            auto path = geo::projectLine(edge.points);
            if (!path.isEmpty())
                compiled.edges.push_back({geo::alignTo(std::move(path), x),
                                          edge.positionQuality >= 2 && edge.positionQuality <= 9});
        }
        wrecks_.push_back(std::move(compiled));
        items_.push_back(std::move(item));
    }
}

// 空间索引预留最大笔迹半径，再按实际符号和水深数字收紧屏边查询。
bool DayPortrayal::visibleWreck(const Item& item, int copy, const QTransform& projection, const QRectF& targetScreen,
                                const DepthDisplaySettings& settings, double displayScale, double dpi) const
{
    const auto& wreck = wrecks_[item.symbolIndex];
    const auto style = wreckStyle(wreck.rules, settings);
    if (item.scaleMinimum > 0 && displayScale > item.scaleMinimum && !style.ignoreScaleMinimum)
        return false;
    const QPointF shift(copy * geo::period, 0);
    if (!item.path.isEmpty()) {
        const double edgeMargin = 2.0 * dpi / 25.4;
        if (projection.mapRect(item.bounds.translated(shift)).intersects(
                targetScreen.adjusted(-edgeMargin, -edgeMargin, edgeMargin, edgeMargin)))
            return true;
    }
    auto mark = wreckSymbol(style.glyph).bounds;
    if (style.lowAccuracy)
        mark = mark.united(wreckSymbol(WreckGlyph::LOWACC01).bounds);
    if (style.showDepth) {
        constexpr double half = soundingMarginMm * 96. / 25.4;
        mark = mark.united(QRectF(-half, -half, 2 * half, 2 * half));
    }
    const auto anchor = projection.map(wreck.anchor + shift);
    return targetScreen.intersects(QTransform::fromScale(dpi / 96., dpi / 96.).mapRect(mark).translated(anchor));
}

// 仅在显示条件选中填色时覆盖底图；中心的水深来自沉船自身。
void DayPortrayal::drawWreck(QPainter& painter, const Item& item, const QTransform& transform,
                             const QRectF& screen, const DepthDisplaySettings& settings,
                             double dpi, ColorScheme scheme) const
{
    const auto& wreck = wrecks_[item.symbolIndex];
    const auto style = wreckStyle(wreck.rules, settings);
    if (style.fill)
        painter.fillPath(transform.map(item.path), chartColor(scheme, *style.fill));
    const double mm = dpi / 25.4;
    const QPen boundary(chartColor(scheme, style.boundaryColor), style.boundaryWidth * 0.32 * mm,
                        style.boundaryStyle, Qt::FlatCap);
    const auto visible = screen.adjusted(-2 * mm, -2 * mm, 2 * mm, 2 * mm);
    for (const auto& edge : wreck.edges) {
        const auto box = transform.mapRect(edge.path.boundingRect());
        if (box.right() < visible.left() || box.left() > visible.right() ||
            box.bottom() < visible.top() || box.top() > visible.bottom())
            continue;
        const auto path = transform.map(edge.path);
        if (edge.lowAccuracy && style.useEdgeQuality)
            drawLowAccuracy(painter, path, screen, mm, scheme, ChartColor::CHBLK);
        else
            painter.strokePath(path, boundary);
    }
    drawWreckMark(painter, wreck.rules, style, transform.map(wreck.anchor), dpi, settings.safetyDepth, scheme);
}

} // namespace enc::qt
