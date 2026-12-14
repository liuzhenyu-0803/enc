// 用独立 Windows 设备栅格与固定版图示检查可移植 HPGL 纹理，另检查灯组和扇区所用的同一图元。
#include <enc/gl/light_marks.h>
#include "../sdk/gl/light_parts.h"
#include "../sdk/qt/nav_flare.h"
#include "../sdk/qt/nav_symbols.h"
#include "../sdk/qt/day_portrayal.h"
#include <QPainter>
#include <QtTest>
#include <array>
#include <cmath>

namespace {
using namespace enc;
using namespace enc::gl;
// 在同一标位布置三个不同记录，验证相邻同灯质及同位扇区。
DayChart sample()
{
    DayChart chart;
    for(int i=0;i<3;++i) {
        FeatureInfo feature{"LIGHTS","",i+1,{{"COLOUR","3"},{"LITCHR","2"},{"SIGPER",i==2?"5":"4"}}};
        if(i==2) {feature.attributes.emplace_back("SECTR1","270");feature.attributes.emplace_back("SECTR2","0");}
        chart.objects.push_back(feature);
        chart.navPoints.push_back({{0,0},i,50000});
    }
    return chart;
}
}
// 单元级输入无需窗口；设备纹素对照只在既有参考图形实现所在的平台运行。
class NativeLightsTest final: public QObject {
    Q_OBJECT
private slots:
    // x86 wxWidgets 与原函数产生期望串。逐条核对 SY、CA 各参数和源 TX 文本、行号。
    void upstreamInstructions() {
        QFile file(QFINDTESTDATA("data/portrayal-reference/lights05-cases.tsv"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        file.readLine();
        DayChart chart;
        QList<QByteArray> expected;
        while (!file.atEnd()) {
            const auto line=file.readLine().trimmed().split('\t');
            QCOMPARE(line.size(),2);
            const auto fields=line[0].split(' ');
            FeatureInfo obj{"LIGHTS","",int(chart.objects.size())+1,{}};
            for (int i=2;i<fields.size();++i) {
                const int equals=fields[i].indexOf('=');
                QVERIFY(equals>0);
                obj.attributes.emplace_back(fields[i].left(equals).toStdString(),fields[i].mid(equals+1).toStdString());
            }
            chart.navPoints.push_back({{fields[0].toDouble(),fields[1].toDouble()},int(chart.objects.size())});
            chart.objects.push_back(std::move(obj));
            expected.push_back(line[1]);
        }
        QCOMPARE(expected.size(),376);
        const auto verify=[&](const DayChart& source) {
            LightSequence sequence;
            for (std::size_t i=0;i<source.navPoints.size();++i) {
                const auto& point=source.navPoints[i];
                const auto rule=evaluateOpenCpnLight(source.objects[point.objectIndex],point.position,sequence);
                const auto& g=rule.graphic;
                auto commands=expected[source.navPoints[i].objectIndex].split(';');
                QCOMPARE(commands.takeFirst(),QByteArray());
                auto shape=commands.takeFirst();
                QCOMPARE(g.symbol,shape.startsWith("SY("));
                if (g.symbol) {
                    shape.chop(1);
                    const auto args=shape.mid(3).split(',');
                    QCOMPARE(QByteArray::fromStdString(g.name),args[0]);
                    double bearing=args.size()>1 ? args[1].toDouble() : 0.;
                    const auto orient=source.objects[point.objectIndex].attribute("ORIENT");
                    if (!orient.empty()) {
                        bearing=std::stof(std::string(orient))+180.f;
                        if (bearing>360) bearing-=360.;
                    }
                    QCOMPARE(g.bearing,bearing);
                } else {
                    const auto args=shape.mid(3).split(',');
                    QCOMPARE(args.size(),8);
                    QCOMPARE(QByteArray::fromStdString(g.name),args[2]);
                    QCOMPARE(g.faint,args[3].toInt()==1);
                    QCOMPARE(g.start,args[4].toDouble()); QCOMPARE(g.end,args[5].toDouble());
                    QCOMPARE(g.radiusMm,args[6].toDouble()); QCOMPARE(g.legsMm,args[7].toDouble());
                }
                if (commands.empty()) {
                    QCOMPARE(rule.row,-1);
                } else {
                    const auto text="TX('"+QByteArray::fromStdString(rule.text)+"',3,2,3,'15110',2,"+
                        QByteArray::number(rule.row)+",CHBLK,23)";
                    QCOMPARE(text,commands.front());
                }
            }
        };
        verify(chart);
    }
    // 精确端点须跨过原始或反向方位的北点，也须保留两端在 CA 中舍入相同的短弧。
    void sectorLimits() {
        LightSequence sequence;
        const auto light=[&](const char* first,const char* last,const char* colour,const char* vis="") {
            FeatureInfo f{"LIGHTS","",1,{{"SECTR1",first},{"SECTR2",last},{"COLOUR",colour},{"LITVIS",vis}}};
            return evaluateLight(f,{},sequence).graphic;
        };
        const auto north=light("359.98","0.02","3");
        QCOMPARE(north.start,179.98); QCOMPARE(north.end,180.02);
        QVERIFY(std::abs(north.sweep()-.04)<1.e-10);
        const auto wrap=light("179.99","180.02","1,4");
        QCOMPARE(wrap.start,359.99);
        QVERIFY(std::abs(wrap.sweep()-.03)<1.e-10);
        const auto regular=light("350.74","20.36","1");
        QCOMPARE(regular.start,170.74); QCOMPARE(regular.end,200.36);
        const auto faint=light("0","0.5","3","1,7");
        QVERIFY(faint.faint && faint.name=="CHBRN");
        QVERIFY(light("0","0.5","11").name=="LITYW");
        QVERIFY(light("0","0.5","9").name=="CHMGD");
        for (const auto& g:{light("0","360","3"),light("110","110","3"),light("360","0","3")}) {
            QVERIFY(!g.symbol && g.name=="LITRD");
            QCOMPARE(g.sweep(),360.); QCOMPARE(g.legsMm,0.); QCOMPARE(g.radiusMm,11.);
        }
        QVERIFY(light("","","4").flare);
        QVERIFY(light("270","","4").flare);
    }

    // Curtis Bay 五段真实扇界在两种屏幕上同径拼接，白光和两侧红绿光都不会被扇腿覆盖。
    void curtisBaySectors() {
        const auto symbols=HazardSymbols::load(ENC_S52_TEST_DATA_DIR,ColorScheme::Day);
        const char* limits[]={"266.8","267.6","268.3","268.7","269.4","270.2"};
        const char* colours[]={"3","1,3","1","1,4","4"};
        const char* expected[]={"LITRD","LITRD","LITYW","LITGN","LITGN"};
        DayChart chart;
        for (int i=0;i<5;++i) {
            chart.objects.push_back({"LIGHTS","",i+1,{{"COLOUR",colours[i]},{"SECTR1",limits[i]},{"SECTR2",limits[i+1]}}});
            chart.navPoints.push_back({{0,0},i,29999});
        }
        chart.objects.push_back({"LIGHTS","",6,{{"COLOUR","1"},{"LITCHR","2"}}});
        chart.navPoints.push_back({{0,0},5,29999});
        LightMarks marks(chart);
        DepthDisplaySettings settings;
        for (double dpi:{420.,359.646}) {
            const double density=dpi/25.4,width=dpi==420. ? 1080. : 1600.;
            settings.displayWidthMm=width/density;
            const auto out=marks.layout({.5,.5,36000000.,width,1200.,6500.},settings,dpi,symbols);
            QCOMPARE(out.size(),std::size_t(6));
            QVERIFY(marks.ruleForObject(5)->graphic.flare);
            for (const auto& mark:out) {
                const int i=mark.graphics.objectIndex;
                if (i==5) continue;
                const auto& g=marks.ruleForObject(i)->graphic;
                QVERIFY(!g.symbol && g.name==expected[i]);
                QCOMPARE(g.start,QString::fromLatin1(limits[i]).toDouble()-180.);
                QCOMPARE(g.end,QString::fromLatin1(limits[i+1]).toDouble()-180.);
                const auto a=lights::layoutLightArc(g,density,settings.displayWidthMm,36000000.,29999);
                QCOMPARE(a.radius,std::min(width/10.,10.*density));
                const auto& vertices=mark.graphics.vertices;
                QVERIFY(vertices.size()>12);
                QCOMPARE(vertices[6].v,float(a.radius));
                QCOMPARE(vertices[6].dashPeriod,float(g.start*std::acos(-1.)/180.));
                QCOMPARE(vertices[6].dashFraction,float(g.end*std::acos(-1.)/180.));
                for (std::size_t j=12;j+1<vertices.size();j+=6) {
                    const auto r=[](const Vertex& v) { return std::hypot(v.dx,v.dy); };
                    QVERIFY(r(vertices[j])>a.radius+a.border*.5 || r(vertices[j+1])<a.radius-a.border*.5);
                }
            }
        }
    }
    // 跨北扇区与相邻扇区可以同径，内嵌扇区外移。切换 SCAMIN 后重新分组不得累计偏移。
    void overlappingSectors() {
        const auto symbols=HazardSymbols::load(ENC_S52_TEST_DATA_DIR,ColorScheme::Day);
        DayChart chart;
        chart.objects={
            {"LIGHTS","",1,{{"SECTR1","179.9"},{"SECTR2","180.3"},{"COLOUR","1"}}},
            {"LIGHTS","",2,{{"SECTR1","170"},{"SECTR2","190"},{"COLOUR","3"}}},
            {"LIGHTS","",3,{{"SECTR1","190"},{"SECTR2","220"},{"COLOUR","4"},{"VALNMR","18"}}}};
        chart.navPoints={{{0,0},0,8000},{{0,0},1,50000},{{0,0},2,0}};
        LightMarks marks(chart);
        DepthDisplaySettings settings;
        settings.visibility.useScamin=true;
        const auto radius=[&](int i) {
            const auto& g=marks.ruleForObject(i)->graphic;
            return lights::layoutLightArc(g,16.,65.5,1000.,chart.navPoints.at(i).scaleMinimum).radius;
        };
        for (const int scale:{5000,30000,5000}) {
            marks.prepareVisible(0.,1.,-1.,1.,1000.,scale,settings,symbols.rules(),{});
            QVERIFY(marks.ruleForObject(1) && marks.ruleForObject(2));
            QCOMPARE(radius(1),radius(2));
            if (scale==5000) {
                QVERIFY(marks.ruleForObject(0));
                QCOMPARE(marks.maxArcRadiusMm(),20.);
                QCOMPARE(radius(0),6.55*16.);
                QCOMPARE(radius(1),radius(0)*.75);
            } else {
                QCOMPARE(marks.maxArcRadiusMm(),15.);
                QCOMPARE(radius(1),6.55*16.);
            }
        }
    }

    // 三盏真正的全周灯即使同位且小屏限幅，也保持各自的色带和共同的物理比例。
    void concentricCircles() {
        const auto symbols=HazardSymbols::load(ENC_S52_TEST_DATA_DIR,ColorScheme::Day);
        DayChart chart;
        for (const auto* colour:{"4","3","1"}) {
            const int i=int(chart.objects.size());
            chart.objects.push_back({"LIGHTS","",i+1,{{"COLOUR",colour},{"VALNMR","10"}}});
            chart.navPoints.push_back({{0,0},i,0});
        }
        LightMarks marks(chart);
        marks.prepareVisible(0.,1.,-1.,1.,1000.,5000.,{},symbols.rules(),{});
        for (const auto width:{65.5,113.,312.}) {
            double last=0;
            for (int i=0;i<3;++i) {
                QVERIFY(marks.ruleForObject(i));
                const auto& g=marks.ruleForObject(i)->graphic;
                const auto a=lights::layoutLightArc(g,16.,width,1000.,0);
                QCOMPARE(a.sweep,360.); QCOMPARE(a.legs,0.);
                QCOMPARE(a.radius,std::min(width/10.,20.)*16.*.5*g.radiusMm/g.groupRadiusMm);
                QVERIFY(a.radius-last>a.border);
                last=a.radius;
                const auto box=lightGraphicBounds(g,nullptr,1000.,0,16.,width);
                QVERIFY(box); QCOMPARE(box->right,a.radius);
            }
        }
    }
    // A、C 的点位和灯色相同，源序中间的 B 在远处。预期来自独立原函数的实际调用次序。
    void firstVisibleOrder() {
        const auto symbols=HazardSymbols::load(ENC_S52_TEST_DATA_DIR,ColorScheme::Day);
        const auto fixture=QFINDTESTDATA("data/portrayal-reference/lights05-history.tsv");
        QFile input(fixture);
        QVERIFY(input.open(QIODevice::ReadOnly)); input.readLine();
        QMap<QByteArray,QList<QByteArray>> references;
        while (!input.atEnd()) {
            const auto row=input.readLine().trimmed().split('\t');
            QCOMPARE(row.size(),3);
            references[row[0]].push_back(row[2]);
        }
        DayChart chart;
        for (int i=0;i<3;++i) {
            chart.objects.push_back({"LIGHTS","",i+1,{{"COLOUR",i==1?"4":"3"}}});
            chart.navPoints.push_back({{10.,i==1?20.:10.},i,100000});
        }
        const auto y=[](double latitude) {
            return .5-std::asinh(std::tan(latitude*std::acos(-1.)/180.))/(2*std::acos(-1.));
        };
        const ChartBaseView nearA{.5+10./360.,y(10.),50000.,200.,200.,1000.};
        auto nearB=nearA,wide=nearA; nearB.centerY=y(20.); wide.centerY=(y(10.)+y(20.))*.5;wide.height=2000.;
        DepthDisplaySettings settings;
        const auto observe=[&](LightMarks& layer,const ChartBaseView& camera) {
            QMap<int,QByteArray> result;
            for (const auto& mark:layer.layout(camera,settings,96.,symbols)) {
                const int i=mark.graphics.objectIndex;
                QByteArray command=i==1?";SY(LIGHTS12,135)":";SY(LIGHTS11,135)";
                if (!mark.labels.empty()) {
                    const auto& label=mark.labels.front();
                    command+=";TX('"+QByteArray::fromStdString(label.text)+"',3,2,3,'15110',2,"+
                             QByteArray::number(label.yOffset)+",CHBLK,23)";
                }
                result[i]=command;
            }
            return result;
        };
        std::reverse(chart.navPoints.begin(),chart.navPoints.end()); // 存储顺序不同于 FID 顺序。
        LightMarks panned(chart);
        auto first=observe(panned,nearA);
        QCOMPARE(first.size(),2);
        QCOMPARE(first[0],references["pan"][0]); QCOMPARE(first[2],references["pan"][1]);
        QCOMPARE(observe(panned,nearA),first);
        QCOMPARE(observe(panned,nearB)[1],references["pan"][2]);
        QCOMPARE(observe(panned,wide)[2],references["pan"][1]);
        LightMarks overview(chart);
        const auto together=observe(overview,wide);
        QCOMPARE(together.size(),3);
        for (int i=0;i<3;++i) QCOMPARE(together[i],references["wide"][i]);
        QCOMPARE(observe(overview,nearA)[2],together[2]);

        LightMarks toggled(chart);
        const auto initial=observe(toggled,nearA);
        QCOMPARE(initial[0],references["redisplay"][0]); QCOMPARE(initial[2],references["redisplay"][1]);
        settings.declutterText=true; // 源显示库状态哈希改变，缓存失效，上一盏灯仍保留。
        const auto after=observe(toggled,nearA);
        QCOMPARE(after[0],references["redisplay"][2]); QCOMPARE(after[2],references["redisplay"][3]);

        auto host=std::make_shared<LightSequence>();
        auto cellA=std::make_shared<LightRulesCache>(host);
        auto cellC=std::make_shared<LightRulesCache>(host);
        auto single=chart; single.navPoints={chart.navPoints.back()};
        LightMarks a(single,cellA),aClipped(single,cellA),c(single,cellC),independent(single);
        QCOMPARE(observe(a,nearA)[0],references["shared"][0]);
        QCOMPARE(observe(aClipped,nearA)[0],references["shared"][0]);
        QCOMPARE(observe(c,nearA)[0],references["shared"][1]);
        QCOMPARE(observe(independent,nearA)[0],references["shared"][0]);
    }

    // x86 原版逐帧记录真实 BBObj 四边、有效标志、是否进入 CS；包括仅文字伸入和连续两次缩放。
    void upstreamBoundsHistory() {
        const auto symbols=HazardSymbols::load(ENC_S52_TEST_DATA_DIR,ColorScheme::Day);
        QFile input(QFINDTESTDATA("data/portrayal-reference/lights05-bounds.tsv"));
        QVERIFY(input.open(QIODevice::ReadOnly));
        input.readLine();
        QByteArray previous;
        std::shared_ptr<LightRulesCache> cache;
        std::unique_ptr<LightMarks> lights;
        const auto lat=[](double y){return std::atan(std::sinh((.5-y)*2.*std::acos(-1.)))*180./std::acos(-1.);};
        int count=0;
        while (!input.atEnd()) {
            auto line=input.readLine(); while (line.endsWith('\n') || line.endsWith('\r')) line.chop(1);
            const auto fields=line.split('\t');
            QCOMPARE(fields.size(),12);
            const auto shape=fields[0];
            if (shape!=previous) {
                DayChart chart;
                FeatureInfo light{"LIGHTS","",1,{{"COLOUR","3"},{"LITCHR","2"}}};
                if (shape=="sector" || shape=="dateline") {light.attributes.emplace_back("SECTR1","0");light.attributes.emplace_back("SECTR2","90");}
                if (shape=="raster") light.attributes.emplace_back("CATLIT","9");
                if (shape=="vector") light.attributes.emplace_back("CATLIT","8");
                chart.objects.push_back(light);
                chart.navPoints.push_back({{shape=="dateline"?179.7:10.,0},0,100000});
                cache=std::make_shared<LightRulesCache>();
                lights=std::make_unique<LightMarks>(chart,cache);
                previous=shape;
            }
            DepthDisplaySettings settings;
            settings.displayPixelsPerMm=4.; settings.displayWidthMm=300.;
            settings.declutterText=fields[4].toInt(); settings.showLightDescriptions=shape!="flare";
            const double center=fields[1].toDouble(),width=fields[2].toDouble(),pixels=fields[3].toDouble();
            const ChartBaseView camera{.5+center/360.,.5,pixels,width,200,1000};
            bool eligible=false;
            lights->prepareVisible(center,width*360./pixels,lat(.5+100./pixels),lat(.5-100./pixels),pixels,1000,
                settings,symbols.rules(),[&](const LightRule&,GeoPoint,int,int)->LightDrawnBounds{
                    eligible=true; return {};
                });
            QCOMPARE(int(eligible),fields[5].toInt());
            lights->layout(camera,settings,96.,symbols,[](const ChartTextRequest&,ColorScheme,double){
                auto glyph=std::make_shared<WreckLabelImage>();
                glyph->left=8;glyph->top=-14;glyph->collisionWidth=90;glyph->collisionHeight=14;
                return glyph;
            });
            const auto* rule=lights->ruleForObject(0);
            QCOMPARE(rule!=nullptr,!fields[11].isEmpty());
            if (rule) QCOMPARE(rule->row>=0,fields[11].contains(";TX("));
            const auto found=cache->drawnBounds.find(0);
            const auto& b=found==cache->drawnBounds.end()?cache->initial:found->second;
            QCOMPARE(int(b.valid),fields[6].toInt());
            const std::array<double,4> edges={b.west,b.south,b.east,b.north};
            for (int k=0;k<4;++k)
                QVERIFY2(std::abs(edges[k]-fields[7+k].toDouble())<1e-9,
                         qPrintable(QString("%1 edge %2 recorded %3").arg(QString::fromLatin1(line)).arg(k).arg(edges[k],0,'g',12)));
            ++count;
        }
        QCOMPARE(count,30);
    }

    // 正常 Qt 绘制也共享首次可见索引；原函数轨迹由上一项独立原版对照给出。
    void qtFirstVisibleOrder() {
        DayChart chart;
        for (int i=0;i<3;++i) {
            chart.objects.push_back({"LIGHTS","",i+1,{{"COLOUR",i==1?"4":"3"}}});
            chart.navPoints.push_back({{10.,i==1?20.:10.},i,100000});
        }
        QImage image(400,800,QImage::Format_ARGB32_Premultiplied);
        QPainterPath coverage; coverage.addRect(0,-30,20,30);
        DepthDisplaySettings settings;
        const auto paint=[&](enc::qt::DayPortrayal& layer,const QRectF& view,enc::qt::ChartPass pass) {
            QPainter painter(&image);
            painter.scale(image.width()/view.width(),image.height()/view.height());
            painter.translate(-view.left(),-view.top());
            return layer.paint(painter,coverage,view,settings,1000,ColorScheme::Day,{},true,pass);
        };
        const QRectF narrow(9,-11,2,2),wide(4,-22,12,14);
        enc::qt::DayPortrayal panned(chart,10),overview(chart,10);
        paint(panned,narrow,enc::qt::ChartPass::Graphics);
        QCOMPARE(paint(panned,narrow,enc::qt::ChartPass::Text),std::size_t(1));
        QCOMPARE(paint(panned,wide,enc::qt::ChartPass::Text),std::size_t(2));
        QCOMPARE(paint(overview,wide,enc::qt::ChartPass::Text),std::size_t(3));
        QCOMPARE(paint(overview,narrow,enc::qt::ChartPass::Text),std::size_t(2));
        settings.showLightDescriptions=false;
        QCOMPARE(paint(overview,narrow,enc::qt::ChartPass::Text),std::size_t(0));
    }

    void layout() {
        const auto symbols=HazardSymbols::load(ENC_S52_TEST_DATA_DIR,ColorScheme::Day);
        LightMarks marks(sample());
        DepthDisplaySettings settings;
        settings.displayPixelsPerMm=3072./312.;settings.showLightDescriptions=true;
        ChartBaseView view{.5,.5,36000000.,2122.,1203.,6500.};
        const auto out=marks.layout(view,settings,192.,symbols);
        QCOMPARE(int(out.size()),3);
        QVERIFY(out[0].graphicsAtlas && out[0].graphicsAtlas==out[1].graphicsAtlas);
        QCOMPARE(out[0].graphicsAtlas->width,128);QCOMPARE(out[0].graphicsAtlas->height,256);
        QCOMPARE(int(out[0].labels.size()),1);QCOMPARE(QString::fromStdString(out[0].labels[0].text),QString("Fl R 4s"));
        QVERIFY(out[1].labels.empty());QCOMPARE(out[2].labels.front().yOffset,1);
        QCOMPARE(QString::fromStdString(out[2].labels.front().text),QString("Fl 5s"));
        QVERIFY(!out[2].graphicsAtlas && out[2].graphics.vertices.front().u<-1.5f);
        // 窄窗口仍受同一显示器标定，真正的小屏按浮点毫米限幅。
        view.width=700;settings.displayWidthMm=312.;
        const auto desktop=marks.layout(view,settings,192.,symbols).back().graphics.vertices.front();
        QCOMPARE(desktop.v,out[2].graphics.vertices.front().v);
        settings.displayWidthMm=73.;
        const auto mobile=marks.layout(view,settings,192.,symbols).back().graphics.vertices.front();
        QCOMPARE(mobile.v,float(7.3*settings.displayPixelsPerMm));
        settings.showLightDescriptions=false;
        for(const auto& mark:marks.layout(view,settings,192.,symbols)) QVERIFY(mark.labels.empty());
        view.centerX=.6;QVERIFY(marks.layout(view,settings,192.,symbols).empty());
    }
    // UOC 12.8.6.6 允许无关联航线和扇界的莫尔灯使用不同 ORIENT；5.14.2 GL 以首次方位构建纹理。
    void firstVectorBearingPerHost() {
        const auto symbols=HazardSymbols::load(ENC_S52_TEST_DATA_DIR,ColorScheme::Day);
        DayChart chart;
        for (int i=0;i<2;++i) {
            chart.objects.push_back({"LIGHTS","",i+1,{{"CATLIT","16"},{"COLOUR","3"},{"LITCHR","1"},
                                    {"VALNMR","5"},{"ORIENT",i?"60":"20"}}});
            chart.navPoints.push_back({{i*.002,i*.001},i,50000});
        }
        const ChartBaseView view{.5,.5,36000000.,1200.,800.,6500.};
        DepthDisplaySettings settings;
        settings.displayPixelsPerMm=8;
        const auto compare=[&](LightMarks& layer,double angle) {
            const auto marks=layer.layout(view,settings,192,symbols);
            QCOMPARE(marks.size(),std::size_t(2));
            const auto expected=lights::flare(symbols,"LIGHTS11",8,angle);
            QVERIFY(expected);
            for (const auto& m:marks) QVERIFY(m.graphicsAtlas==expected);
        };
        auto host=std::make_shared<LightSequence>();
        LightMarks first(chart,std::make_shared<LightRulesCache>(host));
        first.prepareVisible(0,1,-1,1,view.worldPixels,view.scaleDenominator,settings,symbols.rules(),
                             [](const LightRule&,GeoPoint,int,int){return LightDrawnBounds{};});
        QVERIFY(first.ruleForObject(1)); // 命中/度量已计算每个灯的规则。
        QVERIFY(host->glLightBearings.empty()); // 未提交 GL，不能占用首次方向。
        compare(first,200); // 第一个源要素的纬度更低，空间索引会先遇到第二个要素。
        const auto* second=first.ruleForObject(1);
        QVERIFY(second); QCOMPARE(second->graphic.bearing,240.); // 原始规则与软件绘制保留各自角度。
        chart.objects[0].sourceOrder=2; chart.objects[1].sourceOrder=1;
        LightMarks secondHost(chart);
        compare(secondHost,240);
        compare(first,200);
    }
    void flarePixels() {
#ifdef Q_OS_WIN
        for (const auto scheme:{ColorScheme::Day,ColorScheme::Dusk,ColorScheme::Night}) {
            const auto symbols=HazardSymbols::load(ENC_S52_TEST_DATA_DIR,scheme);
            for(const auto name:{"LIGHTS11","LIGHTS12","LIGHTS13","LITDEF11"}) {
                enc::qt::NavSymbol old;
                old.flareName=QString::fromLatin1(name);old.flareBearing=135;
                for(const double density:{96./25.4,192./25.4,3072./312.,12.,16.,21.,26.,31.}) {
                    const auto expected=enc::qt::lightFlareTexture(old,density,scheme).image.convertToFormat(QImage::Format_RGBA8888);
                    const auto actual=lights::flare(symbols,name,density,135);
                    QVERIFY(actual && !expected.isNull());
                    QCOMPARE(actual->width,expected.width());QCOMPARE(actual->height,expected.height());
                    int differences=0;
                    for(int y=0;y<actual->height;++y)
                        for(int x=0;x<actual->width;++x) {
                            const auto p=actual->rgba.data()+(y*actual->width+x)*4;
                            const auto* q=expected.constScanLine(y)+x*4;
                            if(!std::equal(p,p+4,q)) ++differences;
                        }
                    QVERIFY2(differences==0,qPrintable(QString("%1 %2 px/mm: %3 texels").arg(name).arg(density).arg(differences)));
                }
            }
        }
#endif
    }
};
QTEST_MAIN(NativeLightsTest)
#include "native_lights_test.moc"
