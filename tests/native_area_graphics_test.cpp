// 用既有 Qt 离屏图案和实际 XML 独立核对无 Qt SDK 的颜色、HPGL 列表及纹理像素。
#include <enc/gl/area_graphics.h>
#include "../sdk/gl/geometry_marks.h"
#include "../sdk/qt/gl_area_pattern.h"
#include <QFile>
#include <QtTest>
#include <cmath>
#include <cstring>

namespace {
using namespace enc::qt::lookup;
// 从原文件经桌面解析器读取具名图形，不经过新实现。
QHash<QString,Graphic> graphics(bool patterns) {
    QFile file(QStringLiteral(ENC_S52_TEST_DATA_DIR "/chartsymbols.xml"));
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot open chart XML");
    QXmlStreamReader xml(&file);
    QHash<QString,Graphic> result;
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement() || xml.name()!=(patterns?"pattern":"line-style")) continue;
        Graphic g;
        const QString name=readGraphic(xml,g);result.insert(name,g);
    }
    return result;
}
// 独立读取三通道整数，并核验每个输入的色名和对应通道。
Palette palette(enc::ColorScheme scheme,const enc::gl::AreaGraphics& resources) {
    QFile file(QStringLiteral(ENC_S52_TEST_DATA_DIR "/chartsymbols.xml"));file.open(QIODevice::ReadOnly);
    QXmlStreamReader xml(&file);
    const QString name=scheme==enc::ColorScheme::Day?"DAY_BRIGHT":scheme==enc::ColorScheme::Dusk?"DUSK":"NIGHT";
    Palette p;bool selected=false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isEndElement() && xml.name()=="color-table") selected=false;
        if (!xml.isStartElement()) continue;
        const auto a=xml.attributes();
        if (xml.name()=="color-table") selected=a.value("name")==name;
        else if (selected && xml.name()=="graphics-file")
            p.atlas=QImage(QStringLiteral(ENC_S52_TEST_DATA_DIR "/")+a.value("name").toString());
        else if (selected && xml.name()=="color") {
            const QString key=a.value("name").toString();
            QColor rgb(a.value("r").toInt(),a.value("g").toInt(),a.value("b").toInt());
            const auto candidate=resources.color(key.toStdString());
            if (!candidate || QColor(candidate->at(0),candidate->at(1),candidate->at(2))!=rgb)
                throw std::runtime_error("Color mismatch: "+key.toStdString());
            p.colors.insert(key,rgb);
        }
    }
    return p;
}
}

class NativeAreaGraphicsTest final:public QObject {
    Q_OBJECT
private slots:
    // TSEZNE 的两个原始表行均为 AC(TRFCF,3)。OpenCPN 以 RGB/256 和 alpha=1 提交整片三角形。
    void trafficSeparationZoneFill() {
        using namespace enc;
        using namespace enc::gl;
        const Polygon extent{{{-1,-.1},{1,-.1},{1,.1},{-1,.1},{-1,-.1}},{}};
        Cell cell; cell.coverage={extent};
        DayChart chart;
        chart.objects.push_back({"TSEZNE"});
        ChartGeometry g; g.objectIndex=0; g.primitive=3; g.areas={extent};
        chart.lookupFeatures.push_back(g);
        const ChartBase base(cell,chart);
        const GeometryMarks marks(chart);
        for (const auto scheme : {ColorScheme::Day,ColorScheme::Dusk,ColorScheme::Night}) {
            const auto symbols=HazardSymbols::load(ENC_S52_TEST_DATA_DIR,scheme);
            const auto rgb=scheme==ColorScheme::Day ? QColor(210,165,232) :
                           scheme==ColorScheme::Dusk ? QColor(58,20,57) : QColor(52,18,52);
            for (bool symbolized : {false,true}) {
                DepthDisplaySettings settings; settings.symbolizedBoundaries=symbolized;
                ChartBaseMesh mesh;
                marks.append(mesh,base,{.5,.5,72000,660,100,12000},settings,96,symbols,{},false);
                QCOMPARE(mesh.ranges.size(),std::size_t(1));
                QVERIFY(mesh.ranges.front().fill && !mesh.ranges.front().texture);
                QVERIFY(!mesh.vertices.empty());
                for (const auto& v : mesh.vertices) {
                    QCOMPARE(qRound(v.r*255),rgb.red());
                    QCOMPARE(qRound(v.g*255),rgb.green());
                    QCOMPARE(qRound(v.b*255),rgb.blue());
                    QCOMPARE(v.a,1.f);
                }
            }
        }
    }

    // 两张面表都应按元对象开关给出 HODATA01，编图尺度属性本身不会生成填充。
    void dataCoverageEdges() {
        using namespace enc;
        using namespace enc::gl;
        Cell cell;
        cell.coverage={Polygon{{{-2,-1},{2,-1},{2,1},{-2,1},{-2,-1}},{}}};
        const auto styles=HazardSymbols::load(ENC_S52_TEST_DATA_DIR,ColorScheme::Day);
        for (const auto* kind:{"M_CSCL","M_COVR"}) {
            DayChart chart;
            chart.objects.push_back({kind,"",1,{{"CSCALE","3000"},{"CATCOV","1"}}});
            ChartGeometry g;
            g.objectIndex=0;
            g.primitive=3;
            g.areas={Polygon{{{-1,-.1},{1,-.1},{1,.1},{-1,.1},{-1,-.1}},{}}};
            chart.lookupFeatures.push_back(g);
            const ChartBase base(cell,chart);
            const GeometryMarks marks(chart);
            for (bool symbolized:{false,true}) for (bool show:{false,true}) {
                DepthDisplaySettings settings;
                settings.symbolizedBoundaries=symbolized;
                settings.showMeta=show;
                ChartBaseMesh mesh;
                marks.append(mesh,base,{.5,.5,72000,660,100,12000},settings,96,styles,{},false);
                QCOMPARE(!mesh.strokes.empty(),show);
            }
        }
    }

    // SENC 只将单点的空间质量写为对象属性；两条岸工边即使精度不同也沿用相同对象线型。
    void mixedEdgeQuality() {
        using namespace enc;
        using namespace enc::gl;
        Cell cell;
        cell.coverage={Polygon{{{-2,-1},{2,-1},{2,1},{-2,1},{-2,-1}},{}}};
        DayChart chart;
        chart.objects.push_back({"SLCONS","",1});
        ChartGeometry g;
        g.objectIndex=0; g.primitive=2; g.separateBoundary=true;
        g.visibleEdges={Ring{{-1.6,0},{-.1,0}},Ring{{.1,0},{1.6,0}}};
        g.lines=g.visibleEdges;
        chart.lookupFeatures.push_back(g);
        const auto styles=HazardSymbols::load(ENC_S52_TEST_DATA_DIR,ColorScheme::Day);
        const auto strokes=[&](int west,int east) {
            chart.lookupFeatures[0].visibleEdgeQualities={west,east};
            const ChartBase base(cell,chart);
            GeometryMarks marks(chart);
            ChartBaseMesh mesh;
            marks.append(mesh,base,{.5,.5,72000,660,100,12000},{},96,styles,{},false);
            std::array<int,2> vertices{};
            for (const auto& p:mesh.strokes) ++vertices[p.x<330?0:1];
            return vertices;
        };
        const auto ordinary=strokes(0,0),mixed=strokes(0,4),inverted=strokes(4,0);
        QCOMPARE(ordinary[0],2); QCOMPARE(ordinary[1],2);
        QVERIFY(mixed==ordinary);
        QVERIFY(inverted==ordinary);
    }

    void linesAndTiles() {
        const auto patterns=graphics(true),lines=graphics(false);
        QCOMPARE(patterns.size(),30);QCOMPARE(lines.size(),57);
        const auto directory=std::filesystem::path(ENC_S52_TEST_DATA_DIR);
        for (auto scheme:{enc::ColorScheme::Day,enc::ColorScheme::Dusk,enc::ColorScheme::Night}) {
            enc::gl::AreaGraphics resources(directory,scheme);
            const auto p=palette(scheme,resources);
            QVERIFY(!p.colors.isEmpty());QVERIFY(!p.atlas.isNull());
            const auto rgba=p.atlas.convertToFormat(QImage::Format_RGBA8888);
            enc::gl::SymbolAtlas atlas;
            atlas.width=rgba.width();atlas.height=rgba.height();
            atlas.rgba.assign(rgba.constBits(),rgba.constBits()+rgba.sizeInBytes());
            QVERIFY(!resources.color("UNKNOWN"));
            for (auto it=lines.cbegin();it!=lines.cend();++it) {
                const auto native=resources.line(it.key().toStdString());
                QVERIFY2(native,qPrintable(it.key()));QVERIFY(!native->ink.empty());
                QVERIFY(std::abs(native->periodMm-it->bounds.right())<1.e-8);
                if (it.key()=="MARSYS51") {
                    QCOMPARE(native->ink.size(),std::size_t(it->ink.size()));
                    for (int i=0;i<it->ink.size();++i) {
                        const auto x=native->ink[i].boundaryMarkX,y=it->ink[i].boundaryMarkX;
                        QCOMPARE(bool(x),bool(y));
                        if (x) QVERIFY(std::abs(*x-*y)<.002);
                    }
                }
            }
            int mismatches=0;
            for (float density:{3.78f,3072.f/312,12.f}) for(auto it=patterns.cbegin();it!=patterns.cend();++it) {
                const auto native=resources.tile(it.key().toStdString(),density,atlas);
                QVERIFY2(bool(native),qPrintable(it.key()));QVERIFY(native->repeat && native->nearest);
                const auto qt=glPatternTile(*it,p,density).convertToFormat(QImage::Format_RGBA8888);
                QCOMPARE(QSize(native->width,native->height),qt.size());
                int diff=0;
                for(int y=0;y<qt.height();++y) for(int x=0;x<qt.width();++x)
                    if (std::memcmp(qt.constScanLine(y)+4*x,native->rgba.data()+(std::size_t(y)*native->width+x)*4,4)) ++diff;
                if (diff) {
                    ++mismatches;
                    if (scheme==enc::ColorScheme::Day) qInfo()<<it.key()<<density<<diff;
                }
            }
            QCOMPARE(mismatches,0);
        }
    }
};
QTEST_MAIN(NativeAreaGraphicsTest)
#include "native_area_graphics_test.moc"
