// 将海图要素按显示模式编译为查找记录，静态指令可跨帧复用。
#include "day_portrayal.h"
#include "geo_path.h"
#include "seabed_rules.h"
#include "traffic_rules.h"
#include "lookup_conditions.h"
#include <enc/day_chart.h>
#include <QPainter>
#include <cmath>

namespace enc::qt {
namespace {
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
        const bool inaccurate = quality >= 2 && quality <= 9;
        if (procedure == "QUAPOS01") {
            if (primitive == 2)
                return inaccurate ? "LC(LOWACC21)" : "LS(SOLD,1,CSTLN)";
            if (!inaccurate) return {};
            if (quality == 4) return "SY(QUAPOS01)";
            if (quality == 5) return "SY(QUAPOS02)";
            if (quality == 7 || quality == 8) return "SY(QUAPOS03)";
            return "SY(LOWACC01)";
        }
        if (procedure == "SLCONS03") {
            if (primitive == 1)
                return inaccurate ? "SY(LOWACC01)" : "";
            QString result = primitive == 3 ? "AP(CROSSX01);" : "";
            const auto state = feature.attribute("CONDTN"), type = feature.attribute("CATSLC");
            if (inaccurate) return result + "LC(LOWACC21)";
            if (state == "1" || state == "2") return result + "LS(DASH,1,CSTLN)";
            if (type == "6" || type == "15" || type == "16") return result + "LS(SOLD,4,CSTLN)";
            const auto water = feature.attribute("WATLEV");
            return result + (water == "3" || water == "4" ? "LS(DASH,2,CSTLN)" : "LS(SOLD,2,CSTLN)");
        }
        return {};
    });
}
}

void DayPortrayal::addLookups(const DayChart& chart, double longitude, OverlayProjection projection)
{
    const auto& engine = lookupEngine();
    if (!engine.ready()) return;
    const auto append = [&](const ChartGeometry& src, bool floating) {
        if (src.objectIndex < 0 || std::size_t(src.objectIndex) >= objects_.size()) return;
        const auto& object = objects_[src.objectIndex];
        CompiledLookup data;
        data.primitive = src.primitive;
        data.quality = src.positionQuality;
        data.separateBoundary = src.separateBoundary;
        data.anchor = geo::projectAnchor(src.anchor, longitude, projection);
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
            mode.commands = resolve(*mode.rule, object, src.primitive, data.quality, settings, mode.priority, floating);
            if (src.primitive == 3 && object.objectClass == "LNDARE")
                mode.commands.remove("AC(LANDA)"); // 陆地底色已由原生面指令绘制。
            mode.depthDependent = object.objectClass == "DRGARE" && mode.rule->instruction.contains("CS(DEPARE");
            QStringList shapes, labels;
            for (const auto& command : mode.commands.split(';', Qt::SkipEmptyParts)) {
                const auto op = command.trimmed();
                (op.startsWith("TX(") || op.startsWith("TE(") ? labels : shapes).append(op);
            }
            mode.commands = shapes.join(';');
            mode.text = labels.join(';');
            mode.margin96 = engine.margin96(mode.commands, object);
            mode.textMargin96 = engine.margin96(mode.text, object);
            lookupReach96_ = std::max({lookupReach96_, mode.margin96, mode.textMargin96});
            if (!src.visibleEdgeQualities.empty() && mode.rule->instruction.contains("CS(")) {
                QStringList lines;
                int linePriority = mode.priority;
                const auto inaccurate = resolve(*mode.rule, object, src.primitive, 4, settings, linePriority);
                for (const auto& part : inaccurate.split(';',Qt::SkipEmptyParts))
                    if (part.startsWith("LS(") || part.startsWith("LC(")) lines.append(part);
                mode.lowAccuracyLines = lines.join(';');
            }
            return mode;
        };
        data.normal = compile(false);
        data.alternate = src.primitive == 2 ? data.normal : compile(true);
        const bool shapes = !data.normal.commands.isEmpty() || !data.alternate.commands.isEmpty();
        const bool labels = !data.normal.text.isEmpty() || !data.alternate.text.isEmpty();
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
        for (std::size_t i = 0; i < src.visibleEdges.size(); ++i) {
            const auto quality = i < src.visibleEdgeQualities.size() ? src.visibleEdgeQualities[i] : 0;
            const bool separate = quality >= 2 && quality <= 9 &&
                (!data.normal.lowAccuracyLines.isEmpty() || !data.alternate.lowAccuracyLines.isEmpty());
            (separate ? data.lowAccuracyEdges : data.edges)
                .addPath(geo::alignTo(geo::projectLine(src.visibleEdges[i], projection), x));
        }
        item.bounds = item.path.isEmpty() ? QRectF(data.anchor, QSizeF(0,0)) : item.path.boundingRect();
        lookups_.push_back(std::move(data));
        if (shapes) items_.push_back(item);
        if (labels) {
            item.textOnly = true;
            items_.push_back(std::move(item));
        }
    };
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
        if (kind == "LIGHTS") continue;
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

QString DayPortrayal::lookupCommands(const Item& item, const LookupMode& mode, const DepthDisplaySettings& settings) const
{
    if (item.textOnly) return mode.text;
    if (!mode.depthDependent) return mode.commands;
    const auto& data = lookups_[item.symbolIndex];
    int priority = mode.priority;
    return resolve(*mode.rule, objects_[item.objectIndex], data.primitive, data.quality, settings, priority);
}

QPointF DayPortrayal::lookupAnchor(const Item& item, const QTransform& transform, const QPainterPath& clip) const
{
    const auto& data = lookups_[item.symbolIndex];
    const auto original = transform.map(data.anchor);
    if (data.primitive != 3 || clip.contains(original)) return original;
    const auto area = transform.map(item.path).intersected(clip);
    if (area.isEmpty()) return original;
    const auto bounds = area.boundingRect();
    if (area.contains(bounds.center())) return bounds.center();
    // 凹多边形、岛洞或分离部分取一条内部扫描线上最宽的区间。
    const auto polygons = area.toSubpathPolygons();
    double widest = 0;
    QPointF anchor = original;
    for (double fraction : {.5,.25,.75}) {
        const double y = bounds.top() + bounds.height() * fraction;
        std::vector<double> xs;
        for (const auto& polygon : polygons) {
            if (polygon.isEmpty()) continue;
            auto a = polygon.last();
            for (const auto& b : polygon) {
                if ((a.y() > y) != (b.y() > y))
                    xs.push_back(a.x() + (b.x()-a.x()) * (y-a.y()) / (b.y()-a.y()));
                a = b;
            }
        }
        std::sort(xs.begin(), xs.end());
        for (std::size_t i = 1; i < xs.size(); ++i) {
            const auto width = xs[i] - xs[i-1];
            const QPointF p((xs[i] + xs[i-1]) * .5, y);
            if (width > widest && area.contains(p)) { widest = width; anchor = p; }
        }
    }
    return anchor;
}

void DayPortrayal::drawLookup(QPainter& painter, const Item& item, const QTransform& transform, const QRectF& screen,
                              const QPainterPath& visibleScreen,
                              const DepthDisplaySettings& settings, double dpi, ColorScheme scheme) const
{
    const auto& data = lookups_[item.symbolIndex];
    const auto& mode = lookupMode(item, settings);
    const auto edges = data.separateBoundary ? transform.map(data.edges) : QPainterPath();
    const QSet<int> groups(settings.textGroups.begin(), settings.textGroups.end());
    const auto commands = lookupCommands(item, mode, settings);
    const auto anchor = item.textOnly || commands.contains("SY(") ? lookupAnchor(item, transform, visibleScreen)
                                                                 : transform.map(data.anchor);
    lookupEngine().draw(painter, commands, objects_[item.objectIndex],
                        transform.map(item.path), anchor, screen, dpi, scheme, groups,
                        data.separateBoundary ? &edges : nullptr);
    if (!item.textOnly && !data.lowAccuracyEdges.isEmpty()) {
        const auto low = transform.map(data.lowAccuracyEdges);
        lookupEngine().draw(painter, mode.lowAccuracyLines, objects_[item.objectIndex],
                            low, anchor, screen, dpi, scheme, groups, &low);
    }
}
}
