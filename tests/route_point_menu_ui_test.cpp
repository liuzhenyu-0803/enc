// 在真实港图上验证点击航点的菜单。只通过界面操作草稿，使用独立临时航线库。
#include "main_window.h"
#include "native_demo_window.h"
#include "simulation_overlay.h"
#include <QAbstractButton>
#include <QFrame>
#include <QLabel>
#include <QTemporaryDir>
#include <QtTest>
#include <cmath>

namespace {
// 通过主窗口逐层命中，避免直接发送事件给被菜单或其他控件遮住的对象。
bool reachable(QWidget* widget,QPoint pos)
{
    if (!widget || !widget->isVisible() || !widget->isEnabled()) return false;
    auto* window=widget->window();
    auto* hit=window->childAt(widget->mapTo(window,pos));
    return hit==widget || (hit && widget->isAncestorOf(hit));
}

// 只在指定了输出目录时保存真实窗口，常规测试不额外写盘。
bool capture(MainWindow& window,const QString& stage)
{
    const auto directory=qEnvironmentVariable("ENC_POINT_MENU_SCREENSHOTS");
    if (directory.isEmpty()) return true;
    QTest::qWait(200);
    return window.grab().save(directory+"/point-"+stage+".png");
}
} // namespace

// 检查标位、引线、标签共享同一航点，菜单关闭和取消重选都不改变航线。
class RoutePointMenuUiTest final : public QObject {
    Q_OBJECT
private slots:
    // 从单一起点开始，经过重选、删除和撤销，最后验证完成页和回放锁定。
    void editOnChart()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid() && qputenv("ENC_ROUTE_STORE_DIRECTORY",directory.path().toLocal8Bit()));
        QCOMPARE(qEnvironmentVariable("ENC_ROUTE_STORE_DIRECTORY"),directory.path());
        MainWindow window;
        window.resize(1240,820);
        window.show();
        auto* map=window.findChild<enc::qt::MapView*>();
        auto* metrics=window.findChild<QLabel*>("simulationMetrics");
        const auto button=[&](const char* id){return window.findChild<QAbstractButton*>(id);};
        auto* count=button("routePoints");
        auto* finish=button("routeFinish");
        auto* via=button("simulationVia");
        auto* entry=button("simulationButton");
        QVERIFY(map && metrics && count && finish && via && entry);
        const auto click=[&](const char* id) {
            auto* b=button(id);
            if (!b || !reachable(b,b->rect().center())) return false;
            QTest::mouseClick(b,Qt::LeftButton);
            return true;
        };
        const auto pick=[&](QPoint pos) {
            if (!reachable(map,pos)) return false;
            QTest::mouseClick(map,Qt::LeftButton,Qt::NoModifier,pos);
            return true;
        };
        const auto visible=[&] {
            auto* menu=window.findChild<QFrame*>("routePointMenu");
            return menu && menu->isVisible();
        };
        // 即使点击的是上方文字，也须显示小圆点本身的坐标。
        const auto showsPoint=[&](QPoint anchor) {
            auto* menu=window.findChild<QFrame*>("routePointMenu");
            if (!visible() || !menu->parentWidget()->rect().contains(menu->geometry())) return false;
            for (const auto* id:{"routePointMenuMove","routePointMenuDelete","routePointMenuClose"}) {
                auto* b=button(id);
                if (!b || !reachable(b,b->rect().center())) return false;
            }
            auto* label=menu->findChild<QLabel*>("routePointCoordinates");
            if (!label || !label->isVisible()) return false;
            const auto p=SimulationOverlay::coordinateAt(map,anchor);
            const auto text=label->text();
            return text.contains(QString::number(std::abs(p.lat),'f',6)) &&
                   text.contains(QString::number(std::abs(p.lon),'f',6)) && text.contains('N') && text.contains('W');
        };
        QVERIFY(window.replayReferenceScene("simulation",true));
        QTRY_VERIFY_WITH_TIMEOUT(entry->isChecked() && !map->featuresAt(map->rect().center()).empty(),30000);
        QVERIFY(click("routeNew"));
        map->setNativeViewPixels({-76.5772,39.21585},360.*130000*map->devicePixelRatioF(),5000);
        const auto land=enc::reference::demoPoint(*map,{-76.578977,39.216081});
        QTRY_VERIFY_WITH_TIMEOUT(enc::reference::demoHitNear(*map,land,"LNDARE",618,1),30000);
        const QPoint start(328,372),end(884,177),turn(625,472),moved(254,237);
        const auto empty=count->text();
        QVERIFY(pick(start));
        const auto one=count->text();
        QVERIFY(one!=empty && !finish->isEnabled() && !visible());
        QVERIFY(pick(start-QPoint(0,34)));
        QTRY_VERIFY(showsPoint(start));
        QVERIFY(capture(window,"start"));
        QVERIFY(pick(QPoint(1010,92)));
        QVERIFY(!visible() && count->text()==one && !finish->isEnabled());
        QVERIFY(pick(start-QPoint(0,17)));
        QTRY_VERIFY(showsPoint(start));
        QTest::keyClick(&window,Qt::Key_Escape);
        QTRY_VERIFY(!visible() && entry->isChecked());

        // 单指轻触圆点，删除唯一的起点。一次撤销即可取回原点。
        auto* device=QTest::createTouchDevice(QTouchDevice::TouchScreen);
        auto touch=QTest::touchEvent(map,device,false);
        touch.press(0,start,map).commit();
        touch.release(0,start,map).commit();
        QTRY_VERIFY(showsPoint(start));
        QVERIFY(click("routePointMenuDelete"));
        QVERIFY(!visible() && count->text()==empty && !count->isEnabled() && !finish->isEnabled());
        QVERIFY(click("simulationUndo"));
        QCOMPARE(count->text(),one);
        QVERIFY(pick(start));
        QTRY_VERIFY(showsPoint(start));

        // 重选位置可以取消，确认后仍只有一个起点。
        QVERIFY(click("routePointMenuMove"));
        QVERIFY(!visible() && via->isChecked());
        QVERIFY(click("simulationVia"));
        QVERIFY(!via->isChecked() && pick(start));
        QTRY_VERIFY(showsPoint(start));
        QVERIFY(click("routePointMenuMove"));
        QTest::keyClick(&window,Qt::Key_Escape);
        QVERIFY(!via->isChecked() && entry->isChecked() && pick(start));
        QVERIFY(click("routePointMenuMove") && pick(moved));
        QVERIFY(count->text()==one && !via->isChecked() && !finish->isEnabled());
        QVERIFY(pick(moved));
        QTRY_VERIFY(showsPoint(moved));
        QVERIFY(click("routePointMenuClose") && click("simulationUndo"));
        QVERIFY(pick(start));
        QTRY_VERIFY(showsPoint(start));
        QVERIFY(click("routePointMenuClose") && pick(end));
        const auto two=count->text();
        const auto direct=metrics->text();
        QVERIFY(two!=one && finish->isEnabled());

        // 删除中间点恢复直连。删除首尾时，递补的点须保留原坐标和正确的航序。
        QVERIFY(click("simulationVia") && pick(turn));
        const auto three=count->text();
        const auto detour=metrics->text();
        QVERIFY(three!=two && detour!=direct);
        QVERIFY(pick(turn));
        QTRY_VERIFY(showsPoint(turn));
        QVERIFY(capture(window,"via"));
        QVERIFY(click("routePointMenuDelete"));
        QCOMPARE(metrics->text(),direct);
        QCOMPARE(count->text(),two);
        auto* review=window.findChild<QLabel*>("simulationNote");
        QVERIFY(review && review->text().contains(tr("待复查")));
        QVERIFY(click("simulationUndo"));
        QCOMPARE(metrics->text(),detour);

        // 往返路线不能误删唯一转向点，否则首尾重合形成零长度航段。
        QVERIFY(pick(end) && click("routePointMenuMove") && pick(start));
        const auto roundTrip=metrics->text();
        QVERIFY(roundTrip!=detour);
        QVERIFY(pick(turn) && click("routePointMenuDelete"));
        QCOMPARE(count->text(),three);
        QCOMPARE(metrics->text(),roundTrip);
        QVERIFY(click("simulationUndo"));
        QCOMPARE(metrics->text(),detour);
        QVERIFY(pick(start));
        QTRY_VERIFY(showsPoint(start));
        QVERIFY(click("routePointMenuDelete"));
        QCOMPARE(count->text(),two);
        QVERIFY(pick(end));
        QTRY_VERIFY(showsPoint(end));
        QVERIFY(click("routePointMenuDelete"));
        QVERIFY(count->text()==one && !finish->isEnabled());
        QVERIFY(pick(turn-QPoint(0,34)));
        QTRY_VERIFY(showsPoint(turn));
        QVERIFY(click("routePointMenuClose"));
        QVERIFY(click("simulationUndo") && click("simulationUndo"));
        QCOMPARE(count->text(),three);
        QCOMPARE(metrics->text(),detour);

        // 完成和模拟时的点选不能打开编辑菜单。
        QVERIFY(click("routeFinish") && pick(start));
        QVERIFY(!visible());
        QVERIFY(click("simulationPlay") && pick(turn));
        QVERIFY(!visible());
        QVERIFY(click("simulationStop") && click("routeEdit"));
        QCOMPARE(metrics->text(),detour);
        QVERIFY(click("simulationClear"));

        // 最小窗口边缘仍要看得到完整菜单，关闭和删除都必须可以点击。
        window.resize(460,380);
        QTRY_VERIFY(map->width()==460);
        const QPoint edge(10,62);
        QVERIFY(pick(edge) && pick(edge));
        QTRY_VERIFY(showsPoint(edge));
        QVERIFY(capture(window,"compact"));
        QVERIFY(click("routePointMenuDelete"));
        QCOMPARE(count->text(),empty);
        QVERIFY(!visible());
    }
};

QTEST_MAIN(RoutePointMenuUiTest)
#include "route_point_menu_ui_test.moc"
