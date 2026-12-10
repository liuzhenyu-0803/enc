// 在真实巴尔的摩港单元上，通过 Qt 窗口设置检查安全线、测深强调和缓存复用。
#include "main_window.h"
#include "native_demo_window.h"
#include <enc/qt/map_view.h>

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QListWidget>
#include <QWheelEvent>
#include <QtTest>
#include <cmath>

namespace {
// 从独立导出的原始几何选取同一区域的测深点和等深线顶点。
const QPointF sounding10(-76.5756212, 39.2238216);
const QPointF contour15(-76.5757471, 39.2224300);

// 把源数据坐标投影到地图控件的逻辑像素。
QPoint chartPoint(const enc::qt::MapView& map, QPointF position)
{
    return enc::reference::demoPoint(map,{position.x(),position.y()});
}

// 在原生画布真实颜色附件中按物理像素截取标深和安全线。
QImage referencePixels(enc::qt::MapView& map, QPointF position)
{
    const auto image = enc::reference::demoFrame(map);
    const auto physical = (QPointF(chartPoint(map,position))*image.devicePixelRatio()).toPoint();
    return image.copy(QRect(physical - QPoint(18, 15), QSize(37, 31)));
}

// 在等深线顶点周围检查安全线的实色内芯，保留边缘抗锯齿的自由度。
int safetyInkNearVertex(const QImage& patch)
{
    int count = 0;
    for (int y = 11; y <= 19; ++y)
        for (int x = 14; x <= 22; ++x)
            if (patch.pixelColor(x, y) == QColor(82, 90, 92))
                ++count;
    return count;
}
}

// 覆盖真实用户可以操作的两个独立水深参数和测深开关。
class DepthUiTest final : public QObject {
    Q_OBJECT
private slots:
    void depthSettingsRoundTrip()
    {
        MainWindow window;
        auto* map = window.findChild<enc::qt::MapView*>();
        auto* shallow = window.findChild<QDoubleSpinBox*>("shallowContourInput");
        auto* deep = window.findChild<QDoubleSpinBox*>("deepContourInput");
        auto* units = window.findChild<QComboBox*>("soundingDepthUnit");
        auto* twoShades = window.findChild<QCheckBox*>("twoDepthShades");
        QVERIFY(map && shallow && deep && units && twoShades);
        QCOMPARE(shallow->value(), 2.0);
        QCOMPARE(deep->value(), 15.0);
        QCOMPARE(map->depthDisplaySettings().shallowContour, 2.0);
        QCOMPARE(map->depthDisplaySettings().deepContour, 15.0);
        QSignalSpy changes(map, &enc::qt::MapView::depthDisplayChanged);
        shallow->setValue(4.5);
        deep->setValue(45.);
        twoShades->setChecked(true);
        units->setCurrentIndex(0);
        const auto actual = map->depthDisplaySettings();
        QCOMPARE(actual.shallowContour, 4.5);
        QCOMPARE(actual.deepContour, 45.);
        QCOMPARE(actual.safetyContour, 8.0);
        QCOMPARE(actual.safetyDepth, 8.0);
        QVERIFY(actual.twoDepthShades && actual.depthUnit == enc::DepthUnit::Feet);
        auto next = actual;
        next.depthUnit = enc::DepthUnit::Fathoms;
        map->setDepthDisplaySettings(next);
        QCOMPARE(units->currentIndex(), 2);
        map->setDepthDisplaySettings(next);
        QCOMPARE(changes.count(), 5);
    }

    // 原始更新后的 10.0 米点在阈值等于 10 时强调，低于 10 时恢复普通色。
    void chartedSoundingAtThreshold()
    {
        MainWindow window;
        auto* map = window.findChild<enc::qt::MapView*>();
        auto* contour = window.findChild<QDoubleSpinBox*>("safetyContourInput");
        auto* depth = window.findChild<QDoubleSpinBox*>("safetyDepthInput");
        auto* deep = window.findChild<QDoubleSpinBox*>("deepContourInput");
        auto* soundings = window.findChild<QCheckBox*>("showSoundings");
        auto* actual = window.findChild<QListWidget*>("effectiveSafetyContours");
        auto* stats = window.findChild<QLabel*>("viewportStats");
        auto* status = window.findChild<QLabel*>("dayChartStatus");
        auto* day = window.findChild<QAction*>("dayChartAction");
        QVERIFY(map && contour && depth && deep && soundings && actual && stats && status && day);
        QCOMPARE(contour->value(), 8.0);
        QCOMPARE(depth->value(), 8.0);
        QVERIFY(soundings->isChecked());
        map->setFixedSize(800, 600);
        window.show();
        window.openDirectory(QStringLiteral(ENC_UPDATE_FIXTURE_DIR));
        QTRY_COMPARE_WITH_TIMEOUT(actual->count(), 1, 15000);
        QVERIFY(actual->item(0)->text().contains("9.1 米"));
        contour->setValue(10);
        QCOMPARE(depth->value(), 8.0);
        QVERIFY(actual->item(0)->text().contains("无足够深的线"));
        deep->setValue(30.0);
        QVERIFY(actual->item(0)->text().contains("15.2 米"));
        const auto anchor = chartPoint(*map, sounding10);
        QVERIFY(map->rect().contains(anchor));
        QWheelEvent zoom(anchor, map->mapToGlobal(anchor), {}, QPoint(0, 9 * 120),
                         Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(map, &zoom);
        QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith("正在显示 US5BALBA"), 15000);
        QVERIFY(map->viewport().scale <= 17999.);
        const QString originalStats = stats->text();
        QSignalSpy viewportRequests(map, &enc::qt::MapView::viewportChanged);
        // 港图 RCID 572 的 15.2 米线在两种命中途径下都强调，无候选时恢复普通线。
        QVERIFY(map->rect().contains(chartPoint(*map, contour15)));
        soundings->setChecked(false);
        const int chosenInk = safetyInkNearVertex(referencePixels(*map, contour15));
        QVERIFY(chosenInk > 0);
        contour->setValue(15.2);
        QCOMPARE(safetyInkNearVertex(referencePixels(*map, contour15)), chosenInk);
        contour->setValue(30);
        QVERIFY(safetyInkNearVertex(referencePixels(*map, contour15)) < chosenInk);
        contour->setValue(10);
        soundings->setChecked(true);
        depth->setValue(9.99);
        const auto ordinary = referencePixels(*map, sounding10);
        depth->setValue(10);
        QCOMPARE(referencePixels(*map,sounding10),ordinary);
        depth->setValue(10.1);
        const auto emphasized = referencePixels(*map, sounding10);
        QVERIFY(ordinary != emphasized);
        // 只有锚点附近的数字由灰变深，水深分区与实际安全线应保持相同。
        int darkened = 0;
        for (int y = 0; y < ordinary.height(); ++y)
            for (int x = 0; x < ordinary.width(); ++x)
                if (qGray(ordinary.pixel(x, y)) - qGray(emphasized.pixel(x, y)) > 50)
                    ++darkened;
        QVERIFY(darkened > 4);
        QVERIFY(actual->item(0)->text().contains("15.2 米"));
        soundings->setChecked(false);
        QVERIFY(referencePixels(*map, sounding10) != emphasized);
        soundings->setChecked(true);
        QCOMPARE(referencePixels(*map, sounding10), emphasized);
        QCOMPARE(contour->value(), 10.);
        QCOMPARE(stats->text(), originalStats);
        QCOMPARE(viewportRequests.count(), 0);
        day->setChecked(false);
        QCOMPARE(actual->count(), 0);
    }
};

QTEST_MAIN(DepthUiTest)
#include "depth_ui_test.moc"
