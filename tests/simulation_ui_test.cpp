// 在普通 Qt 主窗口中用真实港图验证航线编辑、模拟播放和原有海图拾取。
#include "main_window.h"
#include "native_demo_window.h"
#include "simulation_overlay.h"

#include <QAbstractButton>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QTimer>
#include <QtTest>

namespace {
// 只采集标绘层，避免后台海图换帧影响暂停与缩放的比较。
QImage markings(QWidget& overlay)
{
    QImage image(overlay.size(),QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    overlay.render(&image,QPoint(),QRegion(),QWidget::DrawChildren);
    return image;
}
}

// 使用产品入口和逻辑像素点击，覆盖从空目录到恢复查图的一次完整往返。
class SimulationUiTest final : public QObject {
    Q_OBJECT
private slots:
    // 固定相机时逐帧比对三个标签，覆盖船靠近、压过、离开标位和抵达的过程。
    void stableWaypointLabels()
    {
        enc::qt::MapView map;
        map.resize(800,600);
        map.enableNativeRendering();
        SimulationOverlay overlay(&map,nullptr);
        overlay.resize(map.size());
        const std::vector<enc::GeoPoint> route{{-.0012,0},{0,0},{0,-.0012}};
        overlay.setRoute(route);
        const auto duration=enc::nav::simulate(route,12,0).totalMeters*3600/(12*1852);
        // 先向东再向南。前两个标签在上方，终点标签向右让开入港航段。
        const QPoint offsets[]={{0,-34},{0,-34},{34,0}};
        for (double zoom : {1.,1.5}) {
            map.setNativeViewPixels({(zoom-1)*.001,0},36000000*zoom*map.devicePixelRatioF(),10000/zoom);
            overlay.setSample(std::nullopt);
            const auto preview=markings(overlay);
            for (double fraction : {0.,.15,.4,.46,.5,.54,.6,.85,.96,1.01}) {
                overlay.setSample(enc::nav::simulate(route,12,duration*fraction));
                const auto frame=markings(overlay);
                for (int i=0;i<3;++i) {
                    const auto center=enc::reference::demoPoint(map,route[i])+offsets[i];
                    const QRect badge(center-QPoint(13,13),QSize(26,26));
                    QCOMPARE(frame.copy(badge),preview.copy(badge));
                    QVERIFY(qAlpha(frame.pixel(center))>0);
                }
            }
        }
    }

    // 通过命令行场景对应的入口加载两幅相邻港图，模拟过程中仍可改变视口。
    void planAndReplay()
    {
        MainWindow window;
        window.resize(1100,760);
        window.show();
        auto* map=window.findChild<enc::qt::MapView*>();
        auto* entry=window.findChild<QAbstractButton*>("simulationButton");
        auto* catalog=window.findChild<QAbstractButton*>("catalogButton");
        auto* settings=window.findChild<QAbstractButton*>("settingsButton");
        QVERIFY(entry && catalog && settings);
        QCOMPARE(entry->text(),tr("航线规划"));
        QCOMPARE(entry->accessibleName(),entry->text());
        // 直接检查可见位置，避免创建顺序正确但实际布局颠倒或越界。
        const auto orderedHeader=[&] {
            return catalog->geometry().right()<settings->x() && settings->geometry().right()<entry->x() &&
                   entry->parentWidget()->rect().contains(entry->geometry()) &&
                   window.childAt(entry->mapTo(&window,entry->rect().center()))==entry;
        };
        auto* inspection=window.findChild<QWidget*>("inspectionPanel");
        auto* zoom=window.findChild<QAbstractButton*>("zoomInButton");
        QVERIFY(map && entry && inspection && zoom);
        QVERIFY(!entry->isEnabled());
        QVERIFY(window.replayReferenceScene("simulation",true));
        auto* gl=map->findChild<QOpenGLWidget*>("nativeChartCanvas");
        QVERIFY(gl);
        QTRY_VERIFY_WITH_TIMEOUT(entry->isEnabled() && entry->isChecked() &&
            gl->property("nativeCells").toStringList().contains("US5BALBA") &&
            gl->property("nativeCells").toStringList().contains("US5BALBB"),30000);
        const auto anchor=map->rect().center();
        QTRY_VERIFY_WITH_TIMEOUT(!map->featuresAt(anchor).empty(),30000);
        auto* create=window.findChild<QAbstractButton*>("routeNew");
        QVERIFY(create && create->isVisible());
        QTest::mouseClick(create,Qt::LeftButton);
        auto* panel=window.findChild<QWidget*>("simulationPanel");
        auto* overlay=window.findChild<QWidget*>("simulationOverlay");
        auto* via=window.findChild<QAbstractButton*>("simulationVia");
        auto* undo=window.findChild<QAbstractButton*>("simulationUndo");
        auto* points=window.findChild<QAbstractButton*>("routePoints");
        auto* plan=window.findChild<QAbstractButton*>("simulationAuto");
        auto* check=window.findChild<QAbstractButton*>("simulationCheck");
        auto* play=window.findChild<QAbstractButton*>("simulationPlay");
        auto* stop=window.findChild<QAbstractButton*>("simulationStop");
        auto* speed=window.findChild<QDoubleSpinBox*>("simulationSpeed");
        auto* rate=window.findChild<QComboBox*>("simulationRate");
        auto* metrics=window.findChild<QLabel*>("simulationMetrics");
        auto* status=window.findChild<QLabel*>("simulationStatus");
        auto* save=window.findChild<QAbstractButton*>("routeSave");
        auto* edit=window.findChild<QAbstractButton*>("routeEdit");
        QVERIFY(panel && overlay && via && undo && points && plan && check && play && stop && speed &&
                rate && metrics && status && save && edit);
        QVERIFY(!window.findChild<QAbstractButton*>("routeFinish"));
        QVERIFY(!undo->isVisible() && !panel->findChild<QAbstractButton*>("simulationClear"));
        QVERIFY(panel->isVisible() && overlay->isVisible());
        QVERIFY(orderedHeader());
        QCOMPARE(status->text(),tr("点选起点"));
        QCOMPARE(play->text(),tr("模拟"));
        QVERIFY(!play->isVisible() && !save->isVisible() && !check->isVisible() && rate->isHidden());
        QVERIFY(!play->isEnabled() && !save->isEnabled() && !check->isEnabled());
        QCOMPARE(overlay->size(),map->size());
        QVERIFY(overlay->testAttribute(Qt::WA_TransparentForMouseEvents));

        // 重复落点不能生成零长度航段，也不能误开海图属性卡。
        const auto pick=[map](QPoint point) { QTest::mouseClick(map,Qt::LeftButton,Qt::NoModifier,point); };
        const auto start=anchor+QPoint(-189,-84);
        const auto turn=anchor+QPoint(-65,8);
        pick(start);
        pick(start);
        QVERIFY(!play->isEnabled() && !save->isEnabled() && !inspection->isVisible());
        auto* menu=window.findChild<QWidget*>("routePointMenu");
        QVERIFY(menu && menu->isVisible());
        QTest::keyClick(&window,Qt::Key_Escape);
        QVERIFY(menu->isHidden() && entry->isChecked());
        pick(anchor+QPoint(25,-125));
        QVERIFY(play->isEnabled() && save->isEnabled() && via->isEnabled());
        QVERIFY(!status->isVisible() && !window.findChild<QLabel*>("routeDragHint"));
        QVERIFY(metrics->text().contains(tr("预计")) && !metrics->text().contains(tr("方位")));
        QVERIFY(check->isEnabled());
        QCOMPARE(check->text(),tr("航线检查"));
        speed->setValue(18.);
        const auto direct=metrics->text();
        QTest::mouseClick(via,Qt::LeftButton);
        pick(turn);
        const auto detour=metrics->text();
        QVERIFY(!direct.isEmpty() && detour!=direct);
        // 错误的加点应保留之前的线路，支持继续加点或取消操作。
        QTest::mouseClick(via,Qt::LeftButton);
        pick(turn);
        QVERIFY(via->isChecked() && !play->isEnabled() && !save->isEnabled() && !check->isEnabled());
        QVERIFY(via->isVisible() && !play->isVisible() && !save->isVisible() && !plan->isVisible());
        pick(anchor+QPoint(-40,-19));
        QVERIFY(!via->isChecked() && save->isEnabled() && play->isEnabled());
        QVERIFY(!undo->isVisible());
        QTest::keyClick(&window,Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(metrics->text(),detour);
        // 窗口缩小时保留航线和全部操作区，地图不因面板重新布局。
        const auto shots=qEnvironmentVariable("ENC_SIMULATION_SCREENSHOTS");
        window.resize(460,380);
        QTRY_VERIFY(orderedHeader());
        const auto* count=window.findChild<QLabel*>("catalogTitle");
        QVERIFY(count && count->width()>=count->fontMetrics().horizontalAdvance(count->text()));
        QTRY_VERIFY(panel->parentWidget()->rect().contains(panel->geometry()));
        const auto* scale=window.findChild<QLabel*>("chartScale");
        QVERIFY(scale && !scale->geometry().intersects(panel->geometry()));
        for (auto* button : {points,via,plan,check,play,save}) {
            QVERIFY2(button->isVisible() && button->isEnabled() &&
                     panel->rect().contains(QRect(button->mapTo(panel,QPoint()),button->size())),
                     qPrintable(button->objectName()));
            QVERIFY2(window.childAt(button->mapTo(&window,button->rect().center()))==button,
                     qPrintable(button->objectName()));
        }
        if (!shots.isEmpty()) {
            QTest::qWait(250);
            QVERIFY(window.grab().save(shots+"/compact.png"));
        }
        window.resize(1100,760);
        QTRY_COMPARE(map->size(),overlay->size());
        QTRY_VERIFY_WITH_TIMEOUT(!map->featuresAt(anchor).empty(),30000);
        if (!shots.isEmpty()) {
            QTest::qWait(300);
            QVERIFY(window.grab().save(shots+"/plan.png"));
        }
        QTest::keyClick(&window,Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(metrics->text(),direct);
        QTest::mouseClick(via,Qt::LeftButton);
        pick(turn);
        const auto planned=markings(*overlay);
        QTest::mouseClick(zoom,Qt::LeftButton);
        QCOMPARE(metrics->text(),detour);
        QVERIFY(markings(*overlay)!=planned);
        QVERIFY(!inspection->isVisible());

        // 草稿直接试播，暂停时数据和船位必须同时冻结。恢复时等待真实抵达信号。
        QVERIFY(play->isVisible() && save->isVisible() && via->isVisible() && !rate->isVisible());
        QTest::mouseClick(play,Qt::LeftButton);
        QVERIFY(rate->isVisible() && !save->isVisible() && !via->isVisible() && !check->isEnabled());
        const int index=rate->findData(30);
        QVERIFY(index>=0);
        rate->setCurrentIndex(index);
        const auto initial=metrics->text();
        QTRY_VERIFY(metrics->text()!=initial);
        if (!shots.isEmpty()) {
            QTest::qWait(750);
            QVERIFY(window.grab().save(shots+"/play.png"));
        }
        QTest::mouseClick(play,Qt::LeftButton);
        const auto paused=metrics->text();
        const auto frozen=markings(*overlay);
        QTest::qWait(240);
        QCOMPARE(metrics->text(),paused);
        QVERIFY(markings(*overlay)==frozen);
        rate->setCurrentIndex(rate->findData(120));
        QCOMPARE(metrics->text(),paused);
        QTest::mouseClick(entry,Qt::LeftButton);
        QVERIFY(!panel->isVisible() && !overlay->isVisible());
        QTest::mouseClick(entry,Qt::LeftButton);
        QCOMPARE(metrics->text(),paused);
        QTest::mouseClick(play,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains(tr("已到达")),15000);
        QVERIFY(markings(*overlay)!=frozen);
        QTest::mouseClick(play,Qt::LeftButton);
        QVERIFY(!status->text().contains(tr("已到达")) && stop->isEnabled());
        QTest::mouseClick(stop,Qt::LeftButton);
        QCOMPARE(metrics->text(),detour);
        QVERIFY(!edit->isVisible() && points->isVisible() && !rate->isVisible());
        QVERIFY(save->isVisible() && save->isEnabled() && check->isEnabled());
        // 停止回到原来的编辑状态，仍可撤销试播前的最后一次加点。
        QTest::keyClick(&window,Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(metrics->text(),direct);
        // 从航点列表清空。切换到查图再回来时，旧撤销提示不应重现。
        QTimer clearTimer;
        connect(&clearTimer,&QTimer::timeout,this,[] {
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog) return;
            auto* clear=dialog->findChild<QAbstractButton*>("simulationClear");
            if (clear && clear->isVisible() && clear->isEnabled()) QTest::mouseClick(clear,Qt::LeftButton);
            else dialog->reject();
        });
        clearTimer.start(20);
        QTest::mouseClick(points,Qt::LeftButton);
        clearTimer.stop();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(!points->isEnabled() && !play->isEnabled() && !save->isEnabled() && undo->isVisible());
        QTest::mouseClick(entry,Qt::LeftButton);
        QVERIFY(!panel->isVisible() && !overlay->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(!map->featuresAt(anchor).empty(),30000);
        pick(anchor);
        QTRY_VERIFY(inspection->isVisible());
        QTest::mouseClick(entry,Qt::LeftButton);
        QVERIFY(!inspection->isVisible() && panel->isVisible() && !undo->isVisible());
        QTest::keyClick(&window,Qt::Key_Escape);
        QTRY_VERIFY(!entry->isChecked() && !panel->isVisible());
    }
};

QTEST_MAIN(SimulationUiTest)
#include "simulation_ui_test.moc"
