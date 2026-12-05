// 从 Demo 菜单在同一单元切换类别和图示，验证相机、实际帧及可点选的源对象。
#include "main_window.h"
#include <enc/day_chart.h>
#include "../sdk/qt/day_portrayal.h"
#include <enc/qt/map_view.h>
#include <QAction>
#include <QDir>
#include <QLabel>
#include <QPainter>
#include <QtTest>
#include <algorithm>

namespace {
// 将目标源记录与点击位置共同检查，忽略背景图层的额外命中。
bool picked(enc::qt::MapView& map, QPoint point, const char* kind, int record)
{
    const auto hits = map.featuresAt(point);
    return std::any_of(hits.begin(), hits.end(), [&](const auto& h) {
        return h.feature.objectClass == kind && h.feature.recordId == record;
    });
}
}

// 实际窗口和命令行使用同一组参考场景，切换选项不重置视口。
class DisplayReferenceTest final : public QObject {
    Q_OBJECT
private slots:
    // 分散残骸和障碍地面的符号化边界只出现在未掩蔽的空间边上。
    void hazardBoundaries()
    {
        for (const bool wreck : {true,false}) {
            enc::DayChart chart;
            chart.objects.push_back({wreck ? "WRECKS" : "OBSTRN","",42,{}});
            enc::Obstruction object;
            object.geometry = enc::HazardGeometry::Area;
            object.position = {.5,-.5};
            object.objectIndex = 0;
            object.kind = wreck ? enc::HazardKind::Wreck : enc::HazardKind::Obstruction;
            object.category = wreck ? 3 : 7;
            object.areas.push_back({{{.1,-.2},{.9,-.2},{.9,-.8},{.1,-.8}},{}});
            object.edges.push_back({{{.1,-.2},{.9,-.2}},0});
            if (wreck) chart.wrecks.push_back(object); else chart.obstructions.push_back(object);
            enc::qt::DayPortrayal portrayal(chart,0.);
            const QRectF world(0,0,1,1);
            QPainterPath mask;
            mask.addRect(world);
            const auto frame = [&](bool lines) {
                QImage img(250,250,QImage::Format_RGB32);
                QPainter painter(&img);
                painter.scale(250,250);
                enc::DepthDisplaySettings settings;
                settings.symbolizedBoundaries = lines;
                portrayal.paint(painter,mask,world,settings,12000);
                painter.end();
                return img;
            };
            const auto plain = frame(false), symbolized = frame(true);
            QVERIFY(plain.copy(20,36,210,30) != symbolized.copy(20,36,210,30));
            QCOMPARE(plain.copy(20,184,210,30),symbolized.copy(20,184,210,30));
        }
    }
    // 对本地目录逐单元完整解码并编译两种显示模式，只同时驻留一张图。
    void localCells()
    {
        const auto dir = qEnvironmentVariable("ENC_TEST_CELL_DIRECTORY");
        if (dir.isEmpty()) QSKIP("Set ENC_TEST_CELL_DIRECTORY to check the local ENC collection");
        const auto catalog = enc::readCatalog(std::filesystem::u8path(dir.toUtf8().toStdString()));
        QVERIFY2(catalog.errors.empty(), catalog.errors.empty() ? "" : catalog.errors.front().c_str());
        QVERIFY(!catalog.cells.empty());
        enc::qt::MapView map;
        map.setCatalog(&catalog);
        for (std::size_t i = 0; i < catalog.cells.size(); ++i) {
            const auto& cell = catalog.cells[i];
            const auto chart = enc::readDayChart(cell);
            QVERIFY2(chart.error.empty(), (cell.id + " " + chart.error).c_str());
            const auto bad = std::find_if(chart.lookupFeatures.begin(), chart.lookupFeatures.end(),
                [&](const auto& entry){return entry.objectIndex < 0 || std::size_t(entry.objectIndex) >= chart.objects.size();});
            QVERIFY(bad == chart.lookupFeatures.end());
            map.setDayChart(int(i), &chart);
            map.setDayChart(int(i), nullptr);
        }
        qInfo() << "Decoded and compiled ENC cells:" << catalog.cells.size();
    }
    void pages_data()
    {
        QTest::addColumn<QString>("folder");
        QTest::addColumn<QString>("scene");
        QTest::addColumn<int>("category");
        QTest::newRow("base") << QString("Base") << QString("s64-base") << 0;
        QTest::newRow("standard") << QString("Standard") << QString("s64-standard") << 1;
        QTest::newRow("other") << QString("Other") << QString("s64-other") << 2;
    }
    // 同位灯和浮标在两种点表切换后仍然各自可选，图面笔迹随点表变化。
    void pointTables()
    {
        MainWindow window;
        auto* map = window.findChild<enc::qt::MapView*>();
        auto* tables = window.findChild<QAction*>("simplifiedPoints");
        auto* text = window.findChild<QAction*>("noChartText");
        QVERIFY(map && tables && text);
        map->setFixedSize(800,600);
        window.show();
        window.openDirectory(QStringLiteral(ENC_UPDATE_FIXTURE_DIR),"buoy12");
        QPoint center(400,300);
        QTRY_VERIFY_WITH_TIMEOUT(picked(*map,center,"BOYLAT",14),15000);
        text->trigger();
        const QRect symbolBox(center - QPoint(23,35),QSize(47,52));
        const auto simple = map->grab(symbolBox).toImage();
        tables->trigger();
        QVERIFY(simple != map->grab(symbolBox).toImage());
        QVERIFY(picked(*map,center,"BOYLAT",14));
        QVERIFY(picked(*map,center,"LIGHTS",23));
        tables->trigger();
        QCOMPARE(map->grab(symbolBox).toImage(),simple);
    }
    void pages()
    {
        QFETCH(QString,folder); QFETCH(QString,scene); QFETCH(int,category);
        const QDir root(qEnvironmentVariable("ENC_S64_DISPLAY_DIR",QStringLiteral(ENC_S64_DEFAULT_DIR)));
        if (!root.exists(folder) && !qEnvironmentVariableIsSet("ENC_REQUIRE_REFERENCE_PORTRAYAL") &&
            !qEnvironmentVariableIsSet("ENC_S64_DISPLAY_DIR")) QSKIP("S-64 display cells unavailable");
        QVERIFY(root.exists(folder));
        MainWindow window;
        auto* map = window.findChild<enc::qt::MapView*>();
        auto* status = window.findChild<QLabel*>("dayChartStatus");
        QVERIFY(map && status);
        auto action = [&](const QString& name){return window.findChild<QAction*>(name);};
        for (const char* name : {"displayCategory0","displayCategory1","displayCategory2","allChartText",
                                 "noChartText","simplifiedPoints","symbolizedBoundaries","chartText21",
                                 "landmark2","kelp64","buoy12","showQuality"}) QVERIFY(action(name));
        map->setFixedSize(840,640);
        window.show();
        window.openDirectory(root.filePath(folder + "/ENC_ROOT"),scene);
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains(QStringLiteral("正在显示")),15000);
        QCOMPARE(map->depthDisplaySettings().displayCategory, category);
        QVERIFY(action(QString("displayCategory%1").arg(category))->isChecked());
        QVERIFY(action("symbolizedBoundaries")->isChecked() && action("simplifiedPoints")->isChecked());
        QVERIFY(!action("chartText21")->isChecked());
        if (category == 0) return;
        action(category == 1 ? "landmark2" : "kelp64")->trigger();
        const auto camera = map->viewport().bounds;
        const QPoint center(map->width()/2,map->height()/2);
        const char* kind = category == 1 ? "LNDMRK" : "WEDKLP";
        const int rcid = category == 1 ? 2 : 64;
        QTRY_VERIFY_WITH_TIMEOUT(picked(*map,center,kind,rcid),10000);
        const auto visible = map->grab().toImage();
        action("displayCategory0")->trigger();
        QVERIFY(!picked(*map,center,kind,rcid));
        QVERIFY(visible != map->grab().toImage());
        QCOMPARE(map->viewport().bounds,camera);
        action(QString("displayCategory%1").arg(category))->trigger();
        QCOMPARE(map->grab().toImage(),visible);
        action("noChartText")->trigger();
        QVERIFY(map->depthDisplaySettings().textGroups.empty());
        action("chartText21")->trigger();
        QVERIFY(map->depthDisplaySettings().textGroups == std::set<int>{21});
        action("allChartText")->trigger();
        QCOMPARE(map->grab().toImage(),visible);
        action("symbolizedBoundaries")->trigger();
        QVERIFY(!map->depthDisplaySettings().symbolizedBoundaries);
        action("simplifiedPoints")->trigger();
        QVERIFY(!map->depthDisplaySettings().simplifiedPoints);
        action("showQuality")->trigger();
        QVERIFY(map->depthDisplaySettings().showQuality);
        QCOMPARE(map->viewport().bounds,camera);
    }
};
QTEST_MAIN(DisplayReferenceTest)
#include "display_reference_test.moc"
