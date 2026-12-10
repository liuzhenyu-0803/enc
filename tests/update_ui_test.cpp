// 用真实交换文件操作 Qt 主窗口，核对目录自动更新、版次和原生详图。
#include "main_window.h"
#include "native_demo_window.h"
#include <enc/qt/map_view.h>

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFutureWatcher>
#include <QImage>
#include <QLabel>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QWheelEvent>
#include <QtTest>

namespace {

// 所有文件操作仅针对临时工作副本；三个原始文件由版本库提供。
bool addFile(const QDir& source, const QTemporaryDir& target, const QString& extension)
{
    const QString name = "US5BALBA." + extension;
    return QFile::copy(source.filePath(name), target.filePath(name));
}

// 始终在两个版次的同一个地理控制点读取原生面色。
QColor depthAtHarbor(const enc::qt::MapView& map,const QImage& image)
{
    const auto at=enc::reference::demoPoint(map,{-76.575348,39.223290});
    return image.pixelColor(qRound(at.x()*image.devicePixelRatio()),qRound(at.y()*image.devicePixelRatio()));
}

} // namespace

// 文件变化自动进入目录索引，开关图层和切换目录使用正式窗口入口。
class UpdateUiTest : public QObject
{
    Q_OBJECT
    const QDir samples_{QStringLiteral(ENC_UPDATE_FIXTURE_DIR)};

private slots:
    // 将缺少样本视为错误，确保更新链总是参与测试。
    void initTestCase()
    {
        QVERIFY(samples_.exists("US5BALBA.000"));
    }

    // 在后台出图时选择夜间；固定相机核对三张色表及整幅日间图的往返一致性。
    void switchChartPalette()
    {
        MainWindow window;
        auto* map = window.findChild<enc::qt::MapView*>();
        auto* scheme = window.findChild<QComboBox*>("chartColorScheme");
        auto* contour = window.findChild<QDoubleSpinBox*>("safetyContourInput");
        auto* deep = window.findChild<QDoubleSpinBox*>("deepContourInput");
        auto* status = window.findChild<QLabel*>("dayChartStatus");
        auto* stats = window.findChild<QLabel*>("viewportStats");
        QVERIFY(map && scheme && contour && deep && status && stats);
        map->setFixedSize(800, 600);
        contour->setValue(10);
        deep->setValue(30.0);
        window.show();
        QCOMPARE(scheme->currentText(), QStringLiteral("日间"));
        window.openDirectory(samples_.path());
        scheme->setCurrentText(QStringLiteral("夜间"));
        const QString shown = QStringLiteral("正在显示 US5BALBA 的海图。");
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), shown, 15000);
        const auto night = enc::reference::demoFrame(*map);
        QCOMPARE(depthAtHarbor(*map,night), QColor(7, 7, 7));
        const auto counters = stats->text();
        QVERIFY(counters.contains(QStringLiteral("解码 1 次")));
        const auto fixedView = map->viewport();
        const auto safety = map->frameSafetyContours();
        QVERIFY(safety.size() == 1 && safety.front().second == 15.2);
        QSignalSpy cameraChanges(map, &enc::qt::MapView::viewportChanged);
        QSignalSpy frameChanges(map, &enc::qt::MapView::depthDisplayChanged);
        scheme->setCurrentText(QStringLiteral("日间"));
        const auto day = enc::reference::demoFrame(*map);
        QCOMPARE(depthAtHarbor(*map,day), QColor("#B9D4E0"));
        scheme->setCurrentText(QStringLiteral("黄昏"));
        const auto dusk = enc::reference::demoFrame(*map);
        QCOMPARE(depthAtHarbor(*map,dusk), QColor(12, 14, 15));
        scheme->setCurrentText(QStringLiteral("夜间"));
        QCOMPARE(enc::reference::demoFrame(*map), night);
        QVERIFY(dusk != night && day != dusk);
        scheme->setCurrentText(QStringLiteral("日间"));
        QCOMPARE(enc::reference::demoFrame(*map), day);
        QCOMPARE(stats->text(), counters);
        QCOMPARE(map->viewport().bounds, fixedView.bounds);
        QCOMPARE(map->viewport().scale, fixedView.scale);
        QVERIFY(map->frameSafetyContours() == safety);
        QCOMPARE(cameraChanges.count(), 0);
        QCOMPARE(frameChanges.count(), 0);
    }

    // 按顺序加入更新、制造缺号、修复并移除更新，核对同一单元的目录版本和画面。
    void detectUpdatesAndRepair()
    {
        QTemporaryDir working;
        QVERIFY(working.isValid());
        QVERIFY(addFile(samples_, working, "000"));
        MainWindow window;
        auto* errors = window.findChild<QAction*>("catalogErrorsAction");
        auto* details = window.findChild<QLabel*>("cellDetails");
        auto* status = window.findChild<QLabel*>("dayChartStatus");
        auto* list = window.findChild<QTreeWidget*>();
        auto* map = window.findChild<enc::qt::MapView*>();
        auto* deep = window.findChild<QDoubleSpinBox*>("deepContourInput");
        QVERIFY(errors && details && status && list && map && deep);
        map->setFixedSize(800, 600);
        window.findChild<QDoubleSpinBox*>("safetyContourInput")->setValue(10);
        deep->setValue(30.0);
        window.show();
        window.openDirectory(working.path());
        const QString shown = QStringLiteral("正在显示 US5BALBA 的海图。");
        // 在发布详图后才观察版本及像素，避免只测到目录摘要。
        const auto showingVersion = [&](int update) {
            return QTest::qWaitFor([&] {
                return status->text() == shown && !errors->isEnabled() && list->topLevelItemCount() == 1
                    && list->currentItem() && list->currentItem()->text(0) == QStringLiteral("US5BALBA")
                    && details->text().contains(QStringLiteral("版次  6\n"))
                    && details->text().endsWith(QStringLiteral("已应用更新号  %1").arg(update));
            }, 15000);
        };
        QVERIFY2(showingVersion(0), qPrintable(details->text() + '\n' + status->text()));
        const QImage original = enc::reference::demoFrame(*map);
        QCOMPARE(depthAtHarbor(*map,original), QColor("#97C4F1"));

        QVERIFY(addFile(samples_, working, "001"));
        QVERIFY2(showingVersion(1), qPrintable(details->text() + '\n' + status->text()));
        QCOMPARE(depthAtHarbor(*map,enc::reference::demoFrame(*map)), QColor("#97C4F1"));
        QVERIFY(addFile(samples_, working, "002"));
        QVERIFY2(showingVersion(2), qPrintable(details->text() + '\n' + status->text()));
        const QImage updated = enc::reference::demoFrame(*map);
        QCOMPARE(depthAtHarbor(*map,updated), QColor("#B9D4E0"));

        QVERIFY(QFile::remove(working.filePath("US5BALBA.001")));
        QTRY_VERIFY_WITH_TIMEOUT(errors->isEnabled(), 15000);
        QCOMPARE(list->topLevelItemCount(), 0);
        QVERIFY(details->text().contains(QStringLiteral("当前未显示该单元")));
        QVERIFY(status->text().contains(QStringLiteral("US5BALBA")));
        QVERIFY(status->text().contains(QStringLiteral("001")));
        QVERIFY(enc::reference::demoFrame(*map) != updated);

        QVERIFY(addFile(samples_, working, "001"));
        QVERIFY2(showingVersion(2), qPrintable(details->text() + '\n' + status->text()));
        QCOMPARE(enc::reference::demoFrame(*map), updated);
        QVERIFY(QFile::remove(working.filePath("US5BALBA.002")));
        QVERIFY(QFile::remove(working.filePath("US5BALBA.001")));
        QVERIFY2(showingVersion(0), qPrintable(details->text() + '\n' + status->text()));
        QCOMPARE(enc::reference::demoFrame(*map), original);
    }

    // 在已打开的空目录下创建交换集，验证增删和原地替换文件均会自动发布。
    void discoverAndRemoveNestedCell()
    {
        QTemporaryDir working;
        QVERIFY(working.isValid());
        MainWindow window;
        auto* list = window.findChild<QTreeWidget*>();
        auto* details = window.findChild<QLabel*>("cellDetails");
        auto* status = window.findChild<QLabel*>("dayChartStatus");
        auto* errors = window.findChild<QAction*>("catalogErrorsAction");
        QVERIFY(list && details && status && errors);
        window.show();
        window.openDirectory(working.path());
        const auto noCell = QStringLiteral("当前没有显示海图单元。");
        QTRY_COMPARE_WITH_TIMEOUT(details->text(), noCell, 15000);

        const QDir root(working.path());
        const auto nested = QStringLiteral("incoming/ENC_ROOT/US5BALBA");
        QVERIFY(root.mkpath(nested));
        const auto base = root.filePath(nested + QStringLiteral("/US5BALBA.000"));
        QVERIFY(QFile::copy(samples_.filePath("US5BALBA.000"), base));
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QStringLiteral("正在显示 US5BALBA 的海图。"), 15000);
        QCOMPARE(list->topLevelItemCount(), 1);
        QCOMPARE(list->topLevelItem(0)->text(0), QStringLiteral("US5BALBA"));

        QFile source(base);
        QVERIFY(source.open(QIODevice::WriteOnly|QIODevice::Truncate));
        QCOMPARE(source.write("Invalid chart"),qint64(13));
        source.close();
        QTRY_VERIFY_WITH_TIMEOUT(errors->isEnabled(),15000);
        QCOMPARE(list->topLevelItemCount(),0);
        QVERIFY(QFile::remove(base));
        QVERIFY(QFile::copy(samples_.filePath("US5BALBA.000"),base));
        QTRY_COMPARE_WITH_TIMEOUT(status->text(),QStringLiteral("正在显示 US5BALBA 的海图。"),15000);
        QVERIFY(!errors->isEnabled());

        QVERIFY(QFile::remove(base));
        QTRY_VERIFY_WITH_TIMEOUT(details->text() == noCell ||
            details->text().contains(QStringLiteral("当前未显示该单元")), 15000);
        QCOMPARE(list->topLevelItemCount(), 0);
        QVERIFY(status->text().isEmpty());
    }

    // 海图隐藏时也自动接受更新；继续更新保留手动相机，切走后丢弃已完成但待发布的详图。
    void hiddenUpdatesAndDirectorySwitch()
    {
        QTemporaryDir working, empty;
        QVERIFY(working.isValid() && empty.isValid());
        QVERIFY(addFile(samples_, working, "000"));
        MainWindow window;
        auto* toggle = window.findChild<QAction*>("dayChartAction");
        auto* details = window.findChild<QLabel*>("cellDetails");
        auto* status = window.findChild<QLabel*>("dayChartStatus");
        auto* map = window.findChild<enc::qt::MapView*>();
        auto* contour = window.findChild<QDoubleSpinBox*>("safetyContourInput");
        QVERIFY(toggle && details && status && map && contour);
        map->setFixedSize(800, 600);
        contour->setValue(10);
        window.show();
        toggle->setChecked(false);
        window.openDirectory(working.path());
        QTRY_VERIFY_WITH_TIMEOUT(details->text().endsWith(QStringLiteral("已应用更新号  0")), 15000);
        const QImage coverage = enc::reference::demoFrame(*map);
        QVERIFY(addFile(samples_, working, "001"));
        QTRY_VERIFY_WITH_TIMEOUT(details->text().endsWith(QStringLiteral("已应用更新号  1")), 15000);
        QCOMPARE(enc::reference::demoFrame(*map), coverage);

        const auto shown = QStringLiteral("正在显示 US5BALBA 的海图。");
        toggle->setChecked(true);
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), shown, 15000);
        QVERIFY(enc::reference::demoFrame(*map) != coverage);

        // 在东北角放大后加入下一期更新，核对当前缩放与位置均保留。
        const QImage full = enc::reference::demoFrame(*map);
        const auto harbor=enc::reference::demoPoint(*map,{-76.575348,39.223290});
        QWheelEvent zoom(harbor, map->mapToGlobal(harbor), {}, QPoint(0, 360),
                         Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(map, &zoom);
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), shown, 15000);
        const QImage closeup = enc::reference::demoFrame(*map);
        QVERIFY(closeup != full);
        const auto closeView = map->viewport();
        QVERIFY(addFile(samples_, working, "002"));
        QTRY_VERIFY_WITH_TIMEOUT(status->text() == shown &&
            details->text().endsWith(QStringLiteral("已应用更新号  2")), 15000);
        QCOMPARE(map->viewport().bounds, closeView.bounds);
        QCOMPARE(map->viewport().scale, closeView.scale);
        QVERIFY(enc::reference::demoFrame(*map) != closeup);

        toggle->setChecked(false);
        toggle->setChecked(true);
        const auto watchers = window.findChildren<QFutureWatcherBase*>();
        QVERIFY(!watchers.empty());
        watchers.last()->waitForFinished();
        window.openDirectory(empty.path());
        QTRY_COMPARE_WITH_TIMEOUT(details->text(), QStringLiteral("当前没有显示海图单元。"), 15000);
        QVERIFY(status->text().isEmpty());
    }
};

QTEST_MAIN(UpdateUiTest)
#include "update_ui_test.moc"
