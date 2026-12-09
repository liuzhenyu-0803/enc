// 使用正式 Qt 地图和属性页核对真实 NOAA 灯浮标、显示比例尺及更新后的面查询。
#include "main_window.h"
#include "native_demo_window.h"
#include <enc/day_chart.h>
#include <enc/qt/map_view.h>

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QWheelEvent>
#include <QtTest>
#include <cmath>

namespace {
using enc::qt::MapView;

// 在当前世界副本计算经纬度对应的屏幕像素，使用与鼠标事件相同的逻辑单位。
QPoint pixelAt(const MapView& map, double lon, double lat)
{
    return enc::reference::demoPoint(map, {lon,lat});
}

// 两个同位符号的透明图边不能命中。挑离标位最近、同时覆盖灯和灯浮标实际笔迹的逻辑像素。
std::optional<QPoint> sharedBuoyInk(const MapView& map,QPoint anchor)
{
    for (int radius=0;radius<=18;++radius) {
        for (int dy=-radius;dy<=radius;++dy) for (int dx=-radius;dx<=radius;++dx) {
            if (std::max(std::abs(dx),std::abs(dy))!=radius) continue;
            const auto pixel=anchor+QPoint(dx,dy);
            bool light=false,buoy=false;
            for (const auto& hit:map.featuresAt(pixel)) {
                light|=hit.feature.objectClass=="LIGHTS" && hit.feature.recordId==23;
                buoy|=hit.feature.objectClass=="BOYLAT" && hit.feature.recordId==14;
            }
            if (light && buoy) return pixel;
        }
    }
    return {};
}

// 返回用户在属性表中实际看到的值。
QString tableValue(const QTableWidget& table, const QString& key)
{
    for (int row = 0; row < table.rowCount(); ++row)
        if (table.item(row, 0)->text() == key)
            return table.item(row, 1)->text();
    return {};
}

// 从重叠候选中按对象类与记录号选中一条原始记录。
bool choose(QComboBox& objects, const QString& kind, int record)
{
    for (int i = 0; i < objects.count(); ++i) {
        const auto s = objects.itemText(i);
        if (s.startsWith(kind) && s.endsWith("#" + QString::number(record))) {
            objects.setCurrentIndex(i);
            return true;
        }
    }
    return false;
}

// 西幅所有原始样本都以单独的基础文件和连续更新保存。
bool copyVersion(const QTemporaryDir& target, const QString& extension)
{
    const QString file = QStringLiteral("US5BALBA.") + extension;
    return QFile::copy(QDir(QStringLiteral(ENC_UPDATE_FIXTURE_DIR)).filePath(file), target.filePath(file));
}
}

// 经由鼠标点击和 F5 刷新查询实际绘制结果。
class NavUiTest final : public QObject {
    Q_OBJECT
private slots:
    // 相邻两条线分居控件上边缘内外。选取余量只覆盖实际进入屏幕的墨迹。
    void screenEdge()
    {
        enc::Cell cell;
        cell.id = "EDGE";
        cell.coverage.push_back({{{-4,-4}, {4,-4}, {4,4}, {-4,4}}, {}});
        enc::Catalog catalog;
        catalog.cells.push_back(cell);
        MapView map;
        map.resize(800, 600);
        map.setCatalog(&catalog);
        const auto center = map.rect().center();
        QWheelEvent zoom(center, map.mapToGlobal(center), {}, QPoint(0, 5 * 120),
                         Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&map, &zoom);
        const auto view = map.viewport();
        enc::DayChart chart;
        for (const double y : {-1.5, 1.5}) {
            enc::DayFeature line;
            line.object = enc::DayObject::Coastline;
            line.objectIndex = static_cast<int>(chart.objects.size());
            chart.objects.push_back({"COALNE", {}, line.objectIndex + 1, {}});
            const double lat = -(view.bounds.top() + y / view.pixelsPerDegree);
            line.lines.push_back({{-1, lat}, {1, lat}});
            chart.features.push_back(std::move(line));
        }
        map.setDayChart(0, &chart);
        const auto hits = map.featuresAt({400, 0});
        QCOMPARE(hits.size(), std::size_t{1});
        QCOMPARE(hits.front().feature.recordId, 2);
        QCOMPARE(QString::fromStdString(hits.front().cellId), QString("EDGE"));
    }

    // 同位的灯和浮标独立可选，属性、灯质和红色像素与源资料一致。
    void lightedBuoy()
    {
        MainWindow window;
        auto* map = window.findChild<MapView*>();
        auto* status = window.findChild<QLabel*>("dayChartStatus");
        auto* stats = window.findChild<QLabel*>("viewportStats");
        auto* objects = window.findChild<QComboBox*>("pickedObjects");
        auto* scheme = window.findChild<QComboBox*>("chartColorScheme");
        auto* table = window.findChild<QTableWidget*>("featureProperties");
        auto* day = window.findChild<QAction*>("dayChartAction");
        QVERIFY(map && status && stats && objects && scheme && table && day);
        map->setFixedSize(800, 600);
        window.show();
        window.openDirectory(QStringLiteral(ENC_UPDATE_FIXTURE_DIR));
        QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith("正在显示 US5BALBA"), 15000);
        constexpr double lon = -76.5773056, lat = 39.2145106;
        auto anchor = pixelAt(*map, lon, lat);
        QVERIFY(map->viewport().scale > 29999 && map->rect().contains(anchor));
        QTest::mouseClick(map, Qt::LeftButton, Qt::NoModifier, anchor);
        QVERIFY(!choose(*objects, "LIGHTS", 23));
        QVERIFY(!choose(*objects, "BOYLAT", 14));
        QWheelEvent zoom(anchor, map->mapToGlobal(anchor), {}, QPoint(0, 6 * 120),
                         Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(map, &zoom);
        QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith("正在显示 US5BALBA"), 15000);
        QVERIFY(map->viewport().scale < 29999);
        anchor = pixelAt(*map, lon, lat);
        auto image = enc::reference::demoFrame(*map);
        QVERIFY(!image.isNull());
        // 查找 DAY_BRIGHT 的 LITRD/CHRED，允许抗锯齿混色。
        int red = 0;
        const auto physical = (QPointF(anchor)*image.devicePixelRatio()).toPoint();
        const auto patch = QRect(physical - QPoint(36, 36), QSize(73, 73)).intersected(image.rect());
        for (int y = patch.top(); y <= patch.bottom(); ++y)
            for (int x = patch.left(); x <= patch.right(); ++x) {
                const auto color = image.pixelColor(x, y);
                if (std::abs(color.red() - 241) < 20 && std::abs(color.green() - 84) < 20 &&
                    std::abs(color.blue() - 105) < 20)
                    ++red;
            }
        QVERIFY(red > 1);
        const auto picked = sharedBuoyInk(*map,anchor);
        QVERIFY2(picked,"No shared LIGHTS #23 and BOYLAT #14 ink near their plotted position");
        const auto before = stats->text();
        QTest::mouseClick(map, Qt::LeftButton, Qt::NoModifier, *picked);
        QVERIFY(table->isVisible());
        QVERIFY(choose(*objects, "LIGHTS", 23));
        QCOMPARE(tableValue(*table, "来源单元"), QString("US5BALBA"));
        QCOMPARE(tableValue(*table, "灯质"), QString("Fl R 4s"));
        QCOMPARE(tableValue(*table, "LITCHR"), QString("2"));
        QCOMPARE(tableValue(*table, "COLOUR"), QString("3"));
        QCOMPARE(tableValue(*table, "SIGPER").toDouble(), 4.);
        // BOYLAT #14 命中 RCID 31095，按三张原始 BOYLAT14 切片的常见不透明纹素核对配色。
        const auto light = objects->currentText();
        const auto count = objects->count();
        for (const auto& sample : {qMakePair(QStringLiteral("黄昏"), qRgb(84, 56, 61)),
                                   qMakePair(QStringLiteral("夜间"), qRgb(53, 18, 26)),
                                   qMakePair(QStringLiteral("日间"), qRgb(251, 87, 109))}) {
            scheme->setCurrentText(sample.first);
            image = enc::reference::demoFrame(*map);
            int solid = 0;
            for (int y = patch.top(); y <= patch.bottom(); ++y)
                for (int x = patch.left(); x <= patch.right(); ++x)
                    {
                        const auto pixel = image.pixel(x, y);
                        // 控件可非整数缩放，按原色计入相邻纹素混合引起的小幅变化。
                        if (std::abs(qRed(pixel) - qRed(sample.second)) <= 3 &&
                            std::abs(qGreen(pixel) - qGreen(sample.second)) <= 3 &&
                            std::abs(qBlue(pixel) - qBlue(sample.second)) <= 3) ++solid;
                    }
            QVERIFY2(solid > 0, qPrintable(sample.first));
            QCOMPARE(objects->currentText(), light);
            QCOMPARE(objects->count(), count);
            QCOMPARE(tableValue(*table, "灯质"), QString("Fl R 4s"));
            QCOMPARE(map->featuresAt(*picked).size(), static_cast<std::size_t>(count));
            QCOMPARE(stats->text(), before);
        }
        QVERIFY(choose(*objects, "BOYLAT", 14));
        QCOMPARE(tableValue(*table, "名称"), QString("Curtis Bay Lighted Buoy 12"));
        QCOMPARE(tableValue(*table, "CATLAM"), QString("2"));
        QCOMPARE(stats->text(), before);
        day->setChecked(false);
        QCOMPARE(objects->count(), 0);
        QVERIFY(map->featuresAt(anchor).empty());
    }

    // 同一位置随 .002 改属新的真实水深面；刷新时旧属性立即撤下。
    void updatedArea()
    {
        QTemporaryDir working;
        QVERIFY(working.isValid() && copyVersion(working, "000"));
        MainWindow window;
        auto* map = window.findChild<MapView*>();
        auto* status = window.findChild<QLabel*>("dayChartStatus");
        auto* results = window.findChild<QComboBox*>("pickedObjects");
        auto* table = window.findChild<QTableWidget*>("featureProperties");
        auto* refresh = window.findChild<QAction*>("refreshDirectoryAction");
        QVERIFY(map && status && results && table && refresh);
        map->setFixedSize(800, 600);
        window.show();
        window.openDirectory(working.path());
        QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith("正在显示 US5BALBA"), 15000);
        const auto at = pixelAt(*map, -76.575348, 39.223290);
        QTest::mouseClick(map, Qt::LeftButton, Qt::NoModifier, at);
        QVERIFY(choose(*results, "DEPARE", 382));
        QCOMPARE(tableValue(*table, "DRVAL1").toDouble(), 9.1);
        QVERIFY(copyVersion(working, "001") && copyVersion(working, "002"));
        refresh->trigger();
        QCOMPARE(table->rowCount(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith("正在显示 US5BALBA"), 15000);
        QTest::mouseClick(map, Qt::LeftButton, Qt::NoModifier, at);
        QVERIFY(!choose(*results, "DEPARE", 382));
        QVERIFY(choose(*results, "DEPARE", 1876));
        QCOMPARE(tableValue(*table, "DRVAL1").toDouble(), 15.2);
        QCOMPARE(tableValue(*table, "DRVAL2").toDouble(), 18.2);
    }
};

QTEST_MAIN(NavUiTest)
#include "nav_ui_test.moc"
