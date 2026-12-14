// 对单个单元编译几何和测深索引，根据当前视口、配色及航海员设置绘制。
#include "day_portrayal.h"
#include "../src/senc_coordinates.h"
#include "portrayal_profile.h"
#include "coverage_portrayal.h"
#include "chart_palette.h"
#include "gl_chart_color.h"
#include "gl_line_style.h"
#include "gl_area_pattern.h"
#include "depth_symbols.h"
#include "geo_path.h"
#include "nav_parts.h"
#include <enc/day_chart.h>

#include <QPainter>
#include <QOpenGLContext>
#include <QVariant>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace enc::qt {
// 沿完整空间边连续布置 LOWACC21，即使每对相邻顶点都很近仍保留图案。
void DayPortrayal::drawLowAccuracy(QPainter& painter, const QPainterPath& shape, QRectF screen,
                                   double mm, ColorScheme scheme, ChartColor color)
{
    const double period = 3.01 * mm;
    const double centerOffset = 2.36 * mm;
    const int cycles = static_cast<int>(std::floor(shape.length() / period));
    const double tail = cycles * period;
    screen.adjust(-period, -period, period, period);
    painter.setPen(QPen(chartColor(scheme, color), 1, Qt::SolidLine, Qt::FlatCap));
    painter.setBrush(Qt::NoBrush);
    double distance = 0;
    for (int i = 1; i < shape.elementCount(); ++i) {
        const QPointF start = shape.elementAt(i - 1);
        const QPointF end = shape.elementAt(i);
        const double length = QLineF(start, end).length();
        if (length == 0)
            continue;
        const QPointF along = (end - start) / length;
        const QPointF normal(-along.y(), along.x());
        // 视口投影限定可见周期，仅以图形中心所在边的切线决定旋转角度。
        const double center = QPointF::dotProduct(screen.center() - start, along);
        const double radius = (std::abs(along.x()) * screen.width()
                             + std::abs(along.y()) * screen.height()) / 2;
        const double from = distance + std::max(0.0, center - radius);
        const double to = distance + std::min(length, center + radius);
        const int begin = std::max(0, static_cast<int>(std::ceil((from - centerOffset) / period)));
        const int stop = std::min(cycles, static_cast<int>(std::ceil((to - centerOffset) / period)));
        for (int n = begin; n < stop; ++n) {
            const QPointF corner = start + along * (n * period + 1.71 * mm - distance) - normal * (0.43 * mm);
            const QPointF width = along * (1.30 * mm);
            const QPointF height = normal * (0.79 * mm);
            const QPointF points[] = {corner, corner + width, corner + width + height,
                                      corner + height, corner};
            painter.drawPolyline(points, 5);
        }
        if (distance + length > tail)
            painter.drawLine(start + along * std::max(0.0, tail - distance), end);
        distance += length;
    }
}

DayPortrayal::DayPortrayal(const DayChart& chart, double longitude, OverlayProjection projection,
                           std::shared_ptr<gl::LightRulesCache> cache)
    : compilationScale_(chart.compilationScale),edgePriorities_(chart),objects_(chart.objects),projection_(projection)
{
    periods_.reserve(objects_.size());
    for (const auto& object:objects_) periods_.push_back(FeaturePeriod::from(object));
    if (std::any_of(chart.objects.begin(),chart.objects.end(),[](const FeatureInfo& o){return o.objectClass=="LIGHTS";}))
        lights_=std::make_unique<gl::LightMarks>(chart,std::move(cache));
    const auto unknown = std::numeric_limits<double>::quiet_NaN();
    const auto patternCenter = senc::cellOrigin(chart);
    if(patternCenter && chart.compilationScale>0)
        sencLines_=std::make_unique<SencLines>(*patternCenter,chart,longitude,projection);
    for (const auto type : {DayObject::DepthArea, DayObject::LandArea, DayObject::DepthContour,
                            DayObject::Coastline}) {
        for (const auto& feature : chart.features) {
            if (type != feature.object)
                continue;
            Style style = Style::Land;
            double depth = unknown, upper = unknown;
            bool areaLine = false;
            if (type == DayObject::DepthArea) {
                const auto area = prepareDepthArea(feature);
                style = Style::Water;
                depth = area.lower;
                upper = area.upper;
            } else if (type == DayObject::DepthContour) {
                const auto contour = prepareDepthContour(feature);
                style = contour.lowAccuracy ? Style::DashedContour : Style::Contour;
                areaLine = contour.areaLine;
                depth = contour.lower;
                upper = contour.upper;
            } else if (type == DayObject::Coastline) {
                if (feature.coastCategory == 6 || feature.coastCategory == 7
                    || feature.coastCategory == 8 || feature.coastCategory == 10)
                    style = Style::DashedCoast;
                else if (feature.positionQuality >= 2 && feature.positionQuality < 10)
                    style = Style::LowAccuracyCoast;
                else if (feature.radarConspicuous == 1)
                    style = Style::RadarCoast;
                else
                    style = Style::Coast;
            }
            const auto append = [&](QPainterPath path) {
                if (path.isEmpty())
                    return;
                path = geo::alignTo(std::move(path), longitude);
                const QRectF bounds = path.boundingRect();
                items_.push_back({std::move(path), bounds, style, depth, upper,
                                  feature.scaleMinimum, false, false, areaLine, feature.objectIndex});
                items_.back().contourQuality=feature.positionQuality;
            };
            for (const auto& area : feature.areas)
                append(geo::projectPolygon(area, projection));
            for (std::size_t i=0;i<feature.lines.size();++i) {
                const auto count=items_.size();
                append(geo::projectLine(feature.lines[i], projection));
                if(sencLines_ && items_.size()>count && i<feature.lineEdges.size() && !feature.lineEdges[i].empty())
                    items_.back().sencLine=sencLines_->add(feature.lines[i],feature.lineEdges[i]);
            }
        }
    }
    contourLevels_ = chartContourLevels(chart);

    const auto firstSounding = items_.size();
    for (const auto& group : chart.soundings) {
        const auto has = [](const std::vector<int>& values, int code) {
            return std::find(values.begin(), values.end(), code) != values.end();
        };
        const bool swept = has(group.technique, 6);
        const bool unreliable = (group.positionQuality >= 2 && group.positionQuality <= 9)
            || has(group.status, 18) || std::any_of(group.quality.begin(), group.quality.end(),
                [](int code) { return code == 3 || code == 4 || code == 5 || code == 8 || code == 9; });
        for (const auto& point : group.points) {
            if (!std::isfinite(point.depth) || !std::isfinite(point.position.lon)
                || !std::isfinite(point.position.lat))
                continue;
            const auto anchor = sencLines_ ? sencLines_->projectPoint(point.position)
                                           : geo::projectAnchor(point.position, longitude, projection);
            items_.push_back({{}, QRectF(anchor, QSizeF(0, 0)), Style::Sounding, point.depth, unknown,
                              group.scaleMinimum, swept, unreliable, false, group.objectIndex});
        }
    }
    const auto firstNavigation = items_.size();
    addNavigation(chart, longitude, projection);
    const auto firstHazard = items_.size();
    addHazards(chart, longitude, projection, patternCenter);
    const auto firstLookup = items_.size();
    addLookups(chart, longitude, projection, patternCenter);
    scaleOverrides_ = compilationScaleAreas(chart, longitude, projection);
    order_.resize(items_.size());
    std::iota(order_.begin(), order_.end(), std::size_t{0});
    if (firstSounding)
        geometryRoot_ = buildNode(0, firstSounding);
    if (firstSounding < firstNavigation)
        soundingsRoot_ = buildNode(firstSounding, firstNavigation - firstSounding);
    if (firstNavigation < firstHazard)
        navigationRoot_ = buildNode(firstNavigation, firstHazard - firstNavigation);
    if (firstHazard < firstLookup)
        hazardRoot_ = buildNode(firstHazard, firstLookup - firstHazard);
    if (firstLookup < items_.size())
        lookupRoot_ = buildNode(firstLookup, items_.size() - firstLookup);
}

std::optional<double> DayPortrayal::effectiveSafetyContour(double requested, double deepContour) const
{
    return selectSafetyContour(contourLevels_, requested, deepContour);
}

std::size_t DayPortrayal::buildNode(std::size_t first, std::size_t count)
{
    QRectF bounds = items_[order_[first]].bounds;
    int maxScale = items_[order_[first]].scaleMinimum;
    QPointF low = bounds.center(), high = low;
    for (std::size_t i = first + 1; i < first + count; ++i) {
        const auto& item = items_[order_[i]];
        if (maxScale > 0)
            maxScale = item.scaleMinimum > 0 ? std::max(maxScale, item.scaleMinimum) : 0;
        const auto& box = item.bounds;
        // QRectF::united 会丢弃零宽或零高的矩形，岸线需要保留这两种情况。
        bounds.setCoords(std::min(bounds.left(), box.left()), std::min(bounds.top(), box.top()),
                         std::max(bounds.right(), box.right()), std::max(bounds.bottom(), box.bottom()));
        const auto center = box.center();
        low = {std::min(low.x(), center.x()), std::min(low.y(), center.y())};
        high = {std::max(high.x(), center.x()), std::max(high.y(), center.y())};
    }
    const auto index = nodes_.size();
    nodes_.push_back({bounds, first, count, 0, 0, maxScale});
    if (count <= 8)
        return index;
    // 一组长平行岸线可能共用经度中心，应按中心分布切割，避免整棵树的经度区间都重合。
    const bool splitX = (high.x() - low.x()) >= (high.y() - low.y());
    const auto mid = first + count / 2;
    std::nth_element(order_.begin() + first, order_.begin() + mid, order_.begin() + first + count,
                     [this, splitX](std::size_t a, std::size_t b) {
        const auto ca = items_[a].bounds.center();
        const auto cb = items_[b].bounds.center();
        return splitX ? ca.x() < cb.x() : ca.y() < cb.y();
    });
    const auto left = buildNode(first, mid - first);
    const auto right = buildNode(mid, first + count - mid);
    nodes_[index] = {bounds, 0, 0, left, right, maxScale};
    return index;
}

void DayPortrayal::queryNode(std::size_t index, const QRectF& area, int copy, double displayScale,
                             std::vector<std::pair<std::size_t, int>>& result) const
{
    const auto overlaps = [&area](const QRectF& box) {
        return box.left() <= area.right() && box.right() >= area.left() &&
               box.top() <= area.bottom() && box.bottom() >= area.top();
    };
    const auto& node = nodes_[index];
    if ((node.largestScaleMinimum > 0 && displayScale > node.largestScaleMinimum) || !overlaps(node.bounds))
        return;
    if (node.count == 0) {
        queryNode(node.left, area, copy, displayScale, result);
        queryNode(node.right, area, copy, displayScale, result);
        return;
    }
    for (std::size_t i = node.first; i < node.first + node.count; ++i) {
        const auto item = order_[i];
        const auto& entry = items_[item];
        if ((entry.scaleMinimum <= 0 || displayScale <= entry.scaleMinimum) && overlaps(entry.bounds))
            result.emplace_back(item, copy);
    }
}

std::size_t DayPortrayal::estimatedBytes() const
{
    auto bytes = sizeof(*this) + items_.capacity() * sizeof(Item) +
                 nodes_.capacity() * sizeof(Node) + order_.capacity() * sizeof(std::size_t)
                 + periods_.capacity()*sizeof(FeaturePeriod) + contourLevels_.capacity() * sizeof(double) + objects_.capacity() * sizeof(FeatureInfo)
                 + navSymbols_.capacity() * sizeof(NavSymbol) + hazards_.capacity() * sizeof(CompiledHazard);
    for (const auto& hazard : hazards_) {
        bytes += hazard.edges.capacity() * sizeof(CompiledHazard::Edge);
        for (const auto& edge : hazard.edges) {
            bytes += std::size_t(edge.path.capacity()) * sizeof(QPainterPath::Element) + 128;
            if (!edge.glDashPath.isEmpty())
                bytes += std::size_t(edge.glDashPath.capacity()) * sizeof(QPainterPath::Element) + 128;
            if (edge.afterCoast && !edge.afterCoast->isEmpty())
                bytes += std::size_t(edge.afterCoast->capacity()) * sizeof(QPainterPath::Element) + 128;
        }
    }
    for (const auto& item : items_) {
        // 计入 Qt 隐式共享路径的分配容量以及私有对象的包围盒和管理开销估算。
        if (item.style != Style::Sounding && item.style != Style::Navigation)
            bytes += std::size_t(item.path.capacity()) * sizeof(QPainterPath::Element) + 128;
    }
    for (const auto& object : objects_) {
        bytes += object.objectClass.capacity() + object.name.capacity();
        bytes += object.attributes.capacity() * sizeof(object.attributes.front());
        for (const auto& field : object.attributes)
            bytes += field.first.capacity() + field.second.capacity();
    }
    for (const auto& symbol : navSymbols_)
        bytes += navSymbolBytes(symbol);
    bytes += lookups_.capacity() * sizeof(CompiledLookup);
    bytes += boundaryItems_.capacity()*sizeof(std::size_t);
    if(sencLines_) bytes+=sencLines_->bytes();
    bytes += scaleOverrides_.capacity() * sizeof(decltype(scaleOverrides_)::value_type);
    for (const auto& area : scaleOverrides_) bytes += area.second.capacity() * sizeof(QPainterPath::Element);
    for (const auto& item : lookups_) {
        bytes += item.sencEdges.capacity() * sizeof(int);
        bytes+=item.sharedEdges.capacity()*sizeof(CompiledLookup::SharedEdge);
        for (const auto& edge:item.sharedEdges) bytes+=(edge.path.capacity()+edge.dash.capacity())*sizeof(QPainterPath::Element);
        bytes += (item.edges.capacity() + item.dashEdges.capacity()) * sizeof(QPainterPath::Element);
        for (const auto* mode : {&item.normal, &item.alternate})
            bytes += (mode->commands.capacity() + mode->text.capacity()+mode->interleaved.capacity()) * sizeof(QChar);
    }
    if (lights_) bytes+=lights_->estimatedCpuBytes()+lights_->cachedBytes();
    return bytes+edgePriorities_.bytes();
}

// s57chart::DoRenderOnGL 分别遍历所有优先级的面积、面边界、线、点；拼接地图最后绘文字。
DayPortrayal::PaintOrder DayPortrayal::paintOrder(const std::vector<Candidate>& candidates,
    const std::vector<Candidate>& labels, const DepthDisplaySettings& settings,
    std::optional<double> selected, bool gl, bool host) const
{
    PaintOrder order{{},std::numeric_limits<std::size_t>::max()};
    order.steps.reserve(candidates.size());
    // 覆盖图层的宿主回调约定在优先级 3 之后，无回调时整个单元共享一组通路。
    const auto split = host ? std::find_if(candidates.begin(),candidates.end(),[&](const Candidate& id) {
        return priorityOf(items_[id.first],settings,selected) > 3;
    }) : candidates.end();
    const auto append = [&](auto first, auto last) {
        std::array<std::vector<Candidate>,3> detail;
        std::vector<Candidate> software;
        for (auto it = first; it != last; ++it) {
            const auto& item = items_[it->first];
            if (item.textOnly) { if (!gl) software.push_back(*it);continue; }
            bool fill = item.style <= Style::Land;
            bool hasDetails = !fill;
            int primitive = item.style == Style::Navigation || item.style == Style::Sounding ? 1 : 2;
            if (item.style == Style::Lookup) {
                const auto& mode = lookupMode(item,settings);
                fill = mode.hasAreaFill;
                hasDetails = mode.hasDetails;
                primitive = lookups_[item.symbolIndex].primitive;
            } else if (item.style == Style::Hazard) {
                const auto geometry = hazards_[item.symbolIndex].rules.geometry;
                primitive = geometry == HazardGeometry::Area ? 3 : geometry == HazardGeometry::Line ? 2 : 1;
                fill = primitive == 3;
            }
            if (fill) order.steps.push_back({*it,PaintPass::AreaFill});
            if (hasDetails) {
                if (gl) detail[primitive == 3 ? 0 : primitive == 1 ? 2 : 1].push_back(*it);
                else software.push_back(*it);
            }
        }
        // DC 的物标按指令顺序执行。面查找行的文字可以被本行后续边线盖住。
        std::set<Candidate> shapes,labels;
        for (const auto& id:software) {
            const auto& item=items_[id.first];
            if (item.style==Style::Lookup && !lookupMode(item,settings).interleaved.isEmpty())
                (item.textOnly ? labels : shapes).insert(id);
        }
        for (const auto& id:software) {
            const auto& item=items_[id.first];
            if (item.textOnly && id.first && shapes.count({id.first-1,id.second})) continue;
            const bool combine=shapes.count(id) && labels.count({id.first+1,id.second});
            order.steps.push_back({id,combine ? PaintPass::Ordered : PaintPass::DetailsAndText});
        }
        for (const auto& group : detail)
            for (const auto& id : group) order.steps.push_back({id,PaintPass::Details});
    };
    append(candidates.begin(),split);
    if (host) {
        order.hostAt = order.steps.size();
        append(split,candidates.end());
    }
    // 拼接图的文字位于完成的图面之上；逆序点选也使用该顺序。
    if (gl) for (const auto& id : labels) order.steps.push_back({id,PaintPass::Labels});
    return order;
}

std::size_t DayPortrayal::paint(QPainter& painter, const QPainterPath& coverage,
                                const QRectF& viewport, const DepthDisplaySettings& requested,
                                double displayScale, ColorScheme scheme,
                                const std::function<void(QPainter&)>& priorityThree, bool basePainted, ChartPass pass) const
{
    const QRectF target = viewport.intersected(coverage.boundingRect());
    if (target.isEmpty())
        return 0;
    painter.save();
    const QTransform projection = painter.worldTransform();
    auto settings=requested;
    if (settings.displayWidthMm<=0) {
        const double ratio=painter.device()->devicePixelRatioF();
        const double density=physicalPixelsPerMm(painter,settings.displayPixelsPerMm);
        settings.displayWidthMm=projection.mapRect(viewport).width()*ratio/density;
    }
    painter.resetTransform();
    painter.setClipRect(projection.mapRect(viewport), Qt::IntersectClip);
    // 在屏幕坐标中保留宿主裁剪；高倍海图的整个视口在世界坐标中可能不到一度。
    const auto hostClip = soundingsRoot_ && settings.showSoundings ? painter.clipPath() : QPainterPath{};
    painter.setWorldTransform(projection);
    painter.setClipPath(coverage, Qt::IntersectClip);
    // 宿主已绘无数据底色与纹理，只让真实面覆盖它；独立图层仍有自己的底色。
    if (!basePainted && pass != ChartPass::Text) painter.fillPath(coverage, chartColor(scheme, ChartColor::NODTA));
    const double dpi = painter.device()->logicalDpiX();
    const QRectF screen = projection.mapRect(target);
    QPainterPath viewBox;
    viewBox.addRect(viewport);
    const auto visibleScreen = projection.map(coverage.intersected(viewBox));
    auto* const timing = profile::frame;
    const auto prepareStart = timing ? profile::Clock::now() : profile::Time{};
    const bool gl = painter.paintEngine()->type() == QPaintEngine::OpenGL2;
    if (gl && lights_) {
        if (auto* context=QOpenGLContext::currentContext()) {
            auto id=context->property("encLightContextId").toULongLong();
            if (!id) {
                static std::atomic<qulonglong> next{0};
                id=++next;
                context->setProperty("encLightContextId",id);
            }
            lights_->bindGlContext(id);
        }
    }
    prepareLightRules(viewport,projection,painter.device()->devicePixelRatioF(),dpi,displayScale,settings,gl && pass!=ChartPass::Text);
    const auto candidates = visibleItems(target, projection, settings, displayScale, dpi, painter.device()->devicePixelRatioF(),
                                         painter.paintEngine()->type() == QPaintEngine::OpenGL2,pass);
    const auto ordered = pass != ChartPass::Graphics && (gl || settings.declutterText || pass == ChartPass::Text)
        ? orderedLabels(candidates,settings) : std::vector<Candidate>{};
    const auto labels = placeLabels(ordered,projection,settings,dpi,painter.device()->devicePixelRatioF());
    const auto selected = effectiveSafetyContour(settings.safetyContour,settings.deepContour);
    const auto drawStart = timing ? profile::Clock::now() : profile::Time{};
    if (timing) timing->prepareMs += profile::milliseconds(prepareStart, drawStart);
    painter.resetTransform();
    const auto soundingPlacement = soundingTransform(projection,viewport,painter.device()->devicePixelRatioF());
    bool soundingClip = false;
    // 连续测点共用同一宿主裁剪；切回其它要素时恢复图幅掩膜。
    const auto useSoundingClip = [&](bool enabled) {
        if (enabled == soundingClip) return;
        if (enabled) {
            painter.save();
            painter.setClipPath(hostClip, Qt::ReplaceClip);
        } else painter.restore();
        soundingClip = enabled;
    };
    const auto draw = [&](const Candidate& candidate, PaintPass pass) {
        const auto& item = items_[candidate.first];
        QTransform transform = item.style == Style::Sounding ? soundingPlacement : projection;
        transform.translate(candidate.second * geo::period,0);
        if (item.style == Style::Sounding) {
            const auto anchor = item.bounds.topLeft() + QPointF(candidate.second * geo::period,0);
            if (!coverage.contains(anchor)) return;
        }
        useSoundingClip(item.style == Style::Sounding);
        const auto it = labels.find(pass==PaintPass::Ordered ? Candidate{candidate.first+1,candidate.second} : candidate);
        drawItem(painter,item,transform,screen,settings,selected,dpi,scheme,visibleScreen,
                 it == labels.end() ? nullptr : &it->second,pass,false,
                 settings.visibility.zoomModifier>0 ? itemScale(item,settings,displayScale,selected) : 1.);
    };
    // 文字通路只遍历参加过避让的对象，图面通路不生成或提交标签纹理。
    PaintOrder order{{},std::numeric_limits<std::size_t>::max()};
    if (pass == ChartPass::Text) {
        order.steps.reserve(ordered.size());
        for (const auto& label : ordered) order.steps.push_back({label,PaintPass::Labels});
    } else {
        order = paintOrder(candidates,ordered,settings,selected,gl || pass == ChartPass::Graphics,bool(priorityThree));
    }
    const auto paintCandidates = [&](const auto& paint) {
        for (std::size_t i = 0; i < order.steps.size(); ++i) {
            if (i == order.hostAt) {
                useSoundingClip(false);
                priorityThree(painter);
            }
            const auto& step = order.steps[i];
            paint(step.id,step.pass);
        }
        useSoundingClip(false);
        if (order.hostAt == order.steps.size()) priorityThree(painter);
    };
    if (timing) {
        // 计数仍以源候选为单位，两次提交的时长合计到同一图元。
        for (const auto& candidate : candidates) {
            const auto& item = items_[candidate.first];
            if (pass == ChartPass::Text && !item.textOnly) continue; // 符号已在图面通路计数。
            ++timing->styles[static_cast<unsigned>(item.style)].count;
            if (item.objectIndex >= 0 && static_cast<std::size_t>(item.objectIndex) < objects_.size())
                ++timing->objects[objects_[item.objectIndex].objectClass].count;
        }
        paintCandidates([&](const Candidate& candidate, PaintPass pass) {
            const auto& item = items_[candidate.first];
            const auto itemStart = profile::Clock::now();
            draw(candidate,pass);
            const double duration = profile::milliseconds(itemStart);
            static_assert(static_cast<int>(Style::Lookup) + 1 == std::tuple_size<decltype(timing->styles)>::value);
            timing->styles[static_cast<unsigned>(item.style)].ms += duration;
            if (item.objectIndex >= 0 && static_cast<std::size_t>(item.objectIndex) < objects_.size())
                timing->objects[objects_[item.objectIndex].objectClass].ms += duration;
        });
        timing->drawMs += profile::milliseconds(drawStart);
    } else {
        paintCandidates(draw);
    }
    painter.restore();
    return pass == ChartPass::Text ? ordered.size() : candidates.size();
}

// 两种后端共用同位灯的扇区布局，只有 GL 需要复用同一查找行和色引用的首次灯芒角度。
const NavSymbol& DayPortrayal::displayNavSymbol(const Item& item,const DepthDisplaySettings& settings,bool gl,
                                               NavSymbol& rotated,const QTransform& transform,double dpi,double ratio) const
{
    const auto& source=navSymbols_[item.symbolIndex];
    if (!lights_) return source;
    const auto* light=lights_->ruleForObject(item.objectIndex);
    if (!light) return source;
    if (!light->graphic.symbol) {
        const double density=settings.displayPixelsPerMm>0 ? settings.displayPixelsPerMm : dpi*ratio/25.4;
        const double worldPixels=std::hypot(transform.m11(),transform.m12())*360.*ratio;
        rotated.priority=source.priority;
        nav::addLight(rotated,light->graphic,density,settings.displayWidthMm,worldPixels,item.scaleMinimum,dpi*ratio/96.);
        return rotated;
    }
    if (!gl || (!light->graphic.flare && light->graphic.name!="LIGHTS82")) return source;
    const auto table=settings.simplifiedPoints ? LookupTable::Simplified : LookupTable::Paper;
    const auto* rule=lookupEngine().find(objects_[item.objectIndex],table);
    if (!rule) return source;
    const auto bearing=lights_->glBearing(rule->rcid,light->graphic,false);
    if (bearing==light->graphic.bearing) return source;
    rotated=source;
    QTransform turn;
    turn.rotate(bearing-light->graphic.bearing);
    rotated.bounds={};
    for (auto& part:rotated.parts) {
        if (!part.textGroup) part.shape=turn.map(part.shape);
        rotated.bounds=rotated.bounds.united(part.shape.boundingRect());
    }
    if (light->graphic.flare) rotated.flareBearing=bearing;
    else rotated.vectorLightRotation=bearing;
    return rotated;
}

void DayPortrayal::drawItem(QPainter& painter, const Item& item, const QTransform& transform,
                            const QRectF& screen, const DepthDisplaySettings& settings,
                            std::optional<double> selected, double dpi, ColorScheme scheme, const QPainterPath& visibleScreen,
                            const TextSelection* text, PaintPass pass, bool glHit,double symbolScale) const
{
    const double mm = dpi / 25.4;
    const bool isArea = item.style <= Style::Land;
    painter.setRenderHint(QPainter::Antialiasing, !isArea);
    if (item.style == Style::Lookup) {
        if (item.textOnly && text) {
            const QSet<int> groups(settings.textGroups.begin(),settings.textGroups.end());
            lookupEngine().drawText(painter,text->commands,objects_[item.objectIndex],transform.map(item.bounds.topLeft()),
                                screen,dpi,scheme,groups,settings.text);
            return;
        }
        drawLookup(painter, item, transform, screen, visibleScreen, settings, dpi, scheme, pass,symbolScale,text ? &text->commands : nullptr);
        return;
    }
    if (item.style == Style::Navigation) {
        static const std::set<int> noText;
        const auto& allowed = text ? text->groups : settings.navigationTextGroups(objects_[item.objectIndex].objectClass);
        NavSymbol rotated;
        const auto& symbol=displayNavSymbol(item,settings,glHit || painter.paintEngine()->type()==QPaintEngine::OpenGL2,
                                            rotated,transform,dpi,painter.device()->devicePixelRatioF());
        drawNavSymbol(painter, symbol, transform.map(item.bounds.topLeft()), dpi, scheme,
                      pass == PaintPass::Details ? &noText : &allowed, settings.displayPixelsPerMm, pass == PaintPass::Labels,symbolScale);
        return;
    }
    if (item.style == Style::Hazard) {
        if (pass == PaintPass::Labels) {
            const auto& hazard = hazards_[item.symbolIndex];
            HazardStyle mark;
            mark.showWreckLabel = true;
            drawHazardMark(painter,hazard.rules,mark,transform.map(hazard.anchor),dpi,settings,scheme,
                           text ? &text->groups : &settings.textGroups);
        } else if (pass == PaintPass::Details || (text && !text->groups.count(21))) {
            auto withoutLabel = settings;
            withoutLabel.textGroups.clear();
            drawHazard(painter,item,transform,screen,withoutLabel,dpi,scheme,pass,glHit,symbolScale);
        } else drawHazard(painter,item,transform,screen,settings,dpi,scheme,pass,glHit,symbolScale);
        return;
    }
    if (item.style == Style::Sounding) {
        drawSounding(painter, transform.map(item.bounds.topLeft()), item.depth,
                     settings.safetyDepth, item.swept, item.unreliable, dpi,
                     physicalPixelsPerMm(painter,settings.displayPixelsPerMm), scheme, settings.depthUnit);
        return;
    }
    const auto owners=item.sencLine>=0 ? edgeOwners(settings) : nullptr;
    const bool glSenc=item.sencLine>=0 && (painter.paintEngine()->type()==QPaintEngine::OpenGL2 || (owners && !owners->owners.empty()));
    const auto placement=glSenc?sencLines_->placement(transform):std::nullopt;
    const auto path = transform.map(glSenc ?
        sencLines_->path(item.sencLine,physicalPixelsPerMm(painter,settings.displayPixelsPerMm),settings.symbolizedBoundaries,
                         owners.get(),priorityOf(item,settings,selected)) : item.path);
    const auto color = [&](ChartColor token) { return glChartColor(painter, chartColor(scheme, token)); };
    const bool openGl = painter.paintEngine()->type() == QPaintEngine::OpenGL2;
    const auto stroke = [&](ChartColor token, int width, Qt::PenStyle penStyle = Qt::SolidLine,
                            Qt::PenCapStyle cap = Qt::SquareCap) {
        if (openGl)
            strokeGlCartographicLine(painter, path, color(token), width, penStyle, settings.displayPixelsPerMm, nullptr,
                                     placement ? &*placement : nullptr);
        else
            painter.strokePath(path, QPen(color(token), width, penStyle, cap));
    };
    switch (item.style) {
        case Style::Water:
            painter.fillPath(path,color(depthAreaStyle(item.depth,item.upper,settings).color));
            break;
        case Style::Land:
            painter.fillPath(path,color(ChartColor::LANDA));
            break;
        case Style::LowAccuracyCoast:
            drawLowAccuracy(painter, path, screen, mm, scheme, ChartColor::CSTLN);
            break;
        case Style::RadarCoast:
            stroke(ChartColor::CHMGF, 3);
            stroke(ChartColor::CSTLN, 1);
            break;
        case Style::DashedCoast:
            stroke(ChartColor::CSTLN, 1, Qt::DashLine, Qt::FlatCap);
            break;
        case Style::Coast:
            stroke(ChartColor::CSTLN, 1);
            break;
        case Style::Contour:
        case Style::DashedContour: {
            const auto line = item.contourStyle(settings.safetyContour, selected);
            stroke(line.color(), line.width(), line.lowAccuracy ? Qt::DashLine : Qt::SolidLine, Qt::FlatCap);
            break;
        }
        case Style::Sounding:
        case Style::Navigation:
        case Style::Hazard:
        case Style::Lookup:
            break;
    }
}

} // namespace enc::qt
