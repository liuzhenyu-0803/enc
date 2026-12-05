// 对照真实灯质、日间色表和已知标位，检查符号以及共享的点击轮廓。
#include "../sdk/qt/nav_symbols.h"
#include <enc/feature_info.h>
#include <enc/qt/nav_text.h>

#include <QImage>
#include <QPainter>
#include <QtTest>

namespace {
// 在固定像素密度下绘制已编译符号；中心点是 S-57 原始标位。
QImage render(const enc::qt::NavSymbol& symbol)
{
    QImage image(220, 180, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    enc::qt::drawNavSymbol(painter, symbol, {80, 85}, 96);
    return image;
}
}

// 航标的源码属性统一用十进制枚举，颜色与点击位置均由真正的绘图入口验证。
class NavSymbolsTest : public QObject {
    Q_OBJECT
private slots:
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

    // 用港图两盏同位航标灯及沿岸莫尔斯灯检查灯质，缺项不能补成白灯或固定灯。
    void lightText()
    {
        enc::FeatureInfo f{
            "LIGHTS", "", 23, {{"LITCHR", "2"}, {"COLOUR", "3"}, {"SIGGRP", "(1)"}, {"SIGPER", "4"}}};
        QCOMPARE(enc::qt::lightDescription(f), QString("Fl R 4s"));
        QCOMPARE(enc::qt::compileNavSymbol(f).label, enc::qt::lightDescription(f));
        const auto flare = render(enc::qt::compileNavSymbol(f));
        QCOMPARE(flare.pixelColor(90, 95), QColor(241, 84, 105));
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
        QCOMPARE(narrow.label, QStringLiteral("Al WG 268.7°–269.4°"));
        QVERIFY(enc::qt::hitNavSymbol(narrow, {0, -38}, 96, 0.6));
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
};

QTEST_MAIN(NavSymbolsTest)
#include "nav_symbols_test.moc"
