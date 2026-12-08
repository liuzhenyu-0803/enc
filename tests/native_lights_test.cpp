// 用独立 Windows 设备栅格与固定版图示检查可移植 HPGL 纹理，另检查灯组和扇区所用的同一图元。
#include <enc/gl/light_marks.h>
#include "../sdk/gl/light_parts.h"
#include "../sdk/qt/nav_flare.h"
#include "../sdk/qt/nav_symbols.h"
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
        // 窄窗口仍受同一显示器标定；在真正的小屏上用整毫米限幅。
        view.width=700;settings.displayWidthMm=312.;
        const auto desktop=marks.layout(view,settings,192.,symbols).back().graphics.vertices.front();
        QCOMPARE(desktop.v,out[2].graphics.vertices.front().v);
        settings.displayWidthMm=73.;
        const auto mobile=marks.layout(view,settings,192.,symbols).back().graphics.vertices.front();
        QCOMPARE(mobile.v,float(7*settings.displayPixelsPerMm));
        settings.showLightDescriptions=false;
        for(const auto& mark:marks.layout(view,settings,192.,symbols)) QVERIFY(mark.labels.empty());
        view.centerX=.6;QVERIFY(marks.layout(view,settings,192.,symbols).empty());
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
