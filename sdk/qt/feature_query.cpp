// 航标、线、面和测深的屏幕命中与绘图候选共用一个索引和显示次序。
#include "day_portrayal.h"
#include "depth_symbols.h"
#include "nav_parts.h"
#include "nav_flare.h"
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

// 空心沉船仍可在地理锚点选中，前提是有非透明图集像素落在实际海图覆盖内。
bool bitmapInClip(const HazardBitmap& mark, QPointF anchor, double dpi, double ratio, const QPainterPath& clip)
{
    const auto target = hazardBitmapBounds(mark.bounds96,dpi,ratio).translated(anchor);
    if (target.isEmpty()) return false;
    QTransform toScreen;
    toScreen.translate(target.x(),target.y());
    toScreen.scale(target.width()/mark.image.width(),target.height()/mark.image.height());
    const auto local = toScreen.inverted().map(clip);
    if (local.contains(QRectF(mark.image.rect()))) return true;
    const auto pixels = local.boundingRect().toAlignedRect().intersected(mark.image.rect());
    for (int y = pixels.top(); y <= pixels.bottom(); ++y) {
        for (int x = pixels.left(); x <= pixels.right(); ++x) {
            if (qAlpha(mark.image.pixel(x, y)) && local.intersects(QRectF(x, y, 1, 1)))
                return true;
        }
    }
    return false;
}

// 顶标或灯光可能偏离所属的海图位置。点击锚点仍可选择任何实际伸入可见覆盖的部分。
bool hasVisibleSymbol(const NavSymbol& symbol, const QPointF& anchor, double dpi,
                      const QPainterPath& visibleScreen, const std::set<int>* groups = nullptr,
                      double density = 0, double ratio = 1)
{
    QTransform placement;
    placement.translate(anchor.x(), anchor.y());
    placement.scale(dpi / 96.0, dpi / 96.0);
    const auto localClip = placement.inverted().map(visibleScreen);
    const auto flare = lightFlareTexture(symbol, density, ColorScheme::Day);
    if (flare.active) {
        QTransform position;
        position.translate(anchor.x(),anchor.y());
        position.scale(1./ratio,1./ratio);
        if (position.inverted().map(visibleScreen).intersects(flare.ink)) return true;
    }
    if (!flare.active && localClip.contains(symbol.bounds))
        return true;
    for (const auto& part : symbol.parts) {
        if (!(part.lightFlare && flare.active) && part.visible(groups) && localClip.intersects(part.shape))
            return true;
    }
    return false;
}

// 对可点击的实际轮廓应用最后的视口和接边裁剪，掩膜外的笔迹不能通过余量命中。
bool navHitInClip(const NavSymbol& symbol, const QPointF& anchor, const QPointF& screen, double dpi,
                  double radius, const QPainterPath& visibleScreen, const std::set<int>& groups, double density, double ratio)
{
    const auto offset = screen - anchor;
    if (!hitNavSymbol(symbol, offset, dpi, radius, &groups,density,ratio))
        return false;
    // 标位本身代表同一位置上的所有可见符号，包含移到支架上方的顶标。
    if (QPointF::dotProduct(offset, offset) <= radius * radius)
        return hasVisibleSymbol(symbol, anchor, dpi, visibleScreen, &groups,density,ratio);
    QPainterPath probe;
    probe.addEllipse(screen, radius, radius);
    return hasVisibleSymbol(symbol, anchor, dpi, visibleScreen.intersected(probe), &groups,density,ratio);
}

// 仅有实际墨迹伸入可见区域时才接受点选。
bool containsInk(const QImage& image)
{
    for (int y = 0; y < image.height(); ++y) {
        const auto* pixels = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x)
            if (qAlpha(pixels[x]) > 8) return true;
    }
    return false;
}

} // namespace

void DayPortrayal::addNavigation(const DayChart& chart, double longitude, OverlayProjection projection)
{
    using Position = std::pair<double, double>;
    std::map<Position, std::map<QString,int>> textRows;
    std::map<Position, std::vector<int>> lights;
    for (const auto& point : chart.navPoints)
        if (point.objectIndex >= 0 && std::size_t(point.objectIndex) < objects_.size() &&
            objects_[point.objectIndex].objectClass == "LIGHTS")
            lights[{point.position.lon, point.position.lat}].push_back(point.objectIndex);
    const auto start = items_.size();
    for (const auto& point : chart.navPoints) {
        if (!std::isfinite(point.position.lon) || !std::isfinite(point.position.lat) ||
            point.objectIndex < 0 || static_cast<std::size_t>(point.objectIndex) >= objects_.size())
            continue;
        const auto& object = objects_[point.objectIndex];
        if (object.objectClass != "LIGHTS" && lookupEngine().ready()) continue;
        const Position pos{point.position.lon, point.position.lat};
        int row = 0;
        bool multiple = false, extended = false;
        if (object.objectClass == "LIGHTS") {
            const auto& colocated = lights.at(pos);
            multiple = colocated.size() > 1;
            extended = std::any_of(colocated.begin(), colocated.end(), [&](int index) {
                return index != point.objectIndex && nav::extendSectorArc(object, objects_[index]);
            });
            auto& rows = textRows[pos];
            const auto key = nav::lightChartText(object);
            const auto inserted = rows.emplace(key,int(rows.size()));
            row = inserted.second ? inserted.first->second : -1;
        }
        auto symbol = compileNavSymbol(object, row, multiple, extended);
        if (!symbol.lightDescriptionCommand.isEmpty() && lookupEngine().find(object,LookupTable::Simplified)) {
            symbol.parts.erase(std::remove_if(symbol.parts.begin(),symbol.parts.end(),
                [](const auto& part){ return part.textGroup == 23; }),symbol.parts.end());
            // 灯质由独立 TX 绘制，视口索引只需保留此符号自身还可见的笔迹。
            symbol.bounds = {};
            for (const auto& part : symbol.parts)
                symbol.bounds = symbol.bounds.united(part.shape.boundingRect());
        }
        if (symbol.parts.empty())
            continue;
        const auto& box = symbol.bounds;
        flareExtentHpgl_ = std::max(flareExtentHpgl_, lightFlareHpglExtent(symbol));
        navReach96_ = std::max({navReach96_, std::abs(box.left()), std::abs(box.right()),
                                std::abs(box.top()), std::abs(box.bottom())});
        Item item;
        item.style = Style::Navigation;
        item.objectIndex = point.objectIndex;
        item.scaleMinimum = point.scaleMinimum;
        item.symbolIndex = static_cast<int>(navSymbols_.size());
        item.bounds = QRectF(geo::projectAnchor(point.position, longitude, projection), QSizeF(0, 0));
        navSymbols_.push_back(std::move(symbol));
        items_.push_back(std::move(item));
    }
    // 同优先级且同位时让灯光叠在基础标记上，其余航标保持源记录的相对顺序。
    std::stable_partition(items_.begin() + start, items_.end(), [this](const Item& item) {
        return objects_[item.objectIndex].objectClass != "LIGHTS";
    });
}

DepthContourStyle DayPortrayal::Item::contourStyle(double requested, std::optional<double> selected) const
{
    return depthContourStyle({depth, upper, depthAreaLine, style == Style::DashedContour}, requested, selected);
}

int DayPortrayal::priorityOf(const Item& item, const DepthDisplaySettings& settings, std::optional<double> selected) const
{
    if (item.style == Style::Lookup) return item.textOnly ? 8 : lookupMode(item, settings).priority;
    if (item.style == Style::SeabedBoundary) return DepthContourStyle{true, item.unreliable}.priority();
    if (item.style == Style::Navigation) return navSymbols_[item.symbolIndex].priority;
    if (item.style == Style::Hazard) return hazardStyle(hazards_[item.symbolIndex].rules, settings).priority;
    if (item.style <= Style::Land) return DepthAreaStyle::priority;
    if (item.style == Style::Sounding) return 4;
    if (item.style == Style::Contour || item.style == Style::DashedContour)
        return item.contourStyle(settings.safetyContour, selected).priority();
    return 7;
}

std::vector<DayPortrayal::Candidate> DayPortrayal::visibleItems(const QRectF& target,
    const QTransform& projection, const DepthDisplaySettings& settings, double displayScale, double dpi, double ratio,
    bool openGl, ChartPass pass) const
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
    if (pass != ChartPass::Text) query(geometryRoot_, 4.0 * dpi / 25.4, 0);
    if (pass != ChartPass::Text && settings.showSoundings && settings.displayCategory >= 2)
        query(soundingsRoot_, soundingMarginMm * dpi / 25.4, displayScale);
    const auto targetScreen = projection.mapRect(target).adjusted(-1, -1, 1, 1);
    const auto selected = effectiveSafetyContour(settings.safetyContour);
    // 安全等深线独立于 SCAMIN，普通面线用原始要素的 SCAMIN。
    candidates.erase(std::remove_if(candidates.begin(), candidates.end(), [&](const Candidate& entry) {
        const auto& item = items_[entry.first];
        const bool contour = item.style == Style::Contour || item.style == Style::DashedContour;
        const bool safety = contour && item.contourStyle(settings.safetyContour, selected).safety;
        if (contour && !safety && settings.displayCategory < 2) return true;
        return item.scaleMinimum > 0 && displayScale > item.scaleMinimum && !safety;
    }), candidates.end());
    // 孤立危险的比例尺豁免取决于航海员当前设置，先按视口查询，再用实际样式筛选。
    const auto firstHazard = candidates.size();
    double hazardReach = hazardMarginMm * dpi / 25.4;
    if (hazardRoot_ && (settings.textGroups.count(-1) || settings.textGroups.count(21))) {
        const auto box = wreckLabel(dpi,1,ColorScheme::Day,false).bounds;
        hazardReach = std::max({hazardReach,std::abs(box.left()),std::abs(box.right()),
                                std::abs(box.top()),std::abs(box.bottom())});
    }
    query(hazardRoot_, hazardReach + 1.0, 0);
    candidates.erase(std::remove_if(candidates.begin() + firstHazard, candidates.end(), [&](const Candidate& entry) {
        const auto& item = items_[entry.first];
        if (settings.displayCategory < 2 && !hazardStyle(hazards_[item.symbolIndex].rules, settings).displayBase)
            return true;
        return !visibleHazard(item, entry.second, projection, targetScreen, settings, displayScale, dpi);
    }), candidates.end());
    const auto navStart = candidates.size();
    const double flareDensity = openGl ? (settings.displayPixelsPerMm > 0 ? settings.displayPixelsPerMm : dpi*ratio/25.4) : 0.;
    const double navReach = navReach96_ * std::max(dpi,flareDensity*25.4/ratio) / 96.0;
    query(navigationRoot_, std::max(navReach, lightFlarePixelExtent(flareExtentHpgl_, flareDensity) / ratio) + 2.,
          displayScale);
    // 搜索半径由最长名称决定，再用每个符号的实际屏幕范围剔除短名称的远处锚点。
    candidates.erase(std::remove_if(candidates.begin() + navStart, candidates.end(), [&](const Candidate& entry) {
        const auto& item = items_[entry.first];
        if (settings.displayCategory < 1) return true;
        const auto anchor = projection.map(item.bounds.topLeft() + QPointF(entry.second * geo::period, 0));
        const auto& symbol = navSymbols_[item.symbolIndex];
        auto bounds = QTransform::fromScale(dpi / 96., dpi / 96.).mapRect(symbol.bounds);
        const auto flare = lightFlareTexture(symbol,flareDensity,ColorScheme::Day);
        if (flare.active) bounds = bounds.united(QTransform::fromScale(1./ratio,1./ratio).mapRect(flare.ink.boundingRect()));
        bounds.translate(anchor);
        return !targetScreen.contains(anchor) && !targetScreen.intersects(bounds);
    }), candidates.end());
    const auto lookupStart = candidates.size();
    query(lookupRoot_, lookupReach96_ * dpi / 96. + 2, 0);
    candidates.erase(std::remove_if(candidates.begin() + lookupStart, candidates.end(), [&](const Candidate& entry) {
        const auto& item = items_[entry.first];
        if ((pass == ChartPass::Text && !item.textOnly) || (pass == ChartPass::Graphics && item.textOnly)) return true;
        if (item.style == Style::SeabedBoundary)
            return !showSeabedSafetyEdge(item.depth, item.upper, item.sharedContour, settings.safetyContour, selected);
        const auto& mode = lookupMode(item, settings);
        if (item.textOnly && lookups_[item.symbolIndex].primitive == 1 &&
            !settings.showsPointText(objects_[item.objectIndex].objectClass)) return true;
        const bool empty = item.textOnly ? mode.text.isEmpty() || settings.textGroups.empty() : mode.commands.isEmpty();
        if (mode.category > settings.displayCategory ||
            empty || (mode.category && item.scaleMinimum > 0 && displayScale > item.scaleMinimum))
            return true;
        const auto& objectClass = objects_[item.objectIndex].objectClass;
        if ((!settings.showQuality && objectClass == "M_QUAL") || !settings.showsAnchorClass(objectClass)) return true;
        const auto bounds = projection.mapRect(item.bounds.translated(entry.second * geo::period, 0));
        const double margin = (item.textOnly ? mode.textMargin96 : mode.margin96) * dpi / 96. + 1.;
        return !bounds.adjusted(-margin, -margin, margin, margin).intersects(targetScreen);
    }), candidates.end());
    // OpenCPN 将 SENC 要素追加到同优先级、同几何类的规则链，同位灯与系泊浮标也遵循源顺序。
    std::sort(candidates.begin(), candidates.end(), [&](const Candidate& a, const Candidate& b) {
        const int left = priorityOf(items_[a.first],settings,selected), right = priorityOf(items_[b.first],settings,selected);
        if (left != right) return left < right;
        if (openGl) {
            const auto rank = [&](const Candidate& c) {
                const int source = items_[c.first].objectIndex;
                return source >= 0 ? objects_[source].drawOrder() : std::int64_t{-1};
            };
            const auto first = rank(a), second = rank(b);
            return first != second ? first < second : a < b;
        }
        const auto light = [&](const Candidate& c) {
            const auto& item = items_[c.first];
            return item.style == Style::Navigation && objects_[item.objectIndex].objectClass == "LIGHTS";
        };
        if (light(a) != light(b)) return light(a) < light(b);
        return a < b;
    });
    return candidates;
}

std::vector<FeatureHit> DayPortrayal::hitTest(const QPointF& screen, const QTransform& projection,
    const QPainterPath& coverage, const QRectF& viewport, const DepthDisplaySettings& settings,
    double displayScale, double dpi, double ratio, bool openGl, bool priorityThree) const
{
    bool invertible = false;
    const auto inverse = projection.inverted(&invertible);
    const auto world = inverse.map(screen);
    if (!invertible || !viewport.contains(world) || !coverage.contains(world) || dpi <= 0 ||
        !std::isfinite(ratio) || ratio <= 0 || ratio > 16)
        return {};
    // 窄线、数字和符号留三个逻辑像素的点击余量，面内查询始终取点击点本身。
    constexpr int radius = 3;
    const QRect pickBox(QPoint(static_cast<int>(std::floor(screen.x())) - radius,
                               static_cast<int>(std::floor(screen.y())) - radius),
                        QSize(2 * radius + 1, 2 * radius + 1));
    const auto candidates = visibleItems(inverse.mapRect(QRectF(pickBox)), projection, settings, displayScale, dpi,ratio,openGl);
    TextLayout labels;
    if (settings.declutterText && !settings.textGroups.empty()) {
        const auto all = visibleItems(viewport.intersected(coverage.boundingRect()),projection,settings,displayScale,dpi,ratio,openGl);
        labels = placeLabels(orderedLabels(all,settings),projection,settings,dpi,ratio);
    }
    QPainterPath viewBox;
    viewBox.addRect(viewport);
    const auto visibleScreen = projection.map(coverage.intersected(viewBox));
    const auto selected = effectiveSafetyContour(settings.safetyContour);
    QImage ink((QSizeF(pickBox.size())*ratio).toSize(),QImage::Format_ARGB32_Premultiplied);
    ink.setDevicePixelRatio(ratio);
    std::vector<FeatureHit> hits;
    std::set<int> returned;
    const auto ordered = openGl ? orderedLabels(candidates,settings) : std::vector<Candidate>{};
    const auto order = paintOrder(candidates,ordered,settings,selected,openGl,priorityThree);
    for (auto it = order.steps.rbegin(); it != order.steps.rend(); ++it) {
        const auto& item = items_[it->id.first];
        const auto entry = labels.find(it->id);
        const auto* text = entry == labels.end() ? nullptr : &entry->second;
        if (item.objectIndex < 0 || static_cast<std::size_t>(item.objectIndex) >= objects_.size() ||
            returned.count(item.objectIndex))
            continue;
        const double offset = it->id.second * geo::period;
        auto placement = projection;
        placement.translate(offset, 0);
        bool matched = false;
        if (item.style <= Style::Land) {
            matched = item.path.contains(world - QPointF(offset, 0));
        } else if (item.style == Style::Navigation && it->pass != PaintPass::Labels) {
            static const std::set<int> noText;
            const auto& allowed = text ? text->groups : settings.navigationTextGroups(objects_[item.objectIndex].objectClass);
            matched = navHitInClip(navSymbols_[item.symbolIndex], placement.map(item.bounds.topLeft()),
                                   screen, dpi, radius, visibleScreen,
                                   it->pass == PaintPass::Details ? noText : allowed,
                                   openGl ? (settings.displayPixelsPerMm > 0 ? settings.displayPixelsPerMm : dpi*ratio/25.4) : 0.,ratio);
        } else {
            // 空心点符号及面中央的符号可在标位点选，但须确有笔迹伸入有效覆盖。
            const bool marks = it->pass == PaintPass::All || it->pass == PaintPass::Details;
            if (marks && item.style == Style::Hazard) {
                const auto& hazard = hazards_[item.symbolIndex];
                const auto anchor = placement.map(hazard.anchor);
                const auto offsetFromAnchor = screen - anchor;
                if (QPointF::dotProduct(offsetFromAnchor, offsetFromAnchor) <= radius * radius) {
                    const auto style = hazardStyle(hazard.rules, settings);
                    if (const auto* bitmap = hazardBitmap(style.glyph, ColorScheme::Day))
                        matched = bitmapInClip(*bitmap, anchor, dpi, ratio, visibleScreen);
                    else
                        matched = style.glyph != HazardGlyph::None &&
                                  hasVisibleSymbol(hazardSymbol(style.glyph), anchor, dpi, visibleScreen);
                }
            }
            // 重放同一绘制命令到点击小窗，得到虚线间隙、实际字形、定位质量图案和裁剪后的墨迹。
            if (marks && item.style == Style::Lookup && !item.textOnly) {
                const auto& mode = lookupMode(item, settings);
                const auto anchor = lookupAnchor(item, placement);
                const auto delta = anchor - screen;
                if (QPointF::dotProduct(delta, delta) <= radius * radius && mode.commands.contains("SY(")) {
                    // 只重放 SY，避免把标位周围不相干的边线或填色当成符号墨迹。
                    QStringList symbols;
                    for (const auto& op : lookupCommands(item,mode,settings).split(';',Qt::SkipEmptyParts))
                        if (op.startsWith("SY(")) symbols.append(op);
                    const int reach = int(std::ceil(mode.margin96 * dpi / 96.));
                    const auto box = pickBox.adjusted(-reach,-reach,reach,reach)
                                       .intersected(visibleScreen.boundingRect().toAlignedRect());
                    QImage mark(box.size(), QImage::Format_ARGB32_Premultiplied);
                    if (!mark.isNull()) {
                        mark.fill(Qt::transparent);
                        QPainter painter(&mark);
                        painter.translate(-box.topLeft());
                        painter.setClipPath(visibleScreen);
                        lookupEngine().draw(painter,symbols.join(';'),objects_[item.objectIndex],{},anchor,
                                            box,dpi,ColorScheme::Day,{});
                        painter.end();
                        matched = containsInk(mark);
                    }
                }
            }
            if (!matched) {
                ink.fill(Qt::transparent);
                QPainter painter(&ink);
                painter.translate(-pickBox.topLeft());
                painter.setClipPath(visibleScreen);
                drawItem(painter,item,placement,pickBox,settings,selected,dpi,ColorScheme::Day,visibleScreen,text,it->pass,openGl);
                painter.end();
                matched = containsInk(ink);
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
