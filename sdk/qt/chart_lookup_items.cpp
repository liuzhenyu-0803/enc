#include <enc/area_procedure.h>
#include "../src/senc_edge_order.h"
// 将海图要素按显示模式编译为查找记录，静态指令可跨帧复用。
#include "day_portrayal.h"
#include "geo_path.h"
#include "gl_area_pattern.h"
#include "gl_line_style.h"
#include "seabed_rules.h"
#include "traffic_rules.h"
#include "lookup_conditions.h"
#include "../src/s52_source.h"
#include <enc/day_chart.h>
#include <QPaintEngine>
#include <QPainter>
#include <algorithm>
#include <cmath>

namespace enc::qt {
namespace {
// S57Obj 在墨卡托平面上取完整对象外包框的中心，供 RenderT_All 放置 TX/TE。
QPointF textAnchor(const QRectF& bounds, OverlayProjection projection)
{
    if (projection == OverlayProjection::WebMercator || bounds.height() == 0) return bounds.center();
    // 地理视图也使用同一个地理标位。墨卡托纬度中点满足 sin(mid)=sin((a+b)/2)/cos((a-b)/2)。
    constexpr double rad = 0.01745329251994329577;
    const double sinMid = std::sin(bounds.center().y() * rad) / std::cos(bounds.height() * rad / 2.);
    return {bounds.center().x(), std::asin(std::clamp(sinMid,-1.,1.)) / rad};
}

// 优先执行对象自身的条件过程，再应用空间质量和岸工边线条件。
QString resolve(const LookupRule& rule, const FeatureInfo& feature, int primitive, int quality,
                const DepthDisplaySettings& settings, int& priority, bool floating = false)
{
    if (!rule.instruction.contains("CS("))
        return rule.instruction;
    return expandLookupInstructions(rule.instruction, [&](const QString& procedure) -> QString {
        if (auto result = seabedProcedure(procedure, feature, settings))
            return *result;
        if (auto result = trafficProcedure(procedure, feature, settings, priority))
            return *result;
        if (auto result = lookupCondition(procedure, feature, floating, primitive))
            return *result;
        if (procedure=="SLCONS03" || procedure=="QUAPOS01") {
            const auto cmd=chartAreaProcedure(procedure.toStdString(),feature,settings,priority,primitive,quality);
            return QString::fromStdString(*cmd);
        }
        return {};
    });
}
}

void DayPortrayal::addLookups(const DayChart& chart, double longitude, OverlayProjection projection,
                              const std::optional<GeoPoint>& patternCenter)
{
    const auto& engine = lookupEngine();
    if (!engine.ready()) return;
    std::set<int> shared;
    for (const auto& use:chart.sencEdgeUses) shared.insert(use.edge);
    QHash<int,QString> lightText;
    for (const auto& item : items_) {
        if (item.style != Style::Navigation) continue;
        const auto& cmd = navSymbols_[item.symbolIndex].lightDescriptionCommand;
        if (!cmd.isEmpty()) lightText.insert(item.objectIndex, cmd);
    }
    const auto append = [&](const ChartGeometry& src, bool floating, int namedHazard=-1) {
        if (src.objectIndex < 0 || std::size_t(src.objectIndex) >= objects_.size()) return;
        const auto& object = objects_[src.objectIndex];
        CompiledLookup data;
        data.primitive = src.primitive;
        data.quality = src.positionQuality;
        data.separateBoundary = src.separateBoundary;
        // 原版 GetDoublePointPixSingle 以图幅原点的单精度米坐标定位点符号和注记。
        data.anchor = src.primitive == 1 && sencLines_ ? sencLines_->projectPoint(src.anchor)
                                                       : geo::projectAnchor(src.anchor, longitude, projection);
        if (namedHazard>=0) {
            data.nameHazardIndex=namedHazard;
            data.anchor=hazards_[namedHazard].anchor;
        }
        const auto compile = [&](bool alternate) {
            LookupMode mode;
            auto table = LookupTable::Lines;
            if (src.primitive == 1) table = alternate ? LookupTable::Paper : LookupTable::Simplified;
            if (src.primitive == 3) table = alternate ? LookupTable::Symbolized : LookupTable::Plain;
            mode.rule = engine.find(object, table);
            if (!mode.rule) return mode;
            mode.category = mode.rule->category;
            mode.priority = mode.rule->priority;
            DepthDisplaySettings settings;
            settings.symbolizedBoundaries = alternate && src.primitive == 3;
            settings.simplifiedPoints = !alternate || src.primitive != 1;
            mode.commands = object.objectClass == "LIGHTS" ? lightText.value(src.objectIndex) :
                resolve(*mode.rule, object, src.primitive, data.quality, settings, mode.priority, floating);
            if (namedHazard>=0)
                mode.commands=mode.rule->instruction.contains("CS(OBSTRN04)") ?
                    QString::fromStdString(s52::obstructionName()) : QString{};
            if (src.primitive == 3 && object.objectClass == "LNDARE")
                mode.commands.remove("AC(LANDA)"); // 陆地底色已由原生面指令绘制。
            mode.depthDependent = object.objectClass == "DRGARE" && mode.rule->instruction.contains("CS(DEPARE");
            QStringList shapes, labels;
            for (const auto& command : mode.commands.split(';', Qt::SkipEmptyParts)) {
                const auto op = command.trimmed();
                if (op.startsWith("TX(") || op.startsWith("TE(")) labels.append(op);
                else {
                    if (!labels.empty() && !op.startsWith("AC(") && !op.startsWith("AP(")) mode.interleaved=mode.commands;
                    shapes.append(op);
                    if (op.startsWith("AC(") || op.startsWith("AP(")) mode.hasAreaFill = true;
                    else mode.hasDetails = true;
                }
            }
            mode.commands = shapes.join(';');
            mode.text = labels.join(';');
            mode.margin96 = engine.margin96(mode.commands, object);
            mode.textMargin96 = engine.margin96(mode.text, object);
            lookupReach96_ = std::max({lookupReach96_, mode.margin96, mode.textMargin96});
            return mode;
        };
        data.normal = compile(false);
        data.alternate = src.primitive == 2 ? data.normal : compile(true);
        const bool sharedBoundary=std::any_of(src.visibleEdgeIds.begin(),src.visibleEdgeIds.end(),[&](int edge) {
            return shared.count(edge)>0;
        });
        if (!src.visibleEdges.empty() && (data.normal.commands.contains("LC(") || data.alternate.commands.contains("LC(") ||
            (sharedBoundary && (data.normal.commands.contains("LS(") || data.alternate.commands.contains("LS(")))))
            data.separateBoundary=true;
        const bool shapes=!data.normal.commands.isEmpty() || !data.alternate.commands.isEmpty();
        const bool labels=!data.normal.text.isEmpty() || !data.alternate.text.isEmpty();
        if (!shapes && !labels) return;
        Item item;
        item.style = Style::Lookup;
        item.objectIndex = src.objectIndex;
        item.scaleMinimum = src.scaleMinimum;
        item.symbolIndex = int(lookups_.size());
        const auto x = data.anchor.x();
        for (const auto& polygon : src.areas)
            item.path.addPath(geo::alignTo(geo::projectPolygon(polygon, projection), x));
        for (const auto& line : src.lines)
            item.path.addPath(geo::alignTo(geo::projectLine(line, projection), x));
        const auto hasDash = [](const QString& text) { return text.contains("LS(DASH,") || text.contains("LS(DOTT,"); };
        data.hasDashEdges = src.visibleEdgeReversed.size() == src.visibleEdges.size() && !src.visibleEdges.empty() &&
            (hasDash(data.normal.commands) || hasDash(data.alternate.commands));
        const bool hasSimple=sencLines_ && src.visibleEdges.size()==src.visibleEdgeReversed.size() &&
            (data.normal.commands.contains("LS(") || data.alternate.commands.contains("LS("));
        for (std::size_t i = 0; (data.separateBoundary || data.hasDashEdges || hasSimple) && i < src.visibleEdges.size(); ++i) {
            if(hasSimple && src.visibleEdges[i].size()>=2)
                data.sencEdges.push_back(sencLines_->addEdge(
                    src.visibleEdges[i],src.visibleEdgeReversed[i],i<src.visibleEdgeIds.size()?src.visibleEdgeIds[i]:0));
            const int edge=i<src.visibleEdgeIds.size()?src.visibleEdgeIds[i]:0;
            const bool reversed=i<src.visibleEdgeReversed.size() && src.visibleEdgeReversed[i];
            if (sharedBoundary) {
                auto path=geo::alignTo(geo::projectLine(src.visibleEdges[i],projection),x);
                QPainterPath dash;
                if (data.hasDashEdges) geo::appendDashEdge(dash,src.visibleEdges[i],reversed,projection,x);
                data.sharedEdges.push_back({std::move(path),std::move(dash),edge,reversed});
            } else {
                if (data.separateBoundary) data.edges.addPath(geo::alignTo(geo::projectLine(src.visibleEdges[i],projection),x));
                if (data.hasDashEdges) geo::appendDashEdge(data.dashEdges,src.visibleEdges[i],reversed,projection,x);
            }
        }
        item.bounds = item.path.isEmpty() ? QRectF(data.anchor, QSizeF(0,0)) : item.path.boundingRect();
        // OpenCPN RenderSY 与 RenderT_All 共用 S57Obj 的完整几何中心。
        // 即使本帧只能看到该面的边角，符号也始终位于相同地理位置。
        if (!item.path.isEmpty()) data.anchor = textAnchor(item.bounds,projection);
        if (patternCenter && src.primitive == 3 &&
            (data.normal.commands.contains("AP(") || data.alternate.commands.contains("AP(")))
            data.patternAnchor = lookup::patternAnchor(*patternCenter, item.bounds, longitude, projection);
        const bool fairway = src.primitive == 3 && object.objectClass == "FAIRWY" &&
            (hasDash(data.normal.commands) || hasDash(data.alternate.commands));
        const bool buoyage = object.objectClass == "M_NSYS" &&
            (data.normal.commands.contains("LC(MARSYS51)") || data.alternate.commands.contains("LC(MARSYS51)"));
        if (shapes && (fairway || buoyage))
            boundaryItems_.push_back(items_.size());
        lookups_.push_back(std::move(data));
        if (shapes) items_.push_back(item);
        if (labels) {
            item.bounds = QRectF(textAnchor(item.bounds,projection),QSizeF(0,0));
            item.path = {};
            item.textOnly = true;
            items_.push_back(std::move(item));
        }
    };
    // 名称只属于真正执行 OBSTRN04 的查找行，文本组 26 与正常文字共用避让和点选。
    const auto existing=items_.size();
    for (std::size_t i=0;i<existing;++i) {
        const auto& item=items_[i];
        if (item.style!=Style::Hazard || objects_[item.objectIndex].attribute("OBJNAM").empty()) continue;
        const auto& rules=hazards_[item.symbolIndex].rules;
        if (rules.kind==HazardKind::Wreck) continue;
        ChartGeometry src;
        src.objectIndex=item.objectIndex;
        src.scaleMinimum=item.scaleMinimum;
        src.primitive=rules.geometry==HazardGeometry::Point ? 1 : rules.geometry==HazardGeometry::Area ? 3 : 2;
        append(src,false,item.symbolIndex);
    }
    for (const auto& src : chart.lookupFeatures)
        append(src, false);
    // 两种点表均使用原始查找条件，同位浮标决定传统顶标的偏移和形状。
    std::set<std::pair<double,double>> floatingPositions;
    for (const auto& nav : chart.navPoints) {
        if (nav.objectIndex >= 0 && std::size_t(nav.objectIndex) < objects_.size() &&
            objects_[nav.objectIndex].objectClass.rfind("BOY",0) == 0)
            floatingPositions.emplace(nav.position.lon,nav.position.lat);
    }
    for (const auto& src : chart.lookupFeatures) {
        if (src.primitive != 1 || src.objectIndex < 0 || std::size_t(src.objectIndex) >= objects_.size()) continue;
        const auto& kind = objects_[src.objectIndex].objectClass;
        if (kind == "LITFLT" || kind == "LITVES") floatingPositions.emplace(src.anchor.lon,src.anchor.lat);
    }
    for (const auto& nav : chart.navPoints) {
        if (nav.objectIndex < 0 || std::size_t(nav.objectIndex) >= objects_.size()) continue;
        const auto& kind = objects_[nav.objectIndex].objectClass;
        if (kind == "LIGHTS" && !lightText.contains(nav.objectIndex)) continue;
        ChartGeometry src;
        src.primitive = 1;
        src.objectIndex = nav.objectIndex;
        src.scaleMinimum = nav.scaleMinimum;
        src.anchor = nav.position;
        append(src, floatingPositions.count({src.anchor.lon,src.anchor.lat}) != 0);
    }
}

const DayPortrayal::LookupMode& DayPortrayal::lookupMode(const Item& item, const DepthDisplaySettings& settings) const
{
    const auto& data = lookups_[item.symbolIndex];
    const bool alternate = data.primitive == 1 ? !settings.simplifiedPoints : settings.symbolizedBoundaries;
    return alternate ? data.alternate : data.normal;
}

// 组 23 中的灯质只有在原 LIGHTS06 产生可见 TX 时进入文字布局。
const QString& DayPortrayal::currentText(const Item& item,const LookupMode& mode) const
{
    if (!lights_ || objects_[item.objectIndex].objectClass!="LIGHTS") return mode.text;
    static const QString none;
    static const QString nextRow=QStringLiteral("TX(LITDSN01,3,2,3,'15110',2,1,CHBLK,23)");
    const auto* light=lights_->ruleForObject(item.objectIndex);
    if (!light || light->row<0 || light->text.empty()) return none;
    return light->row ? nextRow : mode.text;
}

QString DayPortrayal::lookupCommands(const Item& item, const LookupMode& mode, const DepthDisplaySettings& settings) const
{
    if (!mode.depthDependent) return mode.commands;
    const auto& data = lookups_[item.symbolIndex];
    int priority = mode.priority;
    return resolve(*mode.rule, objects_[item.objectIndex], data.primitive, data.quality, settings, priority);
}

QPointF DayPortrayal::lookupAnchor(const Item& item, const QTransform& transform) const
{
    return transform.map(lookups_[item.symbolIndex].anchor);
}

std::vector<DayPortrayal::Candidate> DayPortrayal::orderedLabels(const std::vector<Candidate>& candidates,
                                                                const DepthDisplaySettings& settings) const
{
    if (settings.textGroups.empty()) return {};
    struct LabelCandidate { Candidate id; int priority,primitive; std::int64_t record; };
    std::vector<LabelCandidate> ordered;
    for (const auto& id : candidates) {
        const auto& item = items_[id.first];
        int priority = 0, primitive = 1;
        if (item.textOnly) {
            priority = lookupMode(item,settings).rule->priority;
            primitive = lookups_[item.symbolIndex].primitive;
        } else if (item.style == Style::Hazard) {
            const auto& hazard = hazards_[item.symbolIndex];
            const auto style = hazardStyle(hazard.rules,settings);
            if (!style.showWreckLabel || !(settings.textGroups.count(-1) || settings.textGroups.count(21))) continue;
            primitive = hazard.rules.geometry == HazardGeometry::Area ? 3 : hazard.rules.geometry == HazardGeometry::Line ? 2 : 1;
            const auto* rule = lookupEngine().find(objects_[item.objectIndex],
                primitive == 3 ? (settings.symbolizedBoundaries ? LookupTable::Symbolized : LookupTable::Plain) :
                primitive == 2 ? LookupTable::Lines : (settings.simplifiedPoints ? LookupTable::Simplified : LookupTable::Paper));
            priority = rule ? rule->priority : style.priority;
        } else if (item.style == Style::Navigation) {
            const auto& parts = navSymbols_[item.symbolIndex].parts;
            if (std::none_of(parts.begin(),parts.end(),[](const auto& part){ return part.textGroup != 0; })) continue;
            priority = navSymbols_[item.symbolIndex].priority;
        } else continue;
        ordered.push_back({id,priority,primitive,objects_[item.objectIndex].drawOrder()});
    }
    // s57chart 的每个优先级先遍历面、再线、最后点；同一查找表按源要素顺序。
    std::stable_sort(ordered.begin(),ordered.end(),[](const auto& a, const auto& b) {
        if (a.priority != b.priority) return a.priority < b.priority;
        if (a.primitive != b.primitive) return a.primitive > b.primitive;
        return a.record < b.record;
    });
    std::vector<Candidate> result;
    result.reserve(ordered.size());
    for (const auto& row : ordered) result.push_back(row.id);
    return result;
}

DayPortrayal::TextLayout DayPortrayal::placeLabels(const std::vector<Candidate>& ordered,
    const QTransform& projection, const DepthDisplaySettings& settings, double dpi, double ratio) const
{
    TextLayout result;
    if (!settings.declutterText) return result;
    std::vector<QRectF> placed;
    const QSet<int> groups(settings.textGroups.begin(),settings.textGroups.end());
    for (const auto& id : ordered) {
        const auto& item = items_[id.first];
        auto& selection = result[id];
        const QPointF shift(id.second * geo::period,0);
        const auto first = placed.size();
        const auto accept = [&](const QRectF& rect) {
            if (rect.isEmpty() || std::any_of(placed.begin(),placed.end(),
                    [&](const QRectF& previous) { return previous.intersects(rect); })) return false;
            // 一个对象的多条文字指令共用上游 FText::rText 的外包矩形。
            if (placed.size() == first) placed.push_back(rect);
            else placed.back() = placed.back().united(rect);
            return true;
        };
        if (item.textOnly) {
            const auto anchor = projection.map(item.bounds.topLeft()+shift);
            QStringList visible;
            for (const auto& op : currentText(item,lookupMode(item,settings)).split(';',Qt::SkipEmptyParts)) {
                const auto rect = lookupEngine().textBounds(op,objects_[item.objectIndex],anchor,dpi,ratio,groups,settings.text);
                if (accept(rect)) visible.append(op);
            }
            selection.commands = visible.join(';');
        } else if (item.style == Style::Hazard) {
            const auto anchor = projection.map(hazards_[item.symbolIndex].anchor+shift);
            if (accept(wreckLabel(dpi,ratio,ColorScheme::Day,false).collisionBounds.translated(anchor))) selection.groups.insert(21);
        } else {
            const auto anchor = projection.map(item.bounds.topLeft()+shift);
            const auto& allowed = settings.navigationTextGroups(objects_[item.objectIndex].objectClass);
            std::map<int,QRectF> labels;
            for (const auto& part : navSymbols_[item.symbolIndex].parts)
                if (part.textGroup && part.visible(&allowed))
                    labels[part.textGroup] = labels[part.textGroup].united(part.shape.boundingRect());
            for (const auto& label : labels) {
                const auto rect = QTransform::fromScale(dpi/96.,dpi/96.).mapRect(label.second).translated(anchor);
                if (accept(rect)) selection.groups.insert(label.first);
            }
        }
    }
    return result;
}

std::shared_ptr<const senc::EdgePriorities> DayPortrayal::edgeOwners(const DepthDisplaySettings& settings) const
{
    const auto* rules=lookupEngine().sourceRules();
    return rules ? edgePriorities_.get(objects_,*rules,settings) : nullptr;
}
QPainterPath DayPortrayal::visibleEdgePath(const QPainterPath& path,unsigned mask,bool reverseDash)
{
    if (mask==senc::Full && !reverseDash) return path;
    QPainterPath output;
    if (path.elementCount()<2 || !mask) return output;
    const auto last=std::size_t(path.elementCount()-1);
    senc::visibleRuns(0,last,mask,[&](auto lo,auto hi) {
        if (reverseDash) {
            for (auto i=lo+1;i<=hi;++i) {
                const bool interior=i>1 && i<last;
                output.moveTo(path.elementAt(int(interior?i:i-1)));
                output.lineTo(path.elementAt(int(interior?i-1:i)));
            }
        } else {
            output.moveTo(path.elementAt(int(lo)));
            for (auto i=lo+1;i<=hi;++i) output.lineTo(path.elementAt(int(i)));
        }
    });
    return output;
}
QPainterPath DayPortrayal::lookupEdges(const CompiledLookup& data,const LookupMode& mode,
                                        const DepthDisplaySettings& settings,bool dash) const
{
    auto path=dash ? data.dashEdges : data.edges;
    if (data.sharedEdges.empty()) return path;
    const auto owners=edgeOwners(settings);
    for (const auto& edge:data.sharedEdges) {
        const auto mask=owners ? owners->mask(edge.id,edge.reversed,mode.priority) : unsigned(senc::Full);
        path.addPath(mask==senc::Full ? (dash ? edge.dash : edge.path) : visibleEdgePath(edge.path,mask,dash && edge.reversed));
    }
    return path;
}

void DayPortrayal::drawLookup(QPainter& painter, const Item& item, const QTransform& transform, const QRectF& screen,
                              const QPainterPath& visibleScreen,
                              const DepthDisplaySettings& settings, double dpi, ColorScheme scheme, PaintPass pass,double symbolScale,const QString* selectedText) const
{
    const auto& data = lookups_[item.symbolIndex];
    const auto& mode = lookupMode(item, settings);
    const QSet<int> groups(settings.textGroups.begin(), settings.textGroups.end());
    if (item.textOnly) {
        lookupEngine().drawText(painter,currentText(item,mode),objects_[item.objectIndex],transform.map(item.bounds.topLeft()),
                            screen,dpi,scheme,groups,settings.text);
        return;
    }
    QPainterPath edges;
    if (pass!=PaintPass::AreaFill && data.separateBoundary) edges=transform.map(lookupEdges(data,mode,settings));
    const bool glDash = pass != PaintPass::AreaFill && data.hasDashEdges && painter.paintEngine()->type() == QPaintEngine::OpenGL2;
    const auto dashEdges = glDash ? transform.map(lookupEdges(data,mode,settings,true)) : QPainterPath();
    const bool glSimple=pass!=PaintPass::AreaFill && painter.paintEngine()->type()==QPaintEngine::OpenGL2 &&
                        !data.sencEdges.empty();
    const double ppmm=physicalPixelsPerMm(painter,settings.displayPixelsPerMm);
    const auto placement=sencLines_?sencLines_->placement(transform):std::nullopt;
    const auto simple=glSimple?transform.map(sencLines_->path(data.sencEdges,ppmm,settings.symbolizedBoundaries,edgeOwners(settings).get(),mode.priority)):QPainterPath();
    const auto commands = lookupCommands(item, mode, settings);
    const auto anchor = lookupAnchor(item, transform);
    const auto drawGraphics=[&](const QString& program) {
        lookupEngine().draw(painter, program, objects_[item.objectIndex],
                            transform.map(item.path), anchor, screen, dpi, scheme, groups,
                            data.separateBoundary ? &edges : nullptr,settings.displayPixelsPerMm,
                            data.patternAnchor ? std::optional<QPointF>(transform.map(*data.patternAnchor)) : std::nullopt,
                            glDash ? &dashEdges : nullptr, pass==PaintPass::Ordered ? PaintPass::Details : pass,glSimple?&simple:nullptr,glSimple && placement ? &*placement : nullptr,symbolScale,data.primitive==3,
                            std::hypot(transform.m11(),transform.m12())*360.*painter.device()->devicePixelRatioF(),settings.displayWidthMm);
    };
    if (pass!=PaintPass::Ordered) { drawGraphics(commands);return; }
    auto allowed=selectedText ? selectedText->split(';',Qt::SkipEmptyParts) : QStringList{};
    for (const auto& command:mode.interleaved.split(';',Qt::SkipEmptyParts)) {
        if (command.startsWith("TX(") || command.startsWith("TE(")) {
            if (!selectedText || allowed.removeOne(command))
                lookupEngine().drawText(painter,command,objects_[item.objectIndex],anchor,screen,dpi,scheme,groups,settings.text);
        } else if (!command.startsWith("AC(") && !command.startsWith("AP(")) drawGraphics(command);
    }
}
}
