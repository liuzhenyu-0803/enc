// 在没有 Qt 图示实现的宿主中，用真实 ENC、原版 PNG 和实际 GL 颜色附件检验危险标位。
#include <enc/gl/chart_layer.h>
#include <enc/gl/hazard_marks.h>
#include <enc/gl/point_marks.h>
#include <enc/raster_symbol.h>
#include "../sdk/gl/point_instructions.h"
#include "../sdk/gl/chart_arc.h"
#include <QDir>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QtTest>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
using namespace enc;
using namespace enc::gl;

// 相机中心固定在源地理坐标上；使用整物理像素验证规则和图块定位。
ChartBaseView camera(GeoPoint p,int size=128)
{
    constexpr double pi=3.14159265358979323846;
    return {.5+p.lon/360.,.5-std::asinh(std::tan(p.lat*pi/180.))/(2*pi),24000000.,double(size),double(size),6000.};
}

// 顶点 UV 对应固定版 XML 的真实原点，避免仅按色块面积判断选图。
bool uses(const HazardMark& mark,const HazardSymbols& symbols,const char* name)
{
    const auto* glyph=symbols.find(name);
    if (!glyph) return false;
    const auto& atlas=symbols.atlas();
    for (std::size_t i=0;i+5<mark.vertices.size();i+=3) {
        const auto& a=mark.vertices[i]; const auto& c=mark.vertices[i+5];
        if (std::lround(a.u*atlas.width)==glyph->source.left && std::lround(a.v*atlas.height)==glyph->source.top &&
            std::lround(c.u*atlas.width)==glyph->source.left+glyph->source.width &&
            std::lround(c.v*atlas.height)==glyph->source.top+glyph->source.height) return true;
    }
    return false;
}

// 独立读取不同配色的真实 PNG，检查行序和透明颜色。
const QString dataPath=qEnvironmentVariable("ENC_S52_DATA_DIR",QStringLiteral(ENC_S52_TEST_DATA_DIR));
}

class NativeMarksTest final : public QObject {
    Q_OBJECT
private slots:
    // 独立编译固定版 S57Obj、_getParamVal、TX/TE 和 _parseTEXT 的逐条输出。
    void originalTextRequests()
    {
        QFile reference(QFINDTESTDATA("data/portrayal-reference/text-commands.tsv"));
        QVERIFY(reference.open(QIODevice::ReadOnly));
        reference.readLine();
        int count=0;
        while (!reference.atEnd()) {
            auto row=reference.readLine();
            if (row.endsWith('\n')) row.chop(1);
            if (row.endsWith('\r')) row.chop(1);
            const auto fields=row.split('\t');
            QVERIFY2(fields.size()==4 || fields.size()==12,row);
            FeatureInfo object{"NEWOBJ","",1};
            for (const auto& pair:fields[2].split('|')) {
                if (pair.isEmpty()) continue;
                const auto equals=pair.indexOf('=');
                QVERIFY(equals==6);
                object.attributes.emplace_back(pair.left(equals).toStdString(),pair.mid(equals+1).toStdString());
            }
            const auto commands=parsePointCommands(fields[0].toStdString());
            QCOMPARE(commands.size(),std::size_t(1));
            const auto actual=pointText(commands.front(),object,{fields[1][0]=='1',fields[1][1]=='1'});
            if (fields.size()==4) {
                QCOMPARE(fields[3],QByteArray("-"));
                QVERIFY2(!actual,row);
            } else {
                QVERIFY2(actual,row);
                const QList<QByteArray> encoded{QByteArray::fromStdString(actual->text),QByteArray::fromStdString(actual->colorName),
                    QByteArray::number(actual->bodyPoints),QByteArray::number(actual->weight),QByteArray::number(actual->horizontal),
                    QByteArray::number(actual->vertical),QByteArray::number(actual->xOffset),QByteArray::number(actual->yOffset),
                    QByteArray::number(actual->group)};
                QVERIFY2(encoded==fields.mid(3),row+" -> "+encoded.join('|'));
            }
            ++count;
        }
        QVERIFY(count>100);
    }

    // 核对 NEWOBJ 使用原版 CA 扇弧时的尺寸、角度及几何类型。
    void newObjectSectorArcs()
    {
        const auto symbols=HazardSymbols::load(std::filesystem::u8path(dataPath.toStdString()),ColorScheme::Day);
        const auto arc=parsePointCommands("CA(CHGRN,7,LITRD,3,300,30,12,18)").at(0);
        const auto source=lights::parseArc(arc.args);
        QVERIFY(source);
        const auto large=lights::layoutArc(*source,2,300,24000000,90000);
        QCOMPARE(large.radius,24.); QCOMPARE(large.width,2.); QCOMPARE(large.border,9.);
        QCOMPARE(large.start,300.); QCOMPARE(large.sweep,90.);
        const auto smallScreen=lights::layoutArc(*source,2,60,24000000,90000);
        QCOMPARE(smallScreen.radius,12.); QCOMPARE(smallScreen.width,2.); QCOMPARE(smallScreen.legs,18.);
        const auto unscaled=lights::layoutArc(*source,2,160,24000000,90000);
        QCOMPARE(unscaled.width,6.); QCOMPARE(unscaled.border,13.);
        const auto noScamin=lights::layoutArc(*source,2,160,1000,0);
        QCOMPARE(noScamin.radius,12.); QCOMPARE(noScamin.width,1.2);
        QVERIFY(!lights::parseArc({"CHBLK","bad","LITRD","2","0","360","12","0"}));
        auto display=DepthDisplaySettings{};
        display.displayPixelsPerMm=2.; display.displayWidthMm=160.;
        display.textGroups.clear();
        for (int primitive:{1,2,3}) {
            DayChart chart;
            chart.objects.push_back({"NEWOBJ","",primitive,{{"SYMINS","MP();CA(CHGRN,7,LITRD,3,300,30,12,18)"},{"SCAMIN","90000"}}});
            ChartGeometry g;
            g.objectIndex=0; g.primitive=primitive; g.scaleMinimum=90000;
            if (primitive==2) g.lines.push_back({{-.0001,0},{.0001,0}});
            if (primitive==3) g.areas.push_back({{{-.0001,-.0001},{.0001,-.0001},{.0001,.0001},{-.0001,.0001}},{}});
            chart.lookupFeatures.push_back(g);
            const auto result=PointMarks(chart).layout(camera({0,0}),display,96,symbols);
            QCOMPARE(result.size(),std::size_t(1));
            const auto& vertices=result[0].graphics.vertices;
            QVERIFY(vertices.size()>12); // two rings and both dashed legs
            QCOMPARE(vertices[0].u,-15.f); QCOMPARE(vertices[6].u,-8.f); QCOMPARE(vertices[0].v,24.f);
            QCOMPARE(vertices[0].r,0.f); QCOMPARE(vertices[0].g,0.f); QCOMPARE(vertices[0].b,0.f);
            const auto red=symbols.areas().color("LITRD").value();
            QCOMPARE(vertices[6].r,red[0]/256.f);
            QVERIFY(std::abs(vertices[0].dashPeriod-300.*3.141592653589793/180.)<1.e-6);
            QVERIFY(std::abs(vertices[0].dashFraction-390.*3.141592653589793/180.)<1.e-6);
            chart.objects[0].attributes[0].second="MP()";
            QVERIFY(PointMarks(chart).layout(camera({0,0}),display,96,symbols).empty());
        }
    }

    // 按源码的字节偏移解释颜色与线宽，并检查两种混合符号、两种面图案的资源选择。
    void originalPaintOperands()
    {
        const auto rules=parsePointCommands("AC(TRFCF,3);AC(CHBLKsuffix);LS(DOTT,2,CHMGD);LS(SOLD,12,CHWHT);LS(TEST,1,CHYLW)");
        QCOMPARE(rules.size(),std::size_t(5));
        QCOMPARE(rules[0].args[0],std::string("TRFCF"));
        QCOMPARE(rules[1].args[0],std::string("CHBLK"));
        QCOMPARE(rules[2].args[0],std::string("DOTT"));
        QCOMPARE(rules[2].args[1],std::string("2"));
        QCOMPARE(rules[2].args[2],std::string("CHMGD"));
        QCOMPARE(rules[3].args[1],std::string("12"));
        QCOMPARE(rules[3].args[2],std::string(",CHWH"));
        QCOMPARE(rules[4].args[0],std::string("SOLD"));
        const auto symbols=HazardSymbols::load(std::filesystem::u8path(dataPath.toStdString()),ColorScheme::Day);
        QVERIFY(symbols.selectedRaster("LIGHTS81"));
        QVERIFY(symbols.find("LIGHTS82") && !symbols.selectedRaster("LIGHTS82")); // 同名最后一条 prefer-bitmap=no。
        const auto& areas=symbols.areas();
        const std::array<std::uint8_t,3> black{};
        QVERIFY(areas.instructionColor(",CHWH")==black);
        QVERIFY(areas.instructionColor("CHYLW_extra")==areas.color("CHYLW").value());
        QVERIFY(!areas.tile("MISSING1",3,symbols.atlas()));
        const auto bitmap=areas.tile("FOULAR01",3,symbols.atlas()),bitmap6=areas.tile("FOULAR01",6,symbols.atlas());
        const auto vector=areas.tile("MARSHES1",3,symbols.atlas()),vector6=areas.tile("MARSHES1",6,symbols.atlas());
        QVERIFY(bitmap && bitmap6 && vector && vector6);
        QCOMPARE(bitmap->width,bitmap6->width); QCOMPARE(bitmap->height,bitmap6->height);
        QVERIFY(vector->width!=vector6->width || vector->height!=vector6->height);
        const RasterSymbolBox box{-2,-1,6,4};
        QVERIFY(rasterSymbolFitsArea(box,20.8,10.7,17,8,25,14));
        QVERIFY(!rasterSymbolFitsArea(box,20.8,10.7,18,8,25,14)); // 像素 18 恰在边界上。
    }

    // 日、昏、夜的原始 RGBA 字节必须逐行等于独立解码器，包括 alpha 为零的纹素。
    void originalAtlas()
    {
        const QStringList images{"rastersymbols-day.png","rastersymbols-dusk.png","rastersymbols-dark.png"};
        for (int i=0;i<images.size();++i) {
            const auto symbols=HazardSymbols::load(std::filesystem::u8path(dataPath.toStdString()),ColorScheme(i));
            const auto& atlas=symbols.atlas();
            QVERIFY(symbols.find("PLNPOS02") && symbols.reach96()<1000);
            std::vector<Vertex> undefinedPivot;
            symbols.appendSymbol(undefinedPivot,0,0,"PLNPOS02",96);
            QVERIFY(undefinedPivot.empty());
            const auto expected=QImage(QDir(dataPath).filePath(images[i])).convertToFormat(QImage::Format_RGBA8888);
            QCOMPARE(atlas.width,expected.width()); QCOMPARE(atlas.height,expected.height());
            for (int y=0;y<atlas.height;++y)
                QVERIFY(std::memcmp(expected.constScanLine(y),atlas.rgba.data()+std::size_t(y)*atlas.width*4,atlas.width*4)==0);
        }
    }

    // OBSTRN04 的 OBJNAM 按组 26 请求宿主文字。直接查找行绕过整个条件过程。
    void namedObstructionLabel()
    {
        DayChart chart;
        FeatureInfo obj;
        obj.objectClass="OBSTRN";
        obj.attributes={{"OBJNAM","Horn Rock"}};
        chart.objects.push_back(obj);
        Obstruction hazard;
        hazard.objectIndex=0;
        hazard.position={0,0};
        chart.obstructions.push_back(hazard);
        const auto symbols=HazardSymbols::load(std::filesystem::u8path(dataPath.toStdString()),ColorScheme::Day);
        const auto labels=[&](const DepthDisplaySettings& settings) {
            return PointMarks(chart).layout(camera({0,0}),settings,96,symbols);
        };
        DepthDisplaySettings settings;
        settings.textGroups={26};
        const auto result=labels(settings);
        QCOMPARE(result.size(),std::size_t(1));
        QCOMPARE(result.front().labels.size(),std::size_t(1));
        QCOMPARE(result.front().labels.front().text,std::string("Horn Rock"));
        QCOMPARE(result.front().labels.front().group,26);
        settings.textGroups={21};
        QVERIFY(labels(settings).empty());
        settings.textGroups={26};
        chart.objects.front().attributes.emplace_back("CATOBS","7");
        QVERIFY(labels(settings).empty());
    }

    // 固定版没有这些点符号。核对取图 UV、线回退所用的点 Rule 及原点，区别同名线型。
    void originalResourceFallback()
    {
        const auto symbols=HazardSymbols::load(std::filesystem::u8path(dataPath.toStdString()),ColorScheme::Day);
        for (const char* missing:{"FLTHAZ02","ESSARE01","PSSARE01","BOYSPH79","TOPSHP33","DGPS01DRFSTA01","rdocal02"}) {
            HazardMark mark;
            symbols.appendSymbol(mark.vertices,0,0,missing,96);
            QVERIFY(uses(mark,symbols,"QUESMRK1"));
        }
        HazardMark tower;
        symbols.appendSymbol(tower.vertices,0,0,"TOWERS74|",96);
        QVERIFY(uses(tower,symbols,"TOWERS74"));
        const auto* line=symbols.areas().instructionLine("QUESMRK1");
        const auto* fallback=symbols.areas().instructionLine("ARCSLN01");
        QVERIFY(line && fallback && line!=fallback);
        QCOMPARE(fallback,symbols.areas().instructionLine("NEWOBJ01"));
        QCOMPARE(line->periodMm,16.56); QCOMPARE(fallback->periodMm,.05);
        QVERIFY(!fallback->ink.empty());
        const auto first=fallback->ink.front().paths.front().front();
        QCOMPARE(first.x,15.65); QCOMPARE(first.y,13.16);
        QCOMPARE(fallback->ink.front().color,std::string("CHMGD"));
    }

    // 基本显示页包含 WRECKS #113 和 UWTROC #114，各自使用相同的邻接水域和标深值。
    void actualHazardSettings()
    {
        const QString root=qEnvironmentVariable("ENC_S64_DISPLAY_DIR",QStringLiteral(ENC_S64_DEFAULT_DIR));
        const auto file=QDir(root).filePath("Base/ENC_ROOT/AA5DBASE.000");
        if (!QFileInfo::exists(file) && qEnvironmentVariableIntValue("ENC_REQUIRE_REFERENCE_PORTRAYAL")!=1 &&
            !qEnvironmentVariableIsSet("ENC_S64_DISPLAY_DIR")) QSKIP("未配置 S-64 基本显示页");
        const auto chart=readDayChart(std::filesystem::u8path(file.toStdString()));
        QVERIFY2(chart.error.empty(),chart.error.c_str());
        const auto symbols=HazardSymbols::load(std::filesystem::u8path(dataPath.toStdString()),ColorScheme::Day);
        const HazardMarks marks(chart);
        for (const auto& object:std::array<std::pair<const char*,int>,2>{{{"WRECKS",113},{"UWTROC",114}}}) {
            const auto find=[&](const auto& hazard){const auto& info=chart.objects.at(hazard.objectIndex);
                return info.objectClass==object.first && info.recordId==object.second;};
            const UnderwaterHazard* item=nullptr;
            for (const auto& wreck:chart.wrecks) if (find(wreck)) item=&wreck;
            for (const auto& rock:chart.obstructions) if (find(rock)) item=&rock;
            QVERIFY(item);
            const auto view=camera(item->position);
            DepthDisplaySettings settings;
            settings.safetyDepth=10;
            const auto selected=[&](const DepthDisplaySettings& s) {
                const auto layout=marks.layout(view,s,96,symbols);
                for (const auto& m:layout) if (m.objectIndex==item->objectIndex) return m;
                return HazardMark{};
            };
            settings.safetyContour=10;
            auto m=selected(settings);
            QVERIFY(uses(m,symbols,"ISODGR51")); QCOMPARE(m.priority,4);
            settings.safetyContour=5;
            m=selected(settings);
            QVERIFY(uses(m,symbols,"SOUNDG21")); QVERIFY(uses(m,symbols,"SOUNDG10"));
            QVERIFY(uses(m,symbols,object.second==113?"DANGER52":"DANGER51"));
            settings.safetyDepth=11;
            m=selected(settings);
            QVERIFY(uses(m,symbols,"SOUNDS21")); QVERIFY(uses(m,symbols,"SOUNDS10"));
        }
        // 同一 S-64 面状碍航物在足够大的源框中保留完整位图，缩小时逐枚消隐。
        const auto area=std::find_if(chart.obstructions.begin(),chart.obstructions.end(),[&](const auto& h) {
            return chart.objects.at(h.objectIndex).recordId==75;
        });
        QVERIFY(area!=chart.obstructions.end() && area->sourceExtent);
        auto map=camera(area->position,512);
        const auto plotted=[&]() {
            for (auto m:marks.layout(map,{},96,symbols)) if (m.objectIndex==area->objectIndex) return m;
            return HazardMark{};
        };
        // 此版查表请求 FLTHAZ02，原符号库缺少定义；_LUP2rules 统一回退到 QUESMRK1。
        const auto areaMark=plotted(); QCOMPARE(areaMark.primitive,3); QVERIFY(uses(areaMark,symbols,"QUESMRK1"));
        const auto& extent=*area->sourceExtent;
        QVERIFY(std::abs(areaMark.screenX-(256.+(.5+(extent.west+extent.east)/720.-map.centerX)*map.worldPixels))<.01);
        map.worldPixels/=1000.; QVERIFY(plotted().vertices.empty());

        // OBSTRN04 的浅水线在包围盒中心绘制标深，孤立危险与大于 20 米的线只绘边线。
        DayChart lines; lines.objects.push_back({"OBSTRN","",1});
        Obstruction line; line.geometry=HazardGeometry::Line; line.objectIndex=0; line.depth=11;
        line.sourceExtent=HazardExtent{4.9,14.9,5.1,15.1}; line.position={4.94,14.94};
        lines.obstructions.push_back(line); map=camera({5,15},512);
        DepthDisplaySettings display; display.safetyContour=10; display.safetyDepth=10;
        auto linear=HazardMarks(lines).layout(map,display,96,symbols);
        QCOMPARE(linear.size(),std::size_t{1}); QCOMPARE(linear.front().primitive,2);
        QVERIFY(uses(linear.front(),symbols,"SOUNDG21")); QVERIFY(std::abs(linear.front().screenX-256.)<.01);
        lines.obstructions[0].depth=23; QVERIFY(HazardMarks(lines).layout(map,display,96,symbols).empty());
        lines.obstructions[0].depth=5; lines.obstructions[0].waters.push_back({"DEPARE",1,10.,20.,true});
        QVERIFY(HazardMarks(lines).layout(map,display,96,symbols).empty());
    }

    // 巴尔的摩 #1 的同一真实要素能切换两张点表，名字由 S-57 属性进入宿主文字接口。
    void generalPointAndDepth()
    {
        const auto chart=readDayChart(std::filesystem::u8path(ENC_UPDATE_FIXTURE_DIR)/"US5BALBA.000");
        QVERIFY2(chart.error.empty(),chart.error.c_str());
        const auto beacon=std::find_if(chart.navPoints.begin(),chart.navPoints.end(),[&](const auto& p) {
            const auto& info=chart.objects.at(p.objectIndex); return info.objectClass=="BCNLAT" && info.recordId==1;
        });
        QVERIFY(beacon!=chart.navPoints.end());
        const auto resources=HazardSymbols::load(std::filesystem::u8path(dataPath.toStdString()),ColorScheme::Day);
        PointMarks marks(chart);
        DepthDisplaySettings settings;
        auto glyphs=std::make_shared<SymbolAtlas>(); glyphs->width=10; glyphs->height=1; glyphs->rgba.assign(40,255);
        SoundingFont font; font.atlas=glyphs;
        for (int i=0;i<10;++i) font.digits[i]={i,0,1,1};
        const auto select=[&](const ChartBaseView& camera,int id) {
            std::vector<PointMark> picked;
            for (auto m:marks.layout(camera,settings,96,resources,&font)) if (m.graphics.objectIndex==id) picked.push_back(std::move(m));
            return picked;
        };
        auto map=camera(beacon->position);
        auto selected=select(map,beacon->objectIndex); QCOMPARE(selected.size(),std::size_t{1});
        QVERIFY(uses(selected.front().graphics,resources,"BCNLAT22"));
        QCOMPARE(selected.front().labels.size(),std::size_t{1});
        const auto& title=selected.front().labels.front();
        QCOMPARE(QString::fromStdString(title.text),QStringLiteral("Marley Creek Daybeacon 7"));
        QCOMPARE(title.group,21); QCOMPARE(title.bodyPoints,10); QCOMPARE(title.horizontal,2);
        settings.simplifiedPoints=false; settings.showAtonText=false;
        selected=select(map,beacon->objectIndex); QCOMPARE(selected.size(),std::size_t{1});
        QVERIFY(uses(selected.front().graphics,resources,"BCNSTK61")); QVERIFY(selected.front().labels.empty());
        map.scaleDenominator=30000; QVERIFY(select(map,beacon->objectIndex).empty());

        QVERIFY(!chart.soundings.empty() && !chart.soundings.front().points.empty());
        const auto& group=chart.soundings.front(); map=camera(group.points.front().position);
        map.scaleDenominator=1;
        selected=select(map,group.objectIndex);
        QVERIFY(!selected.empty() && !selected.front().soundingVertices.empty());
        for (int category : {0,1,2}) {
            settings.displayCategory=category;
            QVERIFY(!select(map,group.objectIndex).empty());
        }
        settings.showSoundings=false; QVERIFY(select(map,group.objectIndex).empty());

        std::vector<Vertex> v;
        resources.appendSymbol(v,0,0,"CURENT01",96,90);
        QVERIFY(!v.empty()); QVERIFY(std::all_of(v.begin(),v.end(),[](const auto& vert){return vert.u<0;}));
        FeatureInfo bottom{"SBDARE","",1,{{"NATSUR","4,14"}}};
        auto cmd=parsePointCommands("TX(NATSUR,1,2,2,'15110',0,0,CHBLK,25)");
        auto label=pointText(cmd.front(),bottom);
        QVERIFY(label); QCOMPARE(QString::fromStdString(label->text),QStringLiteral("sand,coral"));
        const auto name=parsePointCommands("TX(OBJNAM,1,2,2,'15110',0,0,CHBLK,26)").front();
        FeatureInfo named{"SEAARE","Harbour",1,{{"NOBJNM","Harbour"}}};
        QVERIFY(!pointText(name,named));
        named.attributes.emplace_back("OBJNAM","Sea");
        label=pointText(name,named);
        QVERIFY(label); QCOMPARE(QString::fromStdString(label->text),QStringLiteral("Sea"));
        // 移动端与 PC 读取完整十进制数字，非法/溢出的原始字段不产生注记。
        const auto depth=parsePointCommands("TE('%.1f','VALSOU',1,2,2,'15110',0,0,CHBLK,25)").front();
        FeatureInfo sample{"OBSTRN","",1,{{"VALSOU","-1.25e1"}}};
        label=pointText(depth,sample); QVERIFY(label);
        QCOMPARE(QString::fromStdString(label->text),QStringLiteral("-12.5"));
        for (const auto* invalid:{"1,5","+1","1.5 m","0x1p2","1e999","1e-999","2147483641"}) {
            sample.attributes.front().second=invalid;
            QVERIFY(!pointText(depth,sample));
        }
    }

    // 实际 ENC 的昼标颜色、图案与 TOPSHP 可能让查表直接选符号或转入 TOPMAR01。
    void decodedTopmarks_data()
    {
        QTest::addColumn<bool>("standard");
        QTest::newRow("NOAA-US5BALBA")<<false;
        QTest::newRow("S64-AA5STNDR")<<true;
    }
    void decodedTopmarks()
    {
        QFETCH(bool,standard);
        const QString reference=qEnvironmentVariable("ENC_S64_DISPLAY_DIR",QStringLiteral(ENC_S64_DEFAULT_DIR));
        const auto file=standard ? QDir(reference).filePath("Standard/ENC_ROOT/AA5STNDR.000")
                                 : QDir(QStringLiteral(ENC_UPDATE_FIXTURE_DIR)).filePath("US5BALBA.000");
        if (standard && !QFileInfo::exists(file) && qEnvironmentVariableIntValue("ENC_REQUIRE_REFERENCE_PORTRAYAL")!=1 &&
            !qEnvironmentVariableIsSet("ENC_S64_DISPLAY_DIR")) QSKIP("未配置 S-64 标准显示页");
        const auto chart=readDayChart(std::filesystem::u8path(file.toStdString()));
        QVERIFY2(chart.error.empty(),chart.error.c_str());
        const auto symbols=HazardSymbols::load(std::filesystem::u8path(dataPath.toStdString()),ColorScheme::Day);
        const PointMarks marks(chart);
        const std::map<int,std::array<std::string,2>> standardRows{
            {122,{"DAYTRI05","TOPSHQ25"}},{123,{"DAYTRI01","TOPSHQ24"}},{124,{"DAYSQR01","TOPSHQ21"}},
            {191,{"DAYSQR01","DAYSQR21"}},{192,{"DAYSQR01","TOPSHP23"}},{193,{"DAYSQR01","TOPSHP82"}},
            {196,{"","TOPMAR24"}}};
        int checked=0;
        for (const auto& point:chart.navPoints) {
            const auto& info=chart.objects.at(point.objectIndex);
            if (info.objectClass!="TOPMAR" && info.objectClass!="DAYMAR") continue;
            const auto& names=standard ? standardRows.at(info.recordId) : std::array<std::string,2>{"DAYSQR01","TOPSHP48"};
            for (int mode=0;mode<2;++mode) {
                DepthDisplaySettings display; display.simplifiedPoints=mode==0; display.textGroups.clear();
                const auto visible=marks.layout(camera(point.position),display,96,symbols);
                const auto actual=std::find_if(visible.begin(),visible.end(),[&](const auto& mark) {
                    return mark.graphics.objectIndex==point.objectIndex;
                });
                if (names[mode].empty()) { QVERIFY(actual==visible.end()); continue; }
                QVERIFY2(actual!=visible.end(),names[mode].c_str());
                std::vector<Vertex> expected;
                symbols.appendSymbol(expected,0,0,names[mode],96);
                const auto& vertices=actual->graphics.vertices;
                QCOMPARE(vertices.size(),expected.size());
                for (std::size_t i=0;i<expected.size();++i) {
                    QCOMPARE(vertices[i].dx,expected[i].dx); QCOMPARE(vertices[i].dy,expected[i].dy);
                    QCOMPARE(vertices[i].u,expected[i].u); QCOMPARE(vertices[i].v,expected[i].v);
                    QCOMPARE(vertices[i].r,expected[i].r); QCOMPARE(vertices[i].g,expected[i].g);
                    QCOMPARE(vertices[i].b,expected[i].b); QCOMPARE(vertices[i].a,expected[i].a);
                }
            }
            ++checked;
        }
        QCOMPARE(checked,standard ? 7 : 4);
    }

    // S-64 流向点 #27 与面 #79 都以 CAT_TS=3、ORIENT=90 选择 CURENT01，缺少流速时无文字。
    void decodedTidalStreams()
    {
        const auto directory=qEnvironmentVariable("ENC_S64_DISPLAY_DIR",QStringLiteral(ENC_S64_DEFAULT_DIR));
        const auto file=QDir(directory).filePath("Other/ENC_ROOT/AA5OTHER.000");
        if (!QFileInfo::exists(file) && qEnvironmentVariableIntValue("ENC_REQUIRE_REFERENCE_PORTRAYAL")!=1 &&
            !qEnvironmentVariableIsSet("ENC_S64_DISPLAY_DIR")) QSKIP("未配置 S-64 其他显示页");
        const auto chart=readDayChart(std::filesystem::u8path(file.toStdString()));
        QVERIFY2(chart.error.empty(),chart.error.c_str());
        const auto symbols=HazardSymbols::load(std::filesystem::u8path(dataPath.toStdString()),ColorScheme::Day);
        const PointMarks marks(chart);
        std::vector<Vertex> reference;
        symbols.appendSymbol(reference,0,0,"CURENT01",96,90);
        QVERIFY(!reference.empty());
        int checked=0;
        for (const auto& g : chart.lookupFeatures) {
            const auto& info=chart.objects.at(g.objectIndex);
            if (info.objectClass!="TS_FEB" || (info.recordId!=27 && info.recordId!=79)) continue;
            const bool point=info.recordId==27;
            QCOMPARE(g.primitive,point ? 1 : 3);
            QCOMPARE(QString::fromStdString(std::string(info.attribute("CAT_TS"))),QStringLiteral("3"));
            for (bool alternative : {false,true}) {
                const auto table=point ? (alternative ? LookupTable::Paper : LookupTable::Simplified)
                                       : (alternative ? LookupTable::Symbolized : LookupTable::Plain);
                const auto* rule=symbols.rules().find(info,table);
                QVERIFY(rule);
                QCOMPARE(rule->rcid,point ? (alternative ? 30570 : 31318) : (alternative ? 32581 : 32240));
                DepthDisplaySettings display;
                display.simplifiedPoints=!alternative;
                display.symbolizedBoundaries=alternative;
                display.textGroups={31};
                const auto frame=marks.layout(camera(g.anchor),display,96,symbols);
                const auto mark=std::find_if(frame.begin(),frame.end(),[&](const auto& m) {
                    return m.graphics.objectIndex==g.objectIndex;
                });
                QVERIFY(mark!=frame.end());
                QVERIFY(mark->labels.empty());
                const auto& vertices=mark->graphics.vertices;
                QCOMPARE(vertices.size(),reference.size());
                for (std::size_t i=0;i<vertices.size();++i) {
                    QCOMPARE(vertices[i].dx,reference[i].dx);
                    QCOMPARE(vertices[i].dy,reference[i].dy);
                }
            }
            ++checked;
        }
        QCOMPARE(checked,2);
    }

    // RDOCAL 的默认行没有显式角度。RenderSY 仍按 ORIENT 旋转矢量；该属性也覆盖编码的字面角。
    void sourceSymbolOrientation()
    {
        const auto symbols=HazardSymbols::load(std::filesystem::u8path(dataPath.toStdString()),ColorScheme::Day);
        const auto plotted=[&](const FeatureInfo& info) {
            DayChart chart; chart.objects={info};
            ChartGeometry point; point.primitive=1; point.objectIndex=0;
            chart.lookupFeatures.push_back(point);
            auto marks=PointMarks(chart).layout(camera({0,0}),{},96,symbols);
            return marks.empty() ? std::vector<Vertex>{} : marks.front().graphics.vertices;
        };
        FeatureInfo call{"RDOCAL","",1};
        const auto original=plotted(call);
        QVERIFY(!original.empty() && original.front().u<0);
        call.attributes={{"ORIENT","90"}};
        const auto rotated=plotted(call);
        QCOMPARE(rotated.size(),original.size());
        for (std::size_t i=0;i<rotated.size();++i) {
            QVERIFY(std::abs(rotated[i].dx+original[i].dy)<.001);
            QVERIFY(std::abs(rotated[i].dy-original[i].dx)<.001);
        }
        FeatureInfo encoded{"NEWOBJ","",1,{{"SYMINS","SY(RCLDEF01,15)"},{"ORIENT","90"}}};
        const auto overrideAngle=plotted(encoded);
        QCOMPARE(overrideAngle.size(),rotated.size());
        for (std::size_t i=0;i<rotated.size();++i) {
            QCOMPARE(overrideAngle[i].dx,rotated[i].dx);
            QCOMPARE(overrideAngle[i].dy,rotated[i].dy);
        }
    }

    // 同一源记录的两个标深分别取自己的原始米数。英尺显示、干出高度、透明字边和关闭标深均走实际 GL。
    void soundingHitsUsePlottedPoint()
    {
        QSurfaceFormat format;
        const bool es=QOpenGLContext::openGLModuleType()==QOpenGLContext::LibGLES;
        format.setRenderableType(es ? QSurfaceFormat::OpenGLES : QSurfaceFormat::OpenGL);
        format.setVersion(3,es ? 0 : 3);
        if (!es) format.setProfile(QSurfaceFormat::CoreProfile);
        QOpenGLContext context;
        context.setFormat(format);
        if (!context.create() && QGuiApplication::platformName()=="offscreen" && !qEnvironmentVariableIsSet("ENC_EXPECT_GL_API"))
            QSKIP("无显示服务的宿主无法提供 GL 上下文");
        QOffscreenSurface surface;
        surface.setFormat(context.format());
        surface.create();
        QVERIFY(context.makeCurrent(&surface));
        QOpenGLFramebufferObject target(128,128);
        QVERIFY(target.isValid() && target.bind());

        Cell cell;
        cell.coverage={enc::Polygon{{{-1,-1},{1,-1},{1,1},{-1,1},{-1,-1}}, {}}};
        DayChart chart;
        chart.objects.push_back({"SOUNDG","",9});
        SoundingGroup group;
        group.objectIndex=0;
        group.points={{{-.00036,0},2.34},{{.00036,0},-1.27}};
        chart.soundings.push_back(group);
        ChartLayer layer(cell,chart);
        auto atlas=std::make_shared<SymbolAtlas>();
        atlas->width=40; atlas->height=8; atlas->rgba.assign(40*8*4,255);
        // 每个数字左、右各留一列透明像素，以区分字框与实际墨迹。
        for (int y=0;y<8;++y) for (int x=0;x<40;++x)
            if (x%4==0 || x%4==3) atlas->rgba[4*(y*40+x)+3]=0;
        auto font=std::make_shared<SoundingFont>();
        font->atlas=atlas;
        for (int i=0;i<10;++i) font->digits[i]={i*4,0,4,8};
        layer.setSoundingFontProvider([font](double,double) { return font; });
        std::string error;
        QVERIFY2(layer.initialize([&](const char* n){return context.getProcAddress(n);},context.isOpenGLES(),error),error.c_str());
        const auto symbols=std::make_shared<HazardSymbols>(HazardSymbols::load(std::filesystem::u8path(dataPath.toStdString()),ColorScheme::Day));
        DepthDisplaySettings settings;
        settings.depthUnit=DepthUnit::Feet;
        settings.showSoundings=true;
        settings.textGroups.clear();
        const auto view=camera({0,0});
        const std::array<int,4> clip{0,0,128,128};
        auto* gl=context.functions();
        gl->glViewport(0,0,128,128);
        gl->glClearColor(0,0,0,0);
        gl->glClear(GL_COLOR_BUFFER_BIT);
        QVERIFY2(layer.drawGraphics(view,clip,settings,ColorScheme::Day,96,symbols,{},error),error.c_str());
        const auto pixels=target.toImage();
        for (const auto& sample:group.points) {
            const int center=int(std::lround(64.+sample.position.lon/360.*view.worldPixels));
            int ink=0;
            for (int y=59;y<=67;++y) for (int x=center-4;x<=center+8;++x) {
                const auto hits=layer.featureHitsAt(x+.5,y+.5);
                if (qAlpha(pixels.pixel(x,y))==0) {
                    QVERIFY(hits.empty());
                    continue;
                }
                ++ink;
                QCOMPARE(hits.size(),std::size_t(1));
                QCOMPARE(hits.front().feature.recordId,9);
                QVERIFY(hits.front().soundingDepth.has_value());
                QCOMPARE(*hits.front().soundingDepth,sample.depth);
            }
            QVERIFY(ink>0);
        }
        settings.showSoundings=false;
        QVERIFY2(layer.drawGraphics(view,clip,settings,ColorScheme::Day,96,symbols,{},error),error.c_str());
        for (int y=56;y<=72;++y) for (int x=30;x<=98;++x) QVERIFY(layer.featureHitsAt(x+.5,y+.5).empty());
        layer.release();
    }

    // 使用扩大一倍的完整图集符号检查 GPU 绘制、字形请求及与墨迹一致的点选。
    void harborDrawAndPick()
    {
        const auto chart=readDayChart(std::filesystem::u8path(ENC_UPDATE_FIXTURE_DIR)/"US5BALBA.000");
        QVERIFY2(chart.error.empty(),chart.error.c_str());
        const auto wreck=std::find_if(chart.wrecks.begin(),chart.wrecks.end(),[&](const auto& w) {
            return chart.objects.at(w.objectIndex).recordId==352;
        });
        QVERIFY(wreck!=chart.wrecks.end());
        const HazardMarks marks(chart);
        const auto symbols=HazardSymbols::load(std::filesystem::u8path(dataPath.toStdString()),ColorScheme::Day);
        auto view=camera(wreck->position);
        DepthDisplaySettings settings; settings.safetyContour=10; settings.safetyDepth=10;
        // 图面阶段未绘的宿主文字不能被点选；本用例用小字形独立验证文字通路的隐显与边缘。
        const WreckLabelImage label{{2,1,{0,0,0,255,0,0,0,0}},48,0};
        auto layout=marks.layout(view,settings,192,symbols,&label);
        auto find=[&](const auto& m){return m.objectIndex==wreck->objectIndex;};
        const auto it=std::find_if(layout.begin(),layout.end(),find);
        QVERIFY(it!=layout.end());
        const auto& mark=*it;
        QVERIFY(uses(mark,symbols,"DANGER51") && uses(mark,symbols,"SOUNDS13") && uses(mark,symbols,"SOUNDS51"));
        QVERIFY(mark.wantsWreckLabel); QCOMPARE(mark.labelVertices.size(),std::size_t{6});
        QVERIFY(!mark.contains(112.5,64.5,symbols));
        QVERIFY(mark.contains(112.5,64.5,symbols,&label));
        QVERIFY(!mark.contains(113.5,64.5,symbols,&label));
        settings.textGroups.clear();
        const auto silent=marks.layout(view,settings,192,symbols,&label);
        const auto off=std::find_if(silent.begin(),silent.end(),find);
        QVERIFY(off!=silent.end() && !off->wantsWreckLabel && off->labelVertices.empty());

        QSurfaceFormat format;
        const bool es=QOpenGLContext::openGLModuleType()==QOpenGLContext::LibGLES;
        format.setRenderableType(es?QSurfaceFormat::OpenGLES:QSurfaceFormat::OpenGL);
        format.setVersion(3,es?0:3);
        if (!es) format.setProfile(QSurfaceFormat::CoreProfile);
        QOpenGLContext context; context.setFormat(format);
        const bool current=context.create();
        if (!current && QGuiApplication::platformName()=="offscreen" && !qEnvironmentVariableIsSet("ENC_EXPECT_GL_API"))
            QSKIP("无显示服务的宿主无法提供 GL 上下文");
        QVERIFY(current);
        const auto requested=qgetenv("ENC_EXPECT_GL_API");
        if (!requested.isEmpty()) QCOMPARE(context.isOpenGLES(),requested=="es");
        QOffscreenSurface surface; surface.setFormat(context.format()); surface.create();
        QVERIFY(context.makeCurrent(&surface));
        qInfo() << reinterpret_cast<const char*>(context.functions()->glGetString(GL_VERSION))
                << reinterpret_cast<const char*>(context.functions()->glGetString(GL_RENDERER));
        QOpenGLFramebufferObject target(128,128); QVERIFY(target.isValid() && target.bind());
        auto* gl=context.functions(); gl->glViewport(0,0,128,128); gl->glClearColor(0,0,0,0); gl->glClear(GL_COLOR_BUFFER_BIT);
        OverlayRenderer renderer; std::string error;
        QVERIFY2(renderer.initialize([&](const char* name){return context.getProcAddress(name);},context.isOpenGLES(),error),error.c_str());
        QVERIFY2(renderer.upload(mark.vertices,error,symbols.atlas()),error.c_str());
        Frame frame;
        frame.localToClip={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        frame.symbolToClip={2.f/128,-2.f/128}; frame.scissor={0,0,128,128};
        renderer.draw(frame);
        const auto image=target.toImage().convertToFormat(QImage::Format_RGBA8888);
        int ink=0,transparent=0;
        for (int y=0;y<image.height();++y) for(int x=0;x<image.width();++x) {
            const int alpha=image.pixelColor(x,y).alpha();
            if (alpha>8) { ++ink; QVERIFY(mark.contains(x+.5,y+.5,symbols)); }
            if (!mark.contains(x+.5,y+.5,symbols)) { ++transparent; QVERIFY(alpha<=1); }
        }
        QVERIFY(ink>300 && transparent>10000);
        renderer.release();
    }
};
QTEST_MAIN(NativeMarksTest)
#include "native_marks_test.moc"
