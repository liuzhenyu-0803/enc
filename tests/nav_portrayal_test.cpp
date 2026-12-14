// 检查航标、沉船、测深和线面在同一视口中的绘制次序、屏幕命中、掩膜及日期线副本。
#include "../sdk/qt/day_portrayal.h"
#include <enc/day_chart.h>

#include <QImage>
#include <QPainter>
#include <QtTest>

namespace {
using enc::qt::DayPortrayal;
using enc::qt::FeatureHit;

// 各测试所用视口均以每度一百逻辑像素显示。
const QRectF world(0, 0, 3.2, 1.8);
const auto projection = QTransform::fromScale(100, 100);

// 把固定屏幕坐标换成海图的经度和纬度。
enc::GeoPoint geoPoint(double x, double y) { return {x / 100, -y / 100}; }

// 按真实单元属性键给测试对象建立源记录，并返回可挂在若干几何上的索引。
int addRecord(enc::DayChart& chart, std::string kind, int id, const std::string& name = {})
{
    chart.objects.push_back({std::move(kind), name, id, {}});
    return static_cast<int>(chart.objects.size() - 1);
}

// 获取给定范围的实际可绘覆盖，用于比较相同视口的绘制与查询。
QPainterPath coverage(QRectF bounds = world)
{
    QPainterPath mask;
    mask.addRect(bounds);
    return mask;
}

// 将命中次序缩为源记录号，方便检查多片几何的去重。
QVector<int> recordIds(const std::vector<FeatureHit>& hits)
{
    QVector<int> out;
    for (const auto& hit : hits)
        out.append(hit.feature.recordId);
    return out;
}
}

// 真实属性与 Qt 矢量轮廓均使用正式 SDK 入口。
class NavPortrayalTest final : public QObject {
    Q_OBJECT
private slots:
    // 验证跨日期线的沉船笔迹能从屏外伸入，并剔除位于索引余量内的另一条不可见记录。
    void wreckAtViewportEdge()
    {
        enc::DayChart chart;
        for (const double lon : {179.98, 179.60}) {
            enc::Wreck wreck;
            wreck.objectIndex = addRecord(chart, "WRECKS", chart.wrecks.empty() ? 11 : 12);
            wreck.category = 2;
            wreck.waterLevel = 2;
            wreck.position = {lon, -0.5};
            chart.wrecks.push_back(wreck);
        }
        DayPortrayal portrayal(chart, -180);
        const QRectF viewport(180, 0, 1, 1);
        auto mask = coverage(viewport);
        mask.addRect(QRectF(180.015, 0.40, 0.025, 0.20));
        const QTransform camera(100, 0, 0, 100, -18000, 0);
        QImage image(100, 100, QImage::Format_ARGB32_Premultiplied);
        image.setDotsPerMeterX(qRound(96. / 0.0254));
        image.setDotsPerMeterY(qRound(96. / 0.0254));
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setWorldTransform(camera);
        QCOMPARE(portrayal.paint(painter, mask, viewport), std::size_t(1));
        painter.end();
        QVERIFY(portrayal.hitTest({3, 50}, camera, mask, viewport, {}, 0, 96).empty());
        QCOMPARE(qAlpha(image.pixel(3, 50)), 0);
        for (int y = 40; y <= 60; ++y) {
            for (int x = 4; x < 20; ++x) {
                if (qRed(image.pixel(x, y)) < 155) {
                    QCOMPARE(recordIds(portrayal.hitTest({x + 0.5, y + 0.5}, camera, mask, viewport, {}, 0, 96)),
                             QVector<int>({11}));
                    return;
                }
            }
        }
        QFAIL("Expected visible wreck ink from the adjacent longitude copy");
    }

    // 同一位置涉及灯、浮标、测深、岸线及水深面，去重和优先顺序与可见性同步。
    void coincidentObjectsAndDisplayRules()
    {
        enc::DayChart chart;
        const auto areaIndex = addRecord(chart, "DEPARE", 1);
        enc::DayFeature area;
        area.objectIndex = areaIndex;
        area.depthMin = 3;
        area.depthMax = 7;
        area.areas.push_back({{geoPoint(0, 0), geoPoint(320, 0), geoPoint(320, 180), geoPoint(0, 180)},
                             {{geoPoint(160, 20), geoPoint(210, 20), geoPoint(210, 70), geoPoint(160, 70)}}});
        chart.features.push_back(area);
        enc::DayFeature line;
        line.objectIndex = addRecord(chart, "COALNE", 2);
        line.object = enc::DayObject::Coastline;
        line.scaleMinimum = 12000;
        line.lines.push_back({geoPoint(40, 80), geoPoint(80, 80)});
        line.lines.push_back({geoPoint(80, 80), geoPoint(150, 80)});
        chart.features.push_back(line);
        enc::SoundingGroup group;
        group.objectIndex = addRecord(chart, "SOUNDG", 3);
        group.scaleMinimum = 12000;
        group.points.push_back({geoPoint(80, 80), 3.4});
        chart.soundings.push_back(group);
        const auto buoy = addRecord(chart, "BOYLAT", 4, "West");
        chart.objects[buoy].attributes = {{"BOYSHP", "2"}, {"COLOUR", "3"}, {"CATLAM", "2"}};
        const auto light = addRecord(chart, "LIGHTS", 5);
        chart.objects[light].attributes = {{"LITCHR", "2"}, {"COLOUR", "3"}, {"SIGPER", "4"}};
        chart.navPoints = {{geoPoint(80, 80), light, 12000}, {geoPoint(80, 80), buoy, 12000}};
        DayPortrayal portrayal(chart, 0);
        auto mask = coverage();
        mask.addRect(QRectF(2.50, 1.20, 0.20, 0.20));
        const auto query = [&](QPointF screen, const enc::DepthDisplaySettings& settings = {}, double scale = 12000) {
            return portrayal.hitTest(screen, projection, mask, world, settings, scale, 96);
        };
        const auto all = query({80, 80});
        QCOMPARE(recordIds(all), QVector<int>({5, 4, 2, 3, 1}));
        QVERIFY(all[3].soundingDepth && *all[3].soundingDepth == 3.4);
        enc::DepthDisplaySettings hidden;
        hidden.showSoundings = false;
        QCOMPARE(recordIds(query({80, 80}, hidden)), QVector<int>({5, 4, 2, 1}));
        // OpenCPN 的基本显示岸线不受 SCAMIN 限制，航标和测深仍按阈值过滤。
        QCOMPARE(recordIds(query({80,80},{},12001)),QVector<int>({2,1}));
        QVERIFY(query({175, 40}).empty());   // 水深面内环。
        QVERIFY(query({260, 130}).empty());  // 单元显式孔洞。
        QVERIFY(query({-0.2, 80}).empty());
        QCOMPARE(recordIds(query({55, 81})), QVector<int>({2, 1}));
    }

    // 同位重叠弧共用 96 毫米显示宽度的上限，绘制和查询都应保留内外两层。
    void overlappingLightSectors()
    {
        enc::DayChart chart;
        const auto wide=addRecord(chart,"LIGHTS",21);
        const auto narrow=addRecord(chart,"LIGHTS",22);
        chart.objects[wide].attributes={{"SECTR1","250"},{"SECTR2","290"},{"COLOUR","3"},{"VALNMR","9"}};
        chart.objects[narrow].attributes={{"SECTR1","260"},{"SECTR2","280"},{"COLOUR","4"},{"VALNMR","9"}};
        chart.navPoints={{geoPoint(80,80),wide,12000},{geoPoint(80,80),narrow,12000}};
        DayPortrayal portrayal(chart,0);
        enc::DepthDisplaySettings settings;
        settings.displayWidthMm=96.;
        settings.textGroups.clear();
        for (const int ratio : {1,2}) {
            settings.displayPixelsPerMm=8.*ratio;
            QImage frame(320*ratio,180*ratio,QImage::Format_ARGB32_Premultiplied);
            frame.setDevicePixelRatio(ratio);
            frame.setDotsPerMeterX(qRound(96./.0254));
            frame.setDotsPerMeterY(qRound(96./.0254));
            frame.fill(Qt::transparent);
            QPainter painter(&frame);
            painter.setTransform(projection);
            portrayal.paint(painter,coverage(),world,settings,12000);
            painter.end();
            // 10、15 毫米的同位弧等比缩为 6.4、9.6 毫米，正东距标位 51.2、76.8 逻辑像素。
            const auto hits=[&](int x) {
                return recordIds(portrayal.hitTest({double(x),80},projection,coverage(),world,settings,12000,96,ratio));
            };
            QCOMPARE(frame.pixelColor(131*ratio,80*ratio),enc::qt::chartColor(enc::ColorScheme::Day,enc::ChartColor::LITRD));
            QCOMPARE(frame.pixelColor(157*ratio,80*ratio),enc::qt::chartColor(enc::ColorScheme::Day,enc::ChartColor::LITGN));
            QCOMPARE(hits(131),QVector<int>{21});
            QCOMPARE(hits(157),QVector<int>{22});
            QVERIFY(hits(144).isEmpty());
        }
    }

    // 原表 DPRI 为浮标 8、昼标 7、等深线 5。安全等深线仅改变类别和线型。
    void safetyAndDaymarkPriority()
    {
        enc::DayChart chart;
        enc::DayFeature contour;
        contour.object = enc::DayObject::DepthContour;
        contour.objectIndex = addRecord(chart, "DEPCNT", 20);
        contour.contourDepth = 20;
        contour.lines.push_back({geoPoint(10, 90), geoPoint(200, 90)});
        chart.features.push_back(contour);
        const auto daymark = addRecord(chart, "DAYMAR", 7);
        chart.objects[daymark].attributes = {{"TOPSHP", "19"}, {"COLOUR", "4"}};
        const auto buoy = addRecord(chart, "BOYLAT", 8);
        chart.objects[buoy].attributes = {{"CATLAM", "1"}, {"COLOUR", "4"}};
        const auto top = addRecord(chart, "TOPMAR", 9);
        chart.objects[top].attributes = {{"TOPSHP", "3"}};
        chart.navPoints = {{geoPoint(100, 90), daymark, 0}, {geoPoint(100, 90), buoy, 0},
                           {geoPoint(100, 90), top, 0}};
        DayPortrayal portrayal(chart, 0);
        enc::DepthDisplaySettings settings;
        settings.safetyContour = 10;
        const auto query = [&] {
            return recordIds(portrayal.hitTest({100, 90}, projection, coverage(), world, settings, 0, 96));
        };
        QCOMPARE(query(), QVector<int>({8, 7, 20}));
        settings.safetyContour = 30;
        QCOMPARE(query(), QVector<int>({8, 7, 20}));
    }

    // 浮标与立标的名称从右侧伸入，灯质文字从左侧伸入。
    void labelEntersViewport_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::newRow("buoy-name-left-of-anchor") << QStringLiteral("BOYLAT");
        QTest::newRow("beacon-name-left-of-anchor") << QStringLiteral("BCNLAT");
        QTest::newRow("light-characteristic-right-of-anchor") << QStringLiteral("LIGHTS");
    }

    // 锚点及航标图形均在屏外，检查进入视口的真实文字笔迹和点选使用同一掩膜。
    void labelEntersViewport()
    {
        QFETCH(QString, kind);
        const bool atLeft = kind == QStringLiteral("LIGHTS");
        enc::DayChart chart;
        const auto object = addRecord(chart, kind.toStdString(), 71,
                                      atLeft ? "" : "Baltimore Test Harbor Eastern Approach");
        if (atLeft)
            chart.objects[object].attributes = {{"LITCHR", "2"}, {"SIGGRP", "(2)"}, {"COLOUR", "3"},
                                                {"SIGPER", "12"}, {"HEIGHT", "18"}, {"VALNMR", "5"}};
        else
            chart.objects[object].attributes = {{"CATLAM", "1"}, {"COLOUR", "4"}, {"OBJNAM",chart.objects[object].name}};
        const auto symbol = enc::qt::compileNavSymbol(chart.objects[object]);
        QVERIFY(!symbol.label.isEmpty());
        for (double dpi : {96., 144.}) {
            // 按各类标注约定的方向摆放，若左右对齐方向反转，锚点位置断言即失败。
            const double unit = dpi / 96;
            const double x = atLeft ? 40 - unit * symbol.bounds.right() : 280 - unit * symbol.bounds.left();
            QVERIFY(atLeft ? x < -25 * unit : x > 320 + 25 * unit);
            chart.navPoints = {{geoPoint(x, 80), object, 0}};
            DayPortrayal portrayal(chart, 0);
            auto mask = coverage();
            QImage frame(320, 180, QImage::Format_ARGB32_Premultiplied);
            frame.setDotsPerMeterX(qRound(dpi / 0.0254));
            frame.setDotsPerMeterY(qRound(dpi / 0.0254));
            frame.fill(Qt::transparent);
            QPainter painter(&frame);
            painter.setTransform(projection);
            if (atLeft) {
                // SetPointGeometry 初框尚未碰到灯位。先平移到灯位实际绘制，再返回只露出文字的窗口。
                QCOMPARE(portrayal.paint(painter,mask,world),std::size_t{0});
                const auto near=world.translated(x/100.-world.width()*.5,0);
                QTransform centered=projection;
                centered.translate(-near.x(),0);
                painter.setTransform(centered);
                QVERIFY(portrayal.paint(painter,coverage(near),near)>0);
                painter.setTransform(projection);
            }
            QCOMPARE(portrayal.paint(painter, mask, world), std::size_t{1});
            painter.end();
            QPoint ink(-1, -1);
            for (int py = 0; py < frame.height() && ink.x() < 0; ++py) {
                for (int px = atLeft ? 1 : 281; px < (atLeft ? 39 : 319); ++px) {
                    if (frame.pixelColor(px, py) != QColor(163, 180, 183)) {
                        ink = {px, py};
                        break;
                    }
                }
            }
            QVERIFY(ink.x() >= 0);
            const QPointF pixel = QPointF(ink) + QPointF(.5, .5);
            QCOMPARE(recordIds(portrayal.hitTest(pixel, projection, mask, world, {}, 0, dpi)), QVector<int>({71}));
            mask.addRect(projection.inverted().mapRect(QRectF(pixel - QPointF(4, 4), QSizeF(8, 8))));
            QVERIFY(portrayal.hitTest(pixel, projection, mask, world, {}, 0, dpi).empty());
        }
    }

    // 从负经度副本点选跨越日期线的岸线，并在可见掩膜外停止查询。
    void datelineAndClippedLine()
    {
        enc::DayChart chart;
        enc::DayFeature line;
        line.objectIndex = addRecord(chart, "COALNE", 8);
        line.object = enc::DayObject::Coastline;
        line.lines.push_back({{179.5, -.5}, {-179.5, -.5}});
        chart.features.push_back(line);
        DayPortrayal portrayal(chart, 180);
        QTransform local;
        local.translate(18050, 0);
        local.scale(100, 100);
        const QRectF dateView(-180.5, 0, 1, 1);
        const auto clip = coverage(dateView);
        QCOMPARE(recordIds(portrayal.hitTest({49, 50}, local, clip, dateView, {}, 0, 96)), QVector<int>({8}));
        const auto partial = coverage(QRectF(-180.5, 0.52, 1, 0.48));
        // 点击点位于有效覆盖内，余量碰到一条已被裁去的线。
        QVERIFY(portrayal.hitTest({49, 52.5}, local, partial, dateView, {}, 0, 96).empty());
    }
};

QTEST_MAIN(NavPortrayalTest)
#include "nav_portrayal_test.moc"
