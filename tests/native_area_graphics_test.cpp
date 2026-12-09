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

    // 同一岸工的左右两段具有不同 QUAPOS。低质量线型只改变该段，普通段仍是一条实线。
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
        QCOMPARE(mixed[0],2); QVERIFY(mixed[1]>ordinary[1]);
        QVERIFY(inverted[0]>ordinary[0]); QCOMPARE(inverted[1],2);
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
