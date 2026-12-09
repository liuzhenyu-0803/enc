// 在单物标、无重叠的固定视口上收集生产 GL 后端实际生成的绘制数据。
// Qt Core 只用于传输 JSON，所有查找、几何、符号与文字均调用 SDK 原生入口。
#include "../sdk/gl/base_strokes.h"
#include "../sdk/gl/geometry_marks.h"
#include "../sdk/gl/hazard_edges.h"
#include "../sdk/gl/point_instructions.h"
#include <enc/area_procedure.h>
#include <enc/gl/light_marks.h>
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <cstdio>

namespace {
using namespace enc;
using namespace enc::gl;
const Polygon area{{{-.008,-.008},{.008,-.008},{.008,.008},{-.008,.008},{-.008,-.008}},{}};
const Ring line{{-.008,-.005},{.008,.005}};
const ChartBaseView view{.5,.5,8000000,512,512,5000};

// 按 readDayChart 的输出结构分流。空间边、测点与危险物的水深保留为有类型的数据。
DayChart fixture(const QJsonObject& probe,LookupTable table)
{
    DayChart chart;
    FeatureInfo info;
    info.objectClass=probe.value("object").toString().toStdString();
    const auto attrs=probe.value("attributes").toObject();
    for (auto it=attrs.begin();it!=attrs.end();++it)
        info.attributes.emplace_back(it.key().toStdString(),it.value().toString().toStdString());
    info.name=std::string(info.attribute("OBJNAM"));
    chart.objects.push_back(info);
    const auto& name=info.objectClass;
    const int primitive=table==LookupTable::Lines ? 2 :
                        (table==LookupTable::Plain || table==LookupTable::Symbolized) ? 3 : 1;
    ChartGeometry g;
    g.objectIndex=0; g.primitive=primitive;
    g.positionQuality=probe.value("spatialQuality").toInt();
    if (primitive==2) g.lines={line};
    if (primitive==3) g.areas={area};
    const auto value=[&](const char* key)->std::optional<double> {
        bool ok=false;
        const double number=attrs.value(key).toString().toDouble(&ok);
        return ok ? std::optional<double>(number) : std::nullopt;
    };
    if (name=="SOUNDG") {
        SoundingGroup group;
        group.objectIndex=0; group.points={{{0,0},7.2}};
        chart.soundings.push_back(group);
    } else if (name=="WRECKS" || name=="OBSTRN" || name=="UWTROC") {
        Obstruction h;
        h.objectIndex=0; h.depth=value("VALSOU"); h.waterLevel=int(value("WATLEV").value_or(0));
        h.category=int(value(name=="WRECKS" ? "CATWRK" : "CATOBS").value_or(0));
        if (probe.contains("waterDepth"))
            h.waters.push_back({"DEPARE",1,probe.value("waterDepth").toDouble(),{},true});
        h.kind=name=="WRECKS" ? HazardKind::Wreck : name=="UWTROC" ? HazardKind::Rock : HazardKind::Obstruction;
        h.geometry=primitive==1 ? HazardGeometry::Point : primitive==2 ? HazardGeometry::Line : HazardGeometry::Area;
        if (primitive!=1) {
            h.sourceExtent=HazardExtent{-.008,-.008,.008,.008};
            h.edges.push_back({primitive==2 ? line : area.outer});
            h.areas=g.areas;
        }
        if (h.kind==HazardKind::Wreck) chart.wrecks.push_back(h);
        else chart.obstructions.push_back(h);
    } else if (name=="DEPARE" || name=="DEPCNT" || name=="COALNE" || (name=="LNDARE" && primitive==3)) {
        DayFeature f;
        f.objectIndex=0; f.areas=g.areas; f.lines=g.lines;
        f.object=name=="COALNE" ? DayObject::Coastline : name=="LNDARE" ? DayObject::LandArea :
                 primitive==3 ? DayObject::DepthArea : DayObject::DepthContour;
        f.depthMin=value("DRVAL1"); f.depthMax=value("DRVAL2"); f.contourDepth=value("VALDCO");
        f.coastCategory=int(value("CATCOA").value_or(0));
        f.radarConspicuous=int(value("CONRAD").value_or(0));
        f.positionQuality=int(value("QUAPOS").value_or(0));
        if (primitive==2) f.lineEdges={{{line.size()-1,false,1,2,3}}};
        chart.features.push_back(f);
        if (name=="LNDARE" && !info.name.empty()) chart.lookupFeatures.push_back(g);
    } else if (primitive==1 && (name.compare(0,3,"BOY")==0 || name.compare(0,3,"BCN")==0 ||
               name=="DAYMAR" || name=="TOPMAR" || name=="LIGHTS")) {
        chart.navPoints.push_back({{},0,0});
    } else chart.lookupFeatures.push_back(g);
    // 顶标的独立原版对照可在同一单元放置零个或多个平台。浮灯和灯船由通用查表入口读取。
    for (const auto& entry:probe.value("platforms").toArray()) {
        const auto p=entry.toObject();
        FeatureInfo platform; platform.objectClass=p["name"].toString().toStdString();
        const int id=int(chart.objects.size());
        const GeoPoint where{p["x"].toDouble(),p["y"].toDouble()};
        chart.objects.push_back(platform);
        if (platform.objectClass=="LITFLT" || platform.objectClass=="LITVES") {
            ChartGeometry shape; shape.primitive=1; shape.objectIndex=id; shape.anchor=where;
            chart.lookupFeatures.push_back(shape);
        } else chart.navPoints.push_back({where,id,0});
    }
    return chart;
}

// 输出源物标的顶点数和完整文字，背景或覆盖掩膜不能让物标误通过。
QJsonObject run(const QJsonObject& probe,const Cell& cell,const HazardSymbols& symbols,const SoundingFont& font)
{
    static const QMap<QString,LookupTable> tables{{"Simplified",LookupTable::Simplified},{"Paper",LookupTable::Paper},
        {"Lines",LookupTable::Lines},{"Plain",LookupTable::Plain},{"Symbolized",LookupTable::Symbolized}};
    const auto table=tables.value(probe.value("table").toString());
    const auto chart=fixture(probe,table);
    DepthDisplaySettings display;
    display.safetyContour=probe.value("safetyContour").toDouble(display.safetyContour);
    display.safetyDepth=probe.value("safetyDepth").toDouble(display.safetyDepth);
    display.simplifiedPoints=table==LookupTable::Simplified;
    display.symbolizedBoundaries=table==LookupTable::Symbolized;
    display.showMeta=true; display.showQuality=true;
    const auto* rule=symbols.rules().find(chart.objects.front(),table,false);
    QJsonObject result{{"rcid",rule?rule->rcid:-1}};
    if (probe.contains("inspectLookup")) {
        if (rule) result["lookup"]=QJsonArray{rule->rcid,rule->priority,rule->category,QString::fromStdString(rule->instruction)};
        return result;
    }
    if (rule && probe.contains("sourceCondition")) {
        const auto cs=rule->instruction.find("CS(");
        if (cs!=std::string::npos) {
            const auto name=std::string_view(rule->instruction).substr(cs+3,8);
            const int primitive=table==LookupTable::Lines ? 2 :
                (table==LookupTable::Plain || table==LookupTable::Symbolized) ? 3 : 1;
            int priority=rule->priority;
            if (const auto value=chartAreaProcedure(name,chart.objects.front(),display,priority,primitive,
                                                    probe.value("spatialQuality").toInt()))
                result["areaCondition"]=QString::fromStdString(*value);
        }
    }
    if (probe.contains("floating")) {
        result["callsTopmark"]=rule && rule->instruction.find("CS(TOPMAR01)")!=std::string::npos;
        result["procedure"]=QString::fromStdString(pointCondition("TOPMAR01",chart.objects.front(),1,0,
                                            probe["floating"].toBool()).value_or(""));
    }
    ChartBase base(cell,chart);
    ChartPalette palette{};
    for (auto& rgb:palette) rgb={63,127,191};
    auto mesh=base.mesh(view,display,palette,false);
    const auto connectors=senc::connectorDirections(chart.sencEdgeUses,chart.objects,symbols.rules(),display.symbolizedBoundaries);
    const auto owners=senc::EdgePriorityIndex(chart).get(chart.objects,symbols.rules(),display);
    BaseStrokes(chart).append(mesh,base,view,display,96,palette,symbols.areas(),connectors,true,*owners);
    HazardEdges(chart).append(mesh,base,view,display,96,palette,symbols,*owners);
    GeometryMarks(chart).append(mesh,base,view,display,96,symbols,connectors,true,*owners);
    int fills=0,patterns=0,edges=0,symbol=0;
    for (const auto& range:mesh.ranges) {
        if (range.objectIndex!=0) continue;
        const int count=int(range.end-range.first);
        if (!range.fill) edges+=count;
        else if (range.texture) patterns+=count;
        else fills+=count;
    }
    QJsonArray texts;
    std::vector<Vertex> marks;
    for (const auto& h:HazardMarks(chart).layout(view,display,96,symbols)) {
        if (h.objectIndex!=0) continue;
        symbol+=int(h.vertices.size());
        marks.insert(marks.end(),h.vertices.begin(),h.vertices.end());
        if (h.wantsWreckLabel) texts.append("Wk");
    }
    const auto collect=[&](const std::vector<PointMark>& points) {
        for (const auto& m:points) {
            if (m.graphics.objectIndex!=0) continue;
            symbol+=int(m.graphics.vertices.size()+m.soundingVertices.size());
            marks.insert(marks.end(),m.graphics.vertices.begin(),m.graphics.vertices.end());
            for (const auto& label:m.labels) texts.append(QString::fromStdString(label.text));
        }
    };
    collect(PointMarks(chart).layout(view,display,96,symbols,&font));
    collect(LightMarks(chart).layout(view,display,96,symbols));
    // 用源指令单独取候选符号，比对实际输出的形状、纹理坐标、颜色及透明度。
    // 忽略相机中的锚点平移；搜索从上次命中的末尾继续，保留 SY 顺序和重复次数。
    QJsonArray absent;
    auto next=marks.cbegin();
    for (const auto& input:probe.value("symbols").toArray()) {
        const auto name=input.toString();
        std::vector<Vertex> reference;
        const double angle=probe.value("attributes").toObject()["ORIENT"].toString().toDouble();
        symbols.appendSymbol(reference,0,0,name.toStdString(),96,angle);
        const auto found=std::search(next,marks.cend(),reference.begin(),reference.end(),[](const Vertex& a,const Vertex& b) {
            return a.dx==b.dx && a.dy==b.dy && a.u==b.u && a.v==b.v &&
                   a.r==b.r && a.g==b.g && a.b==b.b && a.a==b.a;
        });
        if (found==marks.cend() || reference.empty()) absent.append(name);
        else next=found+reference.size();
    }
    result["missingSymbols"]=absent;
    result["fill"]=fills; result["pattern"]=patterns; result["edge"]=edges;
    result["symbol"]=symbol; result["text"]=texts;
    return result;
}
}

int main(int argc,char** argv)
{
    QCoreApplication app(argc,argv);
    if (app.arguments().size()!=2) return 2;
    QFile input,output;
    if (!input.open(stdin,QIODevice::ReadOnly) || !output.open(stdout,QIODevice::WriteOnly)) return 2;
    const auto doc=QJsonDocument::fromJson(input.readAll());
    if (!doc.isArray()) return 2;
    const auto dir=std::filesystem::u8path(app.arguments()[1].toUtf8().constData());
    const auto symbols=HazardSymbols::load(dir,ColorScheme::Day);
    Cell cell; cell.id="AA5PROBE"; cell.scale=5000; cell.coverage={area};
    SoundingFont font;
    auto atlas=std::make_shared<SymbolAtlas>();
    atlas->width=10; atlas->height=1; atlas->rgba.assign(40,255); font.atlas=atlas;
    for (int i=0;i<10;++i) font.digits[i]={i,0,1,1};
    QJsonArray results;
    for (const auto& inputItem:doc.array()) results.append(run(inputItem.toObject(),cell,symbols,font));
    const auto json=QJsonDocument(results).toJson(QJsonDocument::Compact);
    return output.write(json)==json.size() ? 0 : 1;
}
