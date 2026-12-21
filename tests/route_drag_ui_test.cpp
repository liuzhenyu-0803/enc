// 真实港图上的鼠标拖动验收。只发送窗口事件，用图面和现有界面观察编辑结果。
#include "main_window.h"
#include "native_demo_window.h"
#include "simulation_overlay.h"
#include "route_store.h"
#include <QAbstractButton>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

namespace {
using enc::reference::demoPoint;
constexpr enc::GeoPoint west{-76.58055,39.21520},east{-76.57680,39.21730};
constexpr enc::GeoPoint crossing{-76.578977,39.216081},south{-76.57750,39.21515};

// Qt 5 的普通 mouseMove 默认不带左键状态，显式传递拖动时的坐标和按键。
void moveHeld(QWidget* map,QPoint point)
{
    QMouseEvent move(QEvent::MouseMove,QPointF(point),QPointF(map->mapToGlobal(point)),
                     Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(map,&move);
}

// 一次拖动至少送入两个位置，验证撤销以整次手势为单位。
void drag(QWidget* map,QPoint from,QPoint to)
{
    QTest::mousePress(map,Qt::LeftButton,Qt::NoModifier,from);
    moveHeld(map,(from+to)/2);
    moveHeld(map,to);
    QTest::mouseRelease(map,Qt::LeftButton,Qt::NoModifier,to);
}

// 只检查标绘层的锚点，避免底图换帧或桌面像素比影响结果。
bool marked(QWidget* overlay,QPoint point)
{
    QImage image(overlay->size(),QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    overlay->render(&image,QPoint(),QRegion(),QWidget::DrawChildren);
    return image.rect().contains(point) && qAlpha(image.pixel(point))>0;
}

// 按需留存拖动中和松手后的整窗，普通回归不写截图。
bool capture(MainWindow& window,const QString& stage)
{
    const auto directory=qEnvironmentVariable("ENC_DRAG_SCREENSHOTS");
    if (directory.isEmpty()) return true;
    QTest::qWait(200);
    return window.grab().save(directory+"/drag-"+stage+".png");
}
} // namespace

// 在同一条穿过 Ferry Point 的航线上比较移动、取消、插点和阶段锁定。
class RouteDragUiTest final : public QObject {
    Q_OBJECT
private slots:
    // 航线跨过日期线后，两边看到的标位、折线和引线都应指向原点列的同一下标。
    void datelineTargets()
    {
        enc::qt::MapView map;
        map.resize(800,600);
        map.enableNativeRendering();
        SimulationOverlay overlay(&map,nullptr);
        overlay.resize(map.size());
        const enc::Ring points{{179.98,0},{-179.999,0},{-179.98,0}};
        overlay.setRoute(points);
        for (const auto lon:{179.995,-179.995}) {
            map.setNativeViewPixels({lon,0},360.*10000*map.devicePixelRatioF(),15000);
            const auto mid=demoPoint(map,points[1]);
            for (const auto offset:{QPoint(),QPoint(0,-16),QPoint(0,-34)}) {
                const auto handle=overlay.dragTargetAt(mid+offset);
                QVERIFY(handle && !handle->insert && handle->index==1);
                QVERIFY((handle->offset+offset).manhattanLength()<1.1);
            }
            for (std::size_t i=1;i<points.size();++i) {
                const auto pos=(demoPoint(map,points[i-1])+demoPoint(map,points[i]))/2;
                const auto line=overlay.dragTargetAt(pos);
                QVERIFY(line && line->insert && line->index==i);
            }
            QVERIFY(!overlay.dragTargetAt(mid+QPoint(0,35)));
        }
    }

    // 从单起点开始，最后确认查看已保存航线和模拟时只能平移地图。
    void editOnChart()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid() && qputenv("ENC_ROUTE_STORE_DIRECTORY",directory.path().toLocal8Bit()));
        QCOMPARE(qEnvironmentVariable("ENC_ROUTE_STORE_DIRECTORY"),directory.path());
        MainWindow window;
        window.resize(1240,820);
        window.show();
        auto* map=window.findChild<enc::qt::MapView*>();
        auto* overlay=dynamic_cast<SimulationOverlay*>(window.findChild<QWidget*>("simulationOverlay"));
        auto* metrics=window.findChild<QLabel*>("simulationMetrics");
        auto* results=window.findChild<QListWidget*>("routeCheckResults");
        const auto button=[&](const char* id){return window.findChild<QAbstractButton*>(id);};
        const auto click=[&](const char* id) {
            auto* b=button(id);
            if (!b || !b->isVisible() || !b->isEnabled()) return false;
            QTest::mouseClick(b,Qt::LeftButton);
            return true;
        };
        auto* count=button("routePoints");
        auto* check=button("simulationCheck");
        auto* save=button("routeSave");
        auto* play=button("simulationPlay");
        auto* entry=button("simulationButton");
        QVERIFY(map && overlay && metrics && check && results && count && save && play && entry);
        QVERIFY(window.replayReferenceScene("simulation",true));
        QTRY_VERIFY_WITH_TIMEOUT(entry->isChecked() && !map->featuresAt(map->rect().center()).empty(),30000);
        QVERIFY(click("routeNew"));
        map->setNativeViewPixels({-76.5772,39.21585},360.*130000*map->devicePixelRatioF(),5000);
        QTRY_VERIFY_WITH_TIMEOUT(enc::reference::demoHitNear(*map,demoPoint(*map,crossing),"LNDARE",618,1),30000);
        const auto a=demoPoint(*map,west),b=demoPoint(*map,east),turn=demoPoint(*map,south);
        const auto pick=[&](QPoint p){QTest::mouseClick(map,Qt::LeftButton,Qt::NoModifier,p);};

        // 一个起点也能拖动。握住标签时应保留原来的 34 像素引线偏移。
        const auto first=a+QPoint(118,-38),second=a+QPoint(81,-122);
        pick(first);
        drag(map,first,second);
        QVERIFY(marked(overlay,second) && !marked(overlay,first));
        const QPoint badge(0,-34);
        QTest::mousePress(map,Qt::LeftButton,Qt::NoModifier,second+badge);
        moveHeld(map,a+badge);
        QVERIFY(capture(window,"start"));
        QTest::mouseRelease(map,Qt::LeftButton,Qt::NoModifier,a+badge);
        QVERIFY(marked(overlay,a) && !marked(overlay,second));
        QCOMPARE(demoPoint(*map,west),a);
        QVERIFY(!save->isEnabled() && !play->isEnabled());
        pick(b);
        QVERIFY(save->isEnabled() && play->isEnabled());
        const auto direct=metrics->text();
        const auto two=count->text();
        const auto shifted=b+QPoint(117,62);
        drag(map,b,shifted);
        QVERIFY(metrics->text()!=direct && marked(overlay,shifted));
        QCOMPARE(count->text(),two);
        auto* undo=button("simulationUndo");
        QVERIFY(undo && !undo->isVisible());
        QTest::keyClick(&window,Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(metrics->text(),direct);

        // 触屏单指沿用编辑路径，第二指落下则恢复原稿并交还地图处理双指缩放。
        auto* device=QTest::createTouchDevice(QTouchDevice::TouchScreen);
        auto touch=QTest::touchEvent(map,device,false);
        touch.press(0,b,map).commit();
        touch.move(0,shifted,map).commit();
        touch.release(0,shifted,map).commit();
        QVERIFY(metrics->text()!=direct && marked(overlay,shifted));
        QTest::keyClick(&window,Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(metrics->text(),direct);
        const auto pixels=map->nativeView().worldPixels;
        touch.press(0,b,map).commit();
        touch.move(0,shifted,map).commit();
        QVERIFY(metrics->text()!=direct);
        touch.stationary(0).press(1,shifted+QPoint(75,0),map).commit();
        QCOMPARE(metrics->text(),direct);
        touch.stationary(0).move(1,shifted+QPoint(115,0),map).commit();
        touch.release(0,shifted,map).release(1,shifted+QPoint(115,0),map).commit();
        QVERIFY(map->nativeView().worldPixels>pixels);
        map->setNativeViewPixels({-76.5772,39.21585},pixels,5000);
        QTRY_VERIFY_WITH_TIMEOUT(enc::reference::demoHitNear(*map,demoPoint(*map,crossing),"LNDARE",618,1),30000);

        // 已有报告时，Esc 必须完整回滚，随后的左键释放也不能补交修改或退出规划。
        QVERIFY(click("simulationCheck"));
        QVERIFY(click("routeCheckParameters"));
        auto* draft=window.findChild<QDoubleSpinBox*>("routeDraft");
        auto* allowance=window.findChild<QDoubleSpinBox*>("routeAllowance");
        auto* corridor=window.findChild<QDoubleSpinBox*>("routeCorridor");
        QVERIFY(draft && allowance && corridor);
        draft->setValue(2.);
        allowance->setValue(.5);
        corridor->setValue(15.);
        QVERIFY(click("routeCheckRun"));
        const auto land=demoPoint(*map,crossing);
        QTRY_VERIFY_WITH_TIMEOUT(results->count()>0 && overlay->riskAt(land)>=0,30000);
        QVERIFY(click("routeCheckClose"));
        const auto report=check->toolTip();
        QVERIFY(report.contains(tr("危险")));
        QTest::mousePress(map,Qt::LeftButton,Qt::NoModifier,b);
        moveHeld(map,shifted);
        QTRY_VERIFY(metrics->text()!=direct);
        QTest::keyClick(&window,Qt::Key_Escape);
        QTest::mouseRelease(map,Qt::LeftButton,Qt::NoModifier,shifted);
        QVERIFY(entry->isChecked() && results->count()>0 && overlay->riskAt(land)>=0);
        QCOMPARE(check->toolTip(),report);
        QCOMPARE(metrics->text(),direct);
        // 两端重叠会产生零长度航段，松手应回到上次有效的位置。
        drag(map,b,a);
        QCOMPARE(metrics->text(),direct);
        QVERIFY(results->count()>0 && overlay->riskAt(land)>=0);
        drag(map,b,QPoint(-20,70));
        QCOMPARE(metrics->text(),direct);
        QCOMPARE(check->toolTip(),report);
        QVERIFY(results->count()>0 && overlay->riskAt(land)>=0);

        // 拖起航段后，两次移动都应预览新的距离与用时，直到松手才提交一个途经点。
        const auto middle=(a+b)/2;
        QTest::mousePress(map,Qt::LeftButton,Qt::NoModifier,middle);
        moveHeld(map,(middle+turn)/2);
        QTRY_VERIFY(metrics->text()!=direct);
        const auto preview=metrics->text();
        moveHeld(map,turn);
        QTRY_VERIFY(metrics->text()!=preview);
        const auto detour=metrics->text();
        for (const auto& pattern:{QStringLiteral("[0-9.]+ (海里|米)"),QStringLiteral("[0-9]+:[0-9]+:[0-9]+")}) {
            const QRegularExpression value(pattern);
            const auto before=value.match(direct).captured(),after=value.match(detour).captured();
            QVERIFY(!before.isEmpty() && !after.isEmpty() && before!=after);
        }
        // 跨过一轮每秒触发的目录检查，未变化的目录快照不能中断拖动。
        QTest::qWait(1350);
        QCOMPARE(metrics->text(),detour);
        QVERIFY(capture(window,"preview"));
        QTest::mouseRelease(map,Qt::LeftButton,Qt::NoModifier,turn);
        QCOMPARE(metrics->text(),detour);
        QVERIFY(marked(overlay,turn) && count->text()!=two);
        QCOMPARE(results->count(),0);
        QCOMPARE(overlay->riskAt(land),-1);
        QVERIFY(check->isVisible() && check->isEnabled());
        QCOMPARE(check->text(),tr("航线检查"));
        QCOMPARE(check->toolTip(),tr("待复查"));
        QVERIFY(capture(window,"after"));

        // 拖动已有途经点不新增航点。两次撤销依次恢复插点后的形状和原直线。
        const auto three=count->text();
        const auto moved=turn+QPoint(110,48);
        drag(map,turn,moved);
        QVERIFY(metrics->text()!=detour && marked(overlay,moved));
        QCOMPARE(count->text(),three);
        QTest::keyClick(&window,Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(metrics->text(),detour);
        QTest::keyClick(&window,Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(metrics->text(),direct);
        QCOMPARE(count->text(),two);
        QCOMPARE(demoPoint(*map,west),a);

        // 拖空白区域只移动相机。保存后和回放时，每次按新的投影位置尝试拖动标位。
        drag(map,QPoint(895,175),QPoint(956,213));
        QTRY_VERIFY(demoPoint(*map,west)!=a);
        QCOMPARE(metrics->text(),direct);
        auto* name=window.findChild<QLineEdit*>("routeName");
        QVERIFY(name && name->isVisible());
        name->setText(tr("港内直线"));
        QVERIFY(click("routeSave"));
        QVERIFY(!save->isVisible() && !count->isVisible());
        QCOMPARE(metrics->text(),direct);
        auto locked=demoPoint(*map,west);
        drag(map,locked,locked+QPoint(65,-70));
        QCOMPARE(metrics->text(),direct);
        QVERIFY(click("simulationPlay"));
        locked=demoPoint(*map,east);
        drag(map,locked,locked+QPoint(72,57));
        QVERIFY(click("simulationStop"));
        QCOMPARE(metrics->text(),direct);
        QVERIFY(!save->isVisible() && !count->isVisible());
        QVERIFY(click("routeEdit"));
        QCOMPARE(count->text(),two);
        QCOMPARE(metrics->text(),direct);
    }

    // 拖动自动点后，只有被拖动的点转为用户指定点。撤销和保存各自遵循原有版本规则。
    void dragSavedTurn()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid() && qputenv("ENC_ROUTE_STORE_DIRECTORY",directory.path().toLocal8Bit()));
        QCOMPARE(qEnvironmentVariable("ENC_ROUTE_STORE_DIRECTORY"),directory.path());
        RouteStore store;
        SavedRoute route;
        route.name=tr("港内转向");
        route.points={west,{-76.5786,39.21512},south,east};
        route.generated={false,true,true,false};
        QString error;
        QVERIFY(store.save(route,error));
        MainWindow window;
        window.resize(1240,820);
        window.show();
        auto* map=window.findChild<enc::qt::MapView*>();
        auto* state=window.findChild<QLabel*>("routeSaveState");
        const auto click=[&](const char* id) {
            auto* b=window.findChild<QAbstractButton*>(id);
            if (!b || !b->isEnabled() || !b->isVisible()) return false;
            QTest::mouseClick(b,Qt::LeftButton);
            return true;
        };
        QVERIFY(map && state && window.replayReferenceScene("simulation",true));
        QTRY_VERIFY_WITH_TIMEOUT(!map->featuresAt(map->rect().center()).empty(),30000);
        QVERIFY(click("routeOpen") && click("routeEdit"));
        map->setNativeViewPixels({-76.5772,39.21585},360.*130000*map->devicePixelRatioF(),5000);
        const auto from=demoPoint(*map,south);
        const auto to=from+QPoint(47,-70);
        drag(map,from,to);
        QCOMPARE(state->text(),tr("已修改"));
        const auto unchanged=store.list(error);
        QVERIFY(unchanged.size()==1 && unchanged.front().revision==route.revision);
        QTest::keyClick(&window,Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(state->text(),tr("已保存"));
        drag(map,from,to);
        QVERIFY(click("routeSave"));
        QCOMPARE(state->text(),tr("已保存"));
        const auto records=store.list(error);
        QVERIFY(records.size()==1 && records.front().id==route.id);
        const auto& saved=records.front();
        QVERIFY(saved.generated==std::vector<bool>({false,true,false,false}));
        QCOMPARE(demoPoint(*map,saved.points.at(2)),to);
    }
};

QTEST_MAIN(RouteDragUiTest)
#include "route_drag_ui_test.moc"
