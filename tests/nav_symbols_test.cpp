// 对照真实灯质、三套色表和已知标位，检查符号以及共享的点击轮廓。
#include "../sdk/qt/nav_symbols.h"
#include "../sdk/qt/nav_flare.h"
#include "../sdk/qt/lookup_engine.h"
#include "../sdk/qt/day_portrayal.h"
#include "../sdk/qt/nav_parts.h"
#include <enc/day_chart.h>
#include <enc/feature_info.h>
#include <enc/qt/nav_text.h>

#include <QImage>
#include <QDir>
#include <QPainter>
#include <QSet>
#include <QtTest>
#include <algorithm>
#include <cmath>

namespace {
// 在固定像素密度下绘制已编译符号；中心点是 S-57 原始标位。
QImage render(const enc::qt::NavSymbol& symbol, enc::ColorScheme scheme = enc::ColorScheme::Day, double dpi = 96)
{
    QImage image(220, 180, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    enc::qt::drawNavSymbol(painter, symbol, {80, 85}, dpi, scheme);
    return image;
}

// 仅检查标签占用的窗口，允许不同平台的字形栅格化位置略有差异。
bool containsInk(const QImage& image, const QRect& region, QColor expected)
{
    for (int y = region.top(); y <= region.bottom(); ++y)
        for (int x = region.left(); x <= region.right(); ++x)
            if (image.pixelColor(x, y) == expected)
                return true;
    return false;
}

// 半透明灯芒的 HPGL ST2 在透明画布上覆盖一半，容许 ARGB 预乘取整。
bool halfInk(QColor actual, QColor expected)
{
    return std::abs(actual.alpha() - 128) <= 1 && std::abs(actual.red() - expected.red()) <= 2 &&
           std::abs(actual.green() - expected.green()) <= 2 && std::abs(actual.blue() - expected.blue()) <= 2;
}
}

// 航标的源码属性统一用十进制枚举，颜色与点击位置均由真正的绘图入口验证。
class NavSymbolsTest : public QObject {
    Q_OBJECT
private slots:
#ifdef Q_OS_WIN
    // Windows 原版离屏 DC 的 ST2 灯芒保留实心灯色、坐标裁剪与物理尺寸。命中复用这些像素。
    void cachedGlFlares()
    {
        using namespace enc::qt;
        const double density = 3072./312.;
        const enc::FeatureInfo source{"LIGHTS", "", 23, {{"LITCHR","2"},{"COLOUR","3"}}};
        const auto red = compileNavSymbol(source);
        const auto day = lightFlareTexture(red,density,enc::ColorScheme::Day);
        QVERIFY(day.active && !day.image.isNull());
        // 原版缓存整个二次幂纹理。首纹素与透明边距通过 GL_REPEAT 在矩形远角插值。
        QCOMPARE(day.image.size(),QSize(128,256));
        QCOMPARE(day.image.pixelColor(0,0),QColor(7,7,7));
        QCOMPARE(day.image.pixelColor(127,255),QColor(0,0,0,0));
        const QPointF wrappedCorner(day.image.width()-.25,day.image.height()-.25);
        QVERIFY(day.ink.contains(wrappedCorner));
        QCOMPARE(lightFlareTexture(red,density,enc::ColorScheme::Day).image.cacheKey(),day.image.cacheKey());
        const auto dusk=lightFlareTexture(red,density,enc::ColorScheme::Dusk);
        QCOMPARE(day.ink,dusk.ink);
        QVERIFY(dusk.image.cacheKey()!=day.image.cacheKey());
        QPoint point;
        for (int y=0; y<day.image.height(); ++y) {
            for (int x=0; x<day.image.width(); ++x) {
                const auto color = day.image.pixelColor(x,y);
                QVERIFY(color.alpha()==0 || color.alpha()==255);
                if (color==QColor(241,84,105)) {
                    QCOMPARE(dusk.image.pixelColor(x,y),QColor(80,28,35));
                    if (x>25 && y>25) point={x,y};
                }
            }
        }
        QVERIFY(!point.isNull());
        QVERIFY(hitNavSymbol(red,point+QPointF(.5,.5),96,0,nullptr,density));
        enc::DayChart chart;
        chart.objects={source};
        chart.navPoints.push_back({{0,0},0});
        DayPortrayal portrayal(chart,0);
        enc::DepthDisplaySettings settings;
        settings.displayPixelsPerMm=density;
        settings.textGroups.clear();
        const auto camera=QTransform::fromScale(100.,100.);
        // 只露出远离标位的一截灯芒。其它要素、相邻图或掩膜的空白均不能代替可见笔迹。
        const QRectF view=camera.inverted().mapRect(QRectF(point,QSize(2,2)));
        QPainterPath mask;
        mask.addRect(view);
        const auto probe=point+QPointF(.5,.5);
        // 冷启动时原版只用灯位附近一分的范围检查首次可见；远处纹理不能触发图外的灯。
        QVERIFY(portrayal.hitTest(probe,camera,mask,view,settings,0,96,1,true).empty());
        const auto full=camera.inverted().mapRect(QRectF(-1,-1,day.image.width()+2,day.image.height()+2));
        QCOMPARE(portrayal.hitTest(probe,camera,mask,full,settings,0,96,1,true).size(),std::size_t(1));
        const auto hits=portrayal.hitTest(probe,camera,mask,view,settings,0,96,1,true);
        QCOMPARE(hits.size(),std::size_t(1));
        QCOMPARE(hits.front().feature.recordId,23);
        QVERIFY(portrayal.hitTest(point+QPointF(.5,.5),camera,{},view,settings,0,96,1,true).empty());
        const auto cornerView = camera.inverted().mapRect(QRectF(wrappedCorner-QPointF(1,1),QSize(2,2)));
        QPainterPath cornerClip;
        cornerClip.addRect(cornerView);
        const auto edgeHits = portrayal.hitTest(wrappedCorner,camera,cornerClip,cornerView,settings,1,96,1,true);
        QCOMPARE(edgeHits.size(),std::size_t(1));
        QCOMPARE(edgeHits.front().feature.recordId,23);
        const auto coLocated = compileNavSymbol({"LIGHTS","",29,{{"COLOUR","1"}}},1);
        QCOMPARE(coLocated.flareBearing,135.);
        QVERIFY(lightFlareTexture(coLocated,density,enc::ColorScheme::Day).active);
    }
#endif
    // 美国港区红锥和绿罐均按 BOYSHP、CATLAM 和 COLOUR 的组合选取。
    void lateralMarks()
    {
        enc::FeatureInfo f{
            "BOYLAT", "Curtis Bay Lighted Buoy 12", 14, {{"BOYSHP", "4"}, {"CATLAM", "2"}, {"COLOUR", "3"}}};
        const auto red = enc::qt::compileNavSymbol(f);
        const auto redImage = render(red);
        QCOMPARE(redImage.pixelColor(82, 83), QColor(241, 84, 105));
        QVERIFY(enc::qt::hitNavSymbol(red, {2, -2}, 96, 0));
        QVERIFY(red.bounds.left() < -60);
        QVERIFY(enc::qt::hitNavSymbol(red, {}, 96, 0));
        QVERIFY(!enc::qt::hitNavSymbol(red, {-20, 20}, 96, 0));
        const auto& p = red.parts.back().shape;
        bool hitLabel = false;
        for (int x = -60; x < -15; ++x)
            for (int y = -22; y < -10; ++y)
                if (p.contains({double(x), double(y)}))
                    hitLabel |= enc::qt::hitNavSymbol(red, {2. * x, 2. * y}, 192, 0);
        QVERIFY(hitLabel);
        f.attributes = {{"BOYSHP", "4"}, {"CATLAM", "1"}, {"COLOUR", "4"}};
        const auto green = enc::qt::compileNavSymbol(f);
        QCOMPARE(render(green).pixelColor(77, 85), QColor(104, 228, 86));
        QVERIFY(!enc::qt::hitNavSymbol(red, {6, -5}, 96, 0));
        QVERIFY(enc::qt::hitNavSymbol(green, {6, -5}, 96, 0));
        QCOMPARE(render(red).pixelColor(86, 80).alpha(), 0);
        QVERIFY(render(green).pixelColor(86, 80).alpha() > 0);
    }

    // 复用同一个红锥与灯芒，在三表分别检查内部、外轮廓和源名称、灯质字形。
    void cachedSymbolsAcrossSchemes()
    {
        const auto buoy = enc::qt::compileNavSymbol({"BOYLAT", "Buoy 12", 14, {{"CATLAM", "2"}, {"COLOUR", "3"}}});
        const auto light = enc::qt::compileNavSymbol({"LIGHTS", "", 23, {{"LITCHR", "2"}, {"COLOUR", "3"}, {"SIGPER", "4"}}});
        // 颜色由固定版本 chartsymbols.xml 独立取得，避免测试和被测代码共用查色入口。
        struct Sample {
            enc::ColorScheme scheme;
            QColor red, text;
        };
        const Sample samples[] = {
            {enc::ColorScheme::Day, {241, 84, 105}, {7, 7, 7}},
            {enc::ColorScheme::Dusk, {80, 28, 35}, {54, 60, 61}},
            {enc::ColorScheme::Night, {59, 17, 10}, {31, 34, 35}},
        };
        const auto day = render(buoy, enc::ColorScheme::Day, 192);
        for (const auto& sample : samples) {
            const auto buoyImage = render(buoy, sample.scheme, 192);
            const auto lightImage = render(light, sample.scheme, 192);
            QCOMPARE(buoyImage.pixelColor(84, 81), sample.red);
            QCOMPARE(buoyImage.pixelColor(88, 81), QColor(7, 7, 7)); // 始终使用 OUTLW。
            QVERIFY(halfInk(lightImage.pixelColor(100,105),sample.red));
            QVERIFY(containsInk(buoyImage, QRect(0, 35, 64, 30), sample.text));
            QVERIFY(containsInk(lightImage, QRect(115, 83, 100, 30), sample.text));
        }
        QCOMPARE(render(buoy, enc::ColorScheme::Day, 192), day);
    }

    // 用港图两盏同位航标灯及沿岸莫尔斯灯检查灯质，缺项不能补成白灯或固定灯。
    void lightText()
    {
        enc::FeatureInfo f{
            "LIGHTS", "", 23, {{"LITCHR", "2"}, {"COLOUR", "3"}, {"SIGGRP", "(1)"}, {"SIGPER", "4"}}};
        QCOMPARE(enc::qt::lightDescription(f), QString("Fl R 4s"));
        QCOMPARE(enc::qt::compileNavSymbol(f).label, enc::qt::lightDescription(f));
        const auto flare = render(enc::qt::compileNavSymbol(f));
        QVERIFY(halfInk(flare.pixelColor(90,95),QColor(241,84,105)));
        f.attributes = {{"LITCHR", "4"}, {"COLOUR", "4"}, {"SIGPER", "1"}};
        QCOMPARE(enc::qt::lightDescription(f), QString("Q G 1s"));
        f.attributes = {{"LITCHR", "12"}, {"COLOUR", "1"}, {"SIGGRP", "(A)"}, {"SIGPER", "8"}};
        QCOMPARE(enc::qt::lightDescription(f), QString("Mo(A) W 8s"));
        f.attributes = {
            {"LITCHR", "25"}, {"SIGGRP", "(6)(1)"}, {"COLOUR", "1,3"}, {"SIGPER", "15"}, {"VALNMR", "6"}};
        QCOMPARE(enc::qt::lightDescription(f), QString("Q(6)+LFl WR 15s 6M"));
        f.attributes.clear();
        QVERIFY(enc::qt::lightDescription(f).isEmpty());
    }

    // 扇区跨越 0° 时顺时针连弧，方位是从海上望向灯位，所以弧画在南侧。
    void lightSectorsAndTopmarks()
    {
        enc::FeatureInfo f{"LIGHTS", "", 1, {{"SECTR1", "350"}, {"SECTR2", "20"}, {"COLOUR", "4"}}};
        const auto sector = enc::qt::compileNavSymbol(f);
        QVERIFY(enc::qt::hitNavSymbol(sector, {0, 38}, 96, 0.6));
        QVERIFY(!enc::qt::hitNavSymbol(sector, {0, -38}, 96, 0.6));
        f.attributes = {{"SECTR1", "268.7"}, {"SECTR2", "269.4"}, {"COLOUR", "1,4"}, {"LITCHR", "28"}};
        const auto narrow = enc::qt::compileNavSymbol(f);
        QCOMPARE(narrow.label, QStringLiteral("Alt"));
        QCOMPARE(enc::qt::lightDescription(f),QStringLiteral("Al WG 268.7°–269.4°"));
        // 不足 1° 的弧只覆盖东侧的实际扇界，北侧不能再命中旧整环。
        const std::set<int> noText;
        QVERIFY(enc::qt::hitNavSymbol(narrow, {38,-.62}, 96, 0, &noText));
        QVERIFY(!enc::qt::hitNavSymbol(narrow, {38,1}, 96, 0, &noText));
        QVERIFY(!enc::qt::hitNavSymbol(narrow, {0,-38}, 96, .6, &noText));
        f = {"TOPMAR", "", 578, {{"TOPSHP", "3"}, {"COLOUR", "3"}}};
        const auto ordinary = enc::qt::compileNavSymbol(f);
        QVERIFY(ordinary.parts.empty());
        QVERIFY(!enc::qt::hitNavSymbol(ordinary, {}, 96, 3));
        f.attributes = {{"TOPSHP", "15"}};
        const auto up = enc::qt::compileNavSymbol(f);
        QCOMPARE(up.priority, 5);
        QVERIFY(enc::qt::hitNavSymbol(up, {0, -26}, 96, 0.6));
        QVERIFY(enc::qt::hitNavSymbol(up, {4, -18}, 96, 0.6));
        f.attributes = {{"TOPSHP", "16"}};
        const auto down = enc::qt::compileNavSymbol(f);
        QVERIFY(enc::qt::hitNavSymbol(down, {4, -26}, 96, 0.6));
        QVERIFY(!enc::qt::hitNavSymbol(down, {4, -18}, 96, 0.6));
    }

    // 三张 §3.1 官方源图中只有标准页含 LIGHTS；对每条记录检查图形、扇区、灯质。
    void s64Lights()
    {
        const QDir root(qEnvironmentVariable("ENC_S64_DISPLAY_DIR",QStringLiteral(ENC_S64_DEFAULT_DIR)));
        if (!root.exists() && !qEnvironmentVariableIsSet("ENC_S64_DISPLAY_DIR") &&
            qEnvironmentVariableIntValue("ENC_REQUIRE_REFERENCE_PORTRAYAL") != 1)
            QSKIP("Set ENC_S64_DISPLAY_DIR to the S-64 3.1 ENC Display directory.");
        for (const char* name : {"Base/ENC_ROOT/AA5DBASE.000","Other/ENC_ROOT/AA5OTHER.000",
                                 "Standard/ENC_ROOT/AA5STNDR.000"}) {
            const auto file = root.filePath(name);
            const auto chart = enc::readDayChart(std::filesystem::u8path(file.toUtf8().toStdString()));
            QVERIFY2(chart.error.empty(),chart.error.c_str());
            QSet<int> ids;
            for (const auto& point : chart.navPoints) {
                const auto& object = chart.objects.at(point.objectIndex);
                if (object.objectClass != "LIGHTS") continue;
                ids.insert(object.recordId);
                const auto light = enc::qt::compileNavSymbol(object);
                const auto mapImage = render(light);
                if (object.recordId == 1 || object.recordId == 118) {
                    QVERIFY(halfInk(mapImage.pixelColor(90,95),
                                    object.recordId == 1 ? QColor(244,218,72) : QColor(197,69,195)));
                } else if (object.recordId == 27) {
                    QVERIFY(std::abs(point.position.lon - 10.1509944) < 1e-7);
                    QVERIFY(std::abs(point.position.lat - 10.1443706) < 1e-7);
                    QVERIFY(containsInk(mapImage,QRect(102,107,12,12),QColor(244,218,72)));
                    QCOMPARE(enc::qt::nav::lightChartText(object),QString("Fl2 5s"));
                    QVERIFY(std::any_of(light.parts.begin(),light.parts.end(),[](const auto& p) {
                        return p.textGroup == 23;
                    }));
                }
            }
            if (QString::fromLatin1(name).startsWith("Standard")) QCOMPARE(ids,(QSet<int>{1,27,118}));
            else QVERIFY(ids.empty());
        }
    }

    // 固定源表的特殊 SY 必须和直接走通用图集指令的落点、透明像素及配色一致。
    void specialLightSymbols()
    {
        const enc::FeatureInfo directed{"LIGHTS","",1,{{"CATLIT","8"},{"ORIENT","29.5"}}};
        QCOMPARE(enc::qt::compileNavSymbol(directed).vectorLightRotation,209.5);
        for (const auto& row : {std::pair<int,QString>{9,"LIGHTS81"},{8,"LIGHTS82"},{1,"QUESMRK1"}}) {
            enc::FeatureInfo feature{"LIGHTS","",1,{{"CATLIT",std::to_string(row.first)}}};
            const auto symbol=enc::qt::compileNavSymbol(feature);
            QCOMPARE(symbol.lightSymbolCommand,"SY("+row.second+")");
            for (const auto scheme : {enc::ColorScheme::Day,enc::ColorScheme::Dusk,enc::ColorScheme::Night}) {
                for (const double dpi : {96.,144.,192.}) {
                    QImage expected(220,180,QImage::Format_ARGB32_Premultiplied);
                    expected.fill(Qt::transparent);
                    QPainter painter(&expected);
                    enc::qt::lookupEngine().draw(painter,"SY("+row.second+")",feature,{},{80,85},expected.rect(),dpi,scheme,{});
                    painter.end();
                    QCOMPARE(render(symbol,scheme,dpi),expected);
                }
            }
        }
    }

    // 独立预览保留短程灯芒角度、单灯名义半径与遮蔽弧的棕色细笔。
    void combinedLights()
    {
        enc::FeatureInfo f{"LIGHTS","",1,{{"COLOUR","11"}}};
        const auto orange=enc::qt::compileNavSymbol(f,1);
        QCOMPARE(orange.flareName,QString("LITDEF11"));
        QCOMPARE(orange.flareBearing,135.);
        f.attributes = {{"COLOUR","5,6"}};
        QCOMPARE(enc::qt::compileNavSymbol(f).flareName,QString("LITDEF11"));
        f.attributes = {{"COLOUR","9"}};
        QCOMPARE(enc::qt::compileNavSymbol(f).flareName,QString("LIGHTS13"));
        f.attributes = {{"SECTR1","350"},{"SECTR2","20"},{"COLOUR","3"}};
        const auto overlapping=enc::qt::compileNavSymbol(f,1);
        QVERIFY(enc::qt::hitNavSymbol(overlapping,{0,38},96,.3));
        QVERIFY(!enc::qt::hitNavSymbol(overlapping,{0,75.6},96,.3));
        f.attributes.emplace_back("LITVIS","7");
        const auto obscured = enc::qt::compileNavSymbol(f);
        QVERIFY(std::any_of(obscured.parts.begin(),obscured.parts.end(),[](const auto& part) {
            return part.color==enc::ChartColor::CHBRN && !part.shape.isEmpty();
        }));
        f.attributes = {{"CATLIT","1"},{"ORIENT","7"},{"LITCHR","2"},{"COLOUR","4"},
                        {"SIGPER","2.34"},{"HEIGHT","7"},{"VALNMR","12"},{"STATUS","7,8"}};
        QCOMPARE(enc::qt::nav::lightChartText(f),QString("Fl G 2.3s 7m 12Nm"));
        f.attributes = {{"LITCHR","19"},{"SIGGRP","(2)"},{"COLOUR","4"}};
        QCOMPARE(enc::qt::nav::lightChartText(f),QString("Al Fl(2) G"));
    }
};

QTEST_MAIN(NavSymbolsTest)
#include "nav_symbols_test.moc"
