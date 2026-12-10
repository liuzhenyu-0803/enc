// 用 NOAA 的沿岸图及相邻港图，在真实 Qt 主窗口核对缩放选图、接边和异步开图。
#include "main_window.h"
#include "native_demo_window.h"
#include <enc/qt/map_view.h>
#include <enc/qt/viewport_charts.h>

#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QListWidget>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QWheelEvent>
#include <QtTest>
#include <algorithm>
#include <cmath>

using enc::qt::MapView;

namespace {

// 将测试经度展开到当前视口所在的地球副本。
QPoint pixelAt(const MapView& map, double lon, double lat)
{
    return enc::reference::demoPoint(map,{lon,lat});
}

// 通过宿主收到的滚轮事件调整相机。
void zoom(MapView& map, int steps)
{
    const auto center = map.rect().center();
    QWheelEvent wheel(center, map.mapToGlobal(center), {}, QPoint(0, steps * 120),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&map, &wheel);
}

// 用若干次普通拖动将经纬度目标移到控件中心，保留完整的相机变化事件。
void panTo(MapView& map, double lon, double lat)
{
    const auto center = map.rect().center();
    for (int i = 0; i < 30; ++i) {
        const auto delta = center - pixelAt(map, lon, lat);
        if (delta.manhattanLength() < 3)
            return;
        const auto end = center + QPoint(qBound(-250, delta.x(), 250), qBound(-180, delta.y(), 180));
        QTest::mousePress(&map, Qt::LeftButton, Qt::NoModifier, center);
        QMouseEvent move(QEvent::MouseMove, end, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&map, &move);
        QTest::mouseRelease(&map, Qt::LeftButton, Qt::NoModifier, end);
    }
}

// 从界面上读取可供用户验收的解码次数。
int decodes(const QLabel& stats)
{
    const auto match = QRegularExpression(QStringLiteral("解码 (\\d+) 次")).match(stats.text());
    return match.hasMatch() ? match.captured(1).toInt() : -1;
}

} // namespace

// 通过外观和点选同时核对屏幕中实际负责绘制的单元。
class ViewportUiTest final : public QObject {
    Q_OBJECT
private slots:
    // 从全览定位巴尔的摩，在边界同时看到两张港图及沿岸图，再往返和重开原目录。
    void coastAndTwoHarbors()
    {
        MainWindow window;
        auto* map = window.findChild<MapView*>();
        auto* list = window.findChild<QTreeWidget*>();
        auto* status = window.findChild<QLabel*>("dayChartStatus");
        auto* stats = window.findChild<QLabel*>("viewportStats");
        auto* contour = window.findChild<QDoubleSpinBox*>("safetyContourInput");
        auto* deep = window.findChild<QDoubleSpinBox*>("deepContourInput");
        auto* actual = window.findChild<QListWidget*>("effectiveSafetyContours");
        QVERIFY(map && list && status && stats && contour && deep && actual);
        contour->setValue(10);
        deep->setValue(30.0);
        map->setFixedSize(800, 600);
        window.show();
        window.openDirectory(QStringLiteral(ENC_QUILT_FIXTURE_DIR));
        const QString coast = "US3MD1AA", west = "US5BALBA", east = "US5BALBB";
        const auto only = [status](const QString& id) {
            return status->text() == QStringLiteral("正在显示 %1 的海图。").arg(id);
        };
        QTRY_VERIFY_WITH_TIMEOUT(only(coast), 15000);
        QCOMPARE(list->topLevelItemCount(), 3);
        QCOMPARE(decodes(*stats), 1);
        const auto row = list->findItems(west, Qt::MatchExactly).value(0);
        QVERIFY(row);
        auto* catalogButton=window.findChild<QPushButton*>("catalogButton");
        auto* locate=window.findChild<QPushButton*>("locateCellButton");
        QVERIFY(catalogButton && locate);
        QTest::mouseClick(catalogButton,Qt::LeftButton);
        QVERIFY(list->isVisible());
        QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, list->visualItemRect(row).center());
        QTest::mouseClick(locate,Qt::LeftButton);
        zoom(*map, 4);
        QTRY_VERIFY_WITH_TIMEOUT(only(west), 15000);
        panTo(*map, -76.575, 39.224);
        const auto threeVisible = [&] {
            return status->text().contains(coast) && status->text().contains(west) && status->text().contains(east);
        };
        QTRY_VERIFY_WITH_TIMEOUT(threeVisible(), 15000);
        // 同一帧穿过两张港图及沿岸图，三幅图独立选择本单元中的下一条深线。
        const int beforeSettings = decodes(*stats);
        const auto hasValue = [&](const QString& id, const QString& depth) {
            return !actual->findItems(id + QStringLiteral("  ") + depth, Qt::MatchStartsWith).isEmpty();
        };
        QCOMPARE(actual->count(), 3);
        QVERIFY(hasValue(west, "15.2 米") && hasValue(east, "15.2 米") && hasValue(coast, "10.9 米"));
        contour->setValue(9.1);
        QVERIFY(hasValue(west, "9.1 米") && hasValue(east, "9.1 米") && hasValue(coast, "9.1 米"));
        contour->setValue(30);
        QVERIFY(hasValue(west, "深水分界以内无足够深的线") && hasValue(east, "深水分界以内无足够深的线") && hasValue(coast, "深水分界以内无足够深的线"));
        contour->setValue(10);
        QCOMPARE(decodes(*stats), beforeSettings);
        const auto pick = [&](double lon, double lat, const QString& expected) {
            const auto at = pixelAt(*map, lon, lat);
            QVERIFY(map->rect().contains(at));
            QTest::mouseClick(map, Qt::LeftButton, Qt::NoModifier, at);
            QVERIFY(list->currentItem());
            QCOMPARE(list->currentItem()->text(0), expected);
            const auto hits = map->featuresAt(at);
            QVERIFY(!hits.empty());
            for (const auto& hit : hits)
                QCOMPARE(QString::fromStdString(hit.cellId), expected);
        };
        pick(-76.576, 39.222, west);
        pick(-76.574, 39.222, east);
        pick(-76.575, 39.227, coast);
        // 更新后的 1876 号水深面在此处接近灯光标注。分别核对面记录和附近仍可见的填充像素。
        const auto waterPoint = pixelAt(*map, -76.575348, 39.223290);
        const auto features = map->featuresAt(waterPoint);
        QVERIFY(std::any_of(features.begin(), features.end(), [](const auto& hit) {
            return hit.cellId == "US5BALBA" && hit.feature.objectClass == "DEPARE" && hit.feature.recordId == 1876;
        }));
        // 用相同相机切到基本显示测量底色，避免附近真实航标、灯弧、文字盖住底面。
        const auto previousDisplay = map->depthDisplaySettings();
        auto baseDisplay = previousDisplay;
        baseDisplay.displayCategory = 0;
        map->setDepthDisplaySettings(baseDisplay);
        const auto image = enc::reference::demoFrame(*map);
        map->setDepthDisplaySettings(previousDisplay);
        int waterPixels = 0;
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx) {
                const QPoint at = waterPoint + QPoint(dx, dy);
                if (image.pixelColor(qRound(at.x() * image.devicePixelRatio()),
                                     qRound(at.y() * image.devicePixelRatio())) == QColor("#B9D4E0"))
                    ++waterPixels;
            }
        QVERIFY(waterPixels >= 5);
        const int decoded = decodes(*stats);
        QVERIFY(decoded >= 3);
        panTo(*map, -76.55, 39.20);
        QTRY_VERIFY_WITH_TIMEOUT(only(east), 15000);
        panTo(*map, -76.575, 39.224);
        QTRY_VERIFY_WITH_TIMEOUT(threeVisible(), 15000);
        QCOMPARE(decodes(*stats), decoded);
        window.openDirectory(QStringLiteral(ENC_QUILT_FIXTURE_DIR));
        QTRY_VERIFY_WITH_TIMEOUT(threeVisible(), 15000);
        QCOMPARE(decodes(*stats), decoded);
        pick(-76.576, 39.222, west);

        // 快速改变比例尺后马上切换目录，已排队的旧任务不能把旧图或状态带回。
        zoom(*map, -6);
        zoom(*map, 5);
        QTemporaryDir empty;
        QVERIFY(empty.isValid());
        window.openDirectory(empty.path());
        QTRY_COMPARE_WITH_TIMEOUT(window.findChild<QLabel*>("cellDetails")->text(),
                                  QStringLiteral("当前没有显示海图单元。"), 15000);
        QVERIFY(status->text().isEmpty());
        QCOMPARE(list->topLevelItemCount(), 0);
    }

    // 目录已建好后详图文件被移走，读取失败的港图由真实沿岸图补齐。
    void failedHarborFallsBackToCoast()
    {
        QTemporaryDir copy;
        QVERIFY(copy.isValid());
        const QDir source(QStringLiteral(ENC_QUILT_FIXTURE_DIR));
        for (const auto& file : {QString("US3MD1AA/ENC_ROOT/US3MD1AA/US3MD1AA.000"),
                                 QString("ENC_ROOT/US5BALBA/US5BALBA.000")})
            QVERIFY(QFile::copy(source.filePath(file), copy.filePath(QFileInfo(file).fileName())));
        const auto catalog = enc::readCatalog(std::filesystem::u8path(copy.path().toUtf8().toStdString()));
        QCOMPARE(catalog.cells.size(), std::size_t{2});
        const enc::qt::ChartQuilt quilt(catalog);
        enc::qt::ChartCache cache;
        QVERIFY(QFile::remove(copy.filePath("US5BALBA.000")));
        const auto result = enc::qt::readViewportCharts(catalog, quilt, {QRectF(-76.58,-39.224,.004,.004),
                                                                         12000, 25000}, cache);
        QCOMPARE(result.errors.size(), std::size_t{1});
        QVERIFY(QString::fromStdString(result.errors.front()).contains("US5BALBA"));
        QCOMPARE(result.layers.size(), std::size_t{1});
        QCOMPARE(QString::fromStdString(catalog.cells.at(result.layers.front().patch.index).id), QString("US3MD1AA"));
        QVERIFY(result.layers.front().patch.mask.contains(QPointF(-76.578, -39.222)));
    }

    // 固定在西幅内部，从单图目录切换到三图目录；远处的东幅和被覆盖的沿岸图均无需解码。
    void fixedViewportWithAdditionalCells()
    {
        const auto folder = std::filesystem::u8path(QStringLiteral(ENC_QUILT_FIXTURE_DIR).toUtf8().toStdString());
        const auto one = enc::readCatalog(folder / "ENC_ROOT");
        const auto all = enc::readCatalog(folder);
        QCOMPARE(one.cells.size(), std::size_t{1});
        QCOMPARE(all.cells.size(), std::size_t{3});
        const enc::qt::QuiltViewport view{QRectF(-76.61, -39.21, .004, .004), 12000, 25000};
        enc::qt::ChartCache cache;
        const auto first = enc::qt::readViewportCharts(one, enc::qt::ChartQuilt(one), view, cache);
        QCOMPARE(first.layers.size(), std::size_t{1});
        cache.retainCatalog(all);
        const auto expanded = enc::qt::readViewportCharts(all, enc::qt::ChartQuilt(all), view, cache);
        QCOMPARE(expanded.layers.size(), std::size_t{1});
        QCOMPARE(expanded.stats.decodes, std::size_t{1});
        QVERIFY(expanded.prefetch.empty());
        QVERIFY(expanded.layers[0].portrayal == first.layers[0].portrayal);
        QCOMPARE(expanded.layers[0].patch.mask, first.layers[0].patch.mask);
    }
};

QTEST_MAIN(ViewportUiTest)
#include "viewport_ui_test.moc"
