// 通过 PC 航线规划入口，在真实 S-57 港图上验证自动规划的候选、采用和回退。
#include "main_window.h"
#include "native_demo_window.h"
#include "simulation_overlay.h"
#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QListWidget>
#include <QScrollArea>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>
#include <memory>

namespace {
using enc::reference::demoPoint;

// US5BALBA 西侧起点至终点穿陆。东侧起点至同一终点经过有水深记录的开阔水域。
constexpr enc::GeoPoint west{-76.58055,39.21520};
constexpr enc::GeoPoint east{-76.57700,39.21515};
constexpr enc::GeoPoint finish{-76.57680,39.21730};
constexpr enc::GeoPoint crossing{-76.578977,39.216081}; // LNDARE #618

// 仅向用户可操作的按钮发送点击，避免遮挡或滚动出界时误通过。
bool reachable(QWidget* control)
{
    auto* window=control->window();
    auto* hit=window->childAt(control->mapTo(window,control->rect().center()));
    return control->isVisible() && control->isEnabled() && (hit==control || control->isAncestorOf(hit));
}
} // namespace

// 每例都从空白草稿进入同一视野，海图加载和后台计算均等待实际完成信号。
class AutoRouteUiTest final : public QObject {
    Q_OBJECT
    QTemporaryDir routeDirectory;
    std::unique_ptr<MainWindow> window;
    enc::qt::MapView* map;
    QWidget *panel,*overlay;
    QAbstractButton *open,*run,*apply,*discard,*review,*save,*play,*stop,*parameters,*points;
    QDoubleSpinBox *draft,*allowance,*corridor;
    QLabel *message,*metrics;

    // 图层透明度只反映标绘，不依赖海图配色、字形或 OpenGL 换帧。
    bool marked(enc::GeoPoint point) const
    {
        QImage image(overlay->size(),QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        overlay->render(&image,QPoint(),QRegion(),QWidget::DrawChildren);
        const auto pixel=demoPoint(*map,point);
        return image.rect().contains(pixel) && qAlpha(image.pixel(pixel))>0;
    }

    // 保留与手工检查测试相同的视图比例，在不同像素比下按经纬度落点。
    void pick(enc::GeoPoint point)
    {
        QTest::mouseClick(map,Qt::LeftButton,Qt::NoModifier,demoPoint(*map,point));
    }

    // 失败后可返回，成功时可预览。两条路径都结束后再读取状态文案。
    bool finished() const
    {
        return reachable(apply) || (reachable(run) && !run->text().contains(tr("取消")));
    }

    // 与用户一样从参数摘要展开表单，不对隐藏的输入框直接写值。
    bool expandParameters() const
    {
        if (!parameters->isChecked()) {
            if (!QTest::qWaitFor([&]{return reachable(parameters);})) return false;
            QTest::mouseClick(parameters,Qt::LeftButton);
        }
        return QTest::qWaitFor([&]{return reachable(draft) && reachable(allowance) && reachable(corridor);});
    }

    // 采用后核对实际航点来源，避免依赖自动规划面板上的说明文案。
    bool hasRequiredTurns(int expected)
    {
        if (!reachable(points)) return false;
        bool matched=false;
        QTimer timer;
        connect(&timer,&QTimer::timeout,this,[&] {
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog) return;
            auto* list=dialog->findChild<QListWidget*>("routePointList");
            if (list) {
                const int specified=list->findItems(tr("指定途经点"),Qt::MatchStartsWith).size();
                const int generated=list->findItems(tr("自动转向点"),Qt::MatchStartsWith).size();
                matched=specified==expected && generated>0 && specified+generated==list->count()-2;
            }
            dialog->reject();
        });
        timer.start(20);
        QTest::mouseClick(points,Qt::LeftButton);
        return matched && QTest::qWaitForWindowActive(window.get());
    }

    // 普通回归不落盘，人工核对时才采集整个窗口。
    bool capture(const QString& name) const
    {
        const auto directory=qEnvironmentVariable("ENC_AUTO_ROUTE_SCREENSHOTS");
        if (directory.isEmpty()) return true;
        QTest::qWait(220);
        return window->grab().save(directory+"/"+name+".png");
    }

private slots:
    // 在打开第一个窗口前隔离本机航线库，意外的保存操作也不会影响真实航线。
    void initTestCase()
    {
        QVERIFY(routeDirectory.isValid() && qputenv("ENC_ROUTE_STORE_DIRECTORY",routeDirectory.path().toLocal8Bit()));
        QCOMPARE(qEnvironmentVariable("ENC_ROUTE_STORE_DIRECTORY"),routeDirectory.path());
    }

    // 场景须命中指定源记录，防止空白底图或误用邻图。
    void init()
    {
        window=std::make_unique<MainWindow>();
        window->resize(1240,820);
        window->show();
        map=window->findChild<enc::qt::MapView*>();
        auto* entry=window->findChild<QAbstractButton*>("simulationButton");
        open=window->findChild<QAbstractButton*>("simulationAuto");
        panel=window->findChild<QWidget*>("routeCheckPanel");
        overlay=window->findChild<QWidget*>("simulationOverlay");
        run=window->findChild<QAbstractButton*>("routePlanRun");
        parameters=window->findChild<QAbstractButton*>("routeCheckParameters");
        points=window->findChild<QAbstractButton*>("routePoints");
        apply=window->findChild<QAbstractButton*>("routePlanApply");
        discard=window->findChild<QAbstractButton*>("routePlanDiscard");
        draft=window->findChild<QDoubleSpinBox*>("routeDraft");
        allowance=window->findChild<QDoubleSpinBox*>("routeAllowance");
        corridor=window->findChild<QDoubleSpinBox*>("routeCorridor");
        message=window->findChild<QLabel*>("routePlanStatus");
        metrics=window->findChild<QLabel*>("simulationMetrics");
        review=window->findChild<QAbstractButton*>("simulationCheck");
        save=window->findChild<QAbstractButton*>("routeSave");
        play=window->findChild<QAbstractButton*>("simulationPlay");
        stop=window->findChild<QAbstractButton*>("simulationStop");
        QVERIFY(map && entry && open && panel && overlay && run && parameters && points && apply && discard &&
                draft && allowance && corridor && message && metrics && review && save && play && stop);
        QVERIFY(window->replayReferenceScene("simulation",true));
        QTRY_VERIFY_WITH_TIMEOUT(entry->isChecked() && !map->featuresAt(map->rect().center()).empty(),30000);
        auto* create=window->findChild<QAbstractButton*>("routeNew");
        QVERIFY(create && reachable(create));
        QTest::mouseClick(create,Qt::LeftButton);
        map->setNativeViewPixels({-76.5772,39.21585},360.*130000*map->devicePixelRatioF(),5000);
        QTRY_VERIFY_WITH_TIMEOUT(enc::reference::demoHitNear(*map,demoPoint(*map,crossing),"LNDARE",618,1),30000);
        QVERIFY(!open->isEnabled());
    }

    // 销毁宿主，下一例不能继承已填船况、候选或已发布报告。
    void cleanup()
    {
        window.reset();
    }

    // 新建时使用小艇预设，不经手填直接生成候选。改值后跨面板和重开都沿用同一草稿。
    void smallBoatDefaults()
    {
        pick(east);
        pick(finish);
        QTRY_VERIFY(reachable(open));
        QTest::mouseClick(open,Qt::LeftButton);
        auto* beam=window->findChild<QDoubleSpinBox*>("routeBeam");
        auto* air=window->findChild<QDoubleSpinBox*>("routeAirDraft");
        auto* reserve=window->findChild<QDoubleSpinBox*>("routeOverheadMargin");
        QVERIFY(beam && air && reserve);
        QTRY_VERIFY(reachable(run) && reachable(parameters));
        QVERIFY(!parameters->isChecked() && !draft->isVisible() && !beam->isVisible());
        QVERIFY(parameters->text().contains("1.00") && parameters->text().contains("3.25"));
        QVERIFY(!message->isVisible() || message->text().isEmpty());
        const int foldedHeight=panel->height();
        QVERIFY(capture("auto-summary"));
        QVERIFY(expandParameters());
        QTRY_VERIFY(reachable(beam) && reachable(air) && reachable(reserve));
        QVERIFY(panel->height()>foldedHeight+80);
        QCOMPARE(draft->value(),.80);
        QCOMPARE(allowance->value(),.20);
        QCOMPARE(corridor->value(),2.);
        QCOMPARE(beam->value(),2.50);
        QCOMPARE(air->value(),1.60);
        QCOMPARE(reserve->value(),.50);
        auto* shortLeg=window->findChild<QDoubleSpinBox*>("routeShortLegMeters");
        QVERIFY(shortLeg && shortLeg->isVisible());
        QCOMPARE(shortLeg->value(),460.);
        shortLeg->setValue(0.);
        QCOMPARE(shortLeg->text(),QStringLiteral("关闭"));
        QVERIFY(parameters->isChecked());
        QTest::mouseClick(parameters,Qt::LeftButton);
        QTRY_VERIFY(!shortLeg->isVisible() && panel->height()==foldedHeight && reachable(run));
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finished(),30000);
        QVERIFY2(reachable(apply),qPrintable(message->text()));
        QTest::mouseClick(discard,Qt::LeftButton);
        QTRY_VERIFY(reachable(review));
        QTest::mouseClick(review,Qt::LeftButton);
        QVERIFY(expandParameters());
        QVERIFY(!shortLeg->isVisible());
        draft->setValue(.65);
        reserve->setValue(0.);
        QTest::keyClick(window.get(),Qt::Key_Escape);
        QTRY_VERIFY(!panel->isVisible() && reachable(open));
        QTest::mouseClick(open,Qt::LeftButton);
        QTRY_VERIFY(reachable(run));
        QVERIFY(!parameters->isChecked() && parameters->text().contains("0.85"));
        QCOMPARE(draft->value(),.65);
        QCOMPARE(reserve->value(),0.);
        QCOMPARE(shortLeg->value(),0.);
    }

    // 同一条穿陆直线先因水深阈值过高失败，再用符合起终点条件的参数规划。
    void detourAndReplay()
    {
        pick(west);
        QVERIFY(!open->isEnabled());
        pick(finish);
        const auto original=metrics->text();
        QVERIFY(marked(crossing));
        QTRY_VERIFY(reachable(open));
        QTest::mouseClick(open,Qt::LeftButton);
        QVERIFY(expandParameters());
        QVERIFY(!play->isEnabled() && !save->isEnabled());
        draft->setValue(draft->minimum());
        QVERIFY(!run->isEnabled());
        auto* beam=window->findChild<QDoubleSpinBox*>("routeBeam");
        QVERIFY(beam);
        beam->setValue(beam->minimum());
        // US5BALBA #381 的图载上限为 9.10 米，9.50 米阈值能够确认过浅。
        draft->setValue(9.);
        allowance->setValue(.5);
        corridor->setValue(0.);
        QVERIFY(!run->isEnabled());
        corridor->setValue(15.);
        QTRY_VERIFY(reachable(run));
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finished(),30000);
        QVERIFY2(!reachable(apply) && message->text().contains(tr("起点")) &&
                 message->text().contains(tr("图载水深不足")),qPrintable(message->text()));
        QCOMPARE(metrics->text(),original);
        QVERIFY(marked(crossing));
        QVERIFY(capture("auto-failure"));

        // 同一次事件分发内取消，避免取决于海图解码速度。重跑后只接受新任务的候选。
        QVERIFY(expandParameters());
        draft->setValue(2.);
        QTRY_VERIFY(reachable(run));
        run->click();
        QVERIFY(run->isEnabled() && run->text().contains(tr("取消")));
        run->click();
        QTRY_VERIFY(reachable(run) && !run->text().contains(tr("取消")));
        QVERIFY(!reachable(apply) && marked(crossing));
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finished(),30000);
        QVERIFY2(reachable(apply) && reachable(discard),qPrintable(message->text()));
        QCOMPARE(metrics->text(),original);
        QVERIFY(!play->isEnabled() && !save->isEnabled());
        QVERIFY(marked(west) && marked(finish) && !marked(crossing));
        QVERIFY(capture("auto-preview"));
        auto* compare=window->findChild<QAbstractButton*>("routePlanCompare");
        auto* fit=window->findChild<QAbstractButton*>("routePlanFit");
        QVERIFY(compare && fit);
        QTRY_VERIFY(reachable(compare) && reachable(fit));
        QTest::mousePress(compare,Qt::LeftButton);
        QVERIFY(marked(crossing));
        QTest::mouseRelease(compare,Qt::LeftButton);
        QVERIFY(!marked(crossing));

        // 放弃后旧航线仍可继续编辑，参数保留。再次计算的结果须显式采用。
        QTest::mouseClick(discard,Qt::LeftButton);
        QTRY_VERIFY(!panel->isVisible() && reachable(open));
        QCOMPARE(metrics->text(),original);
        QVERIFY(marked(crossing) && reachable(play) && reachable(save));
        QTest::mouseClick(open,Qt::LeftButton);
        QTRY_VERIFY(reachable(run));
        QCOMPARE(draft->value(),2.);
        QCOMPARE(corridor->value(),15.);
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finished(),30000);
        QVERIFY2(reachable(apply),qPrintable(message->text()));
        QTest::mouseClick(apply,Qt::LeftButton);
        QTRY_VERIFY(!panel->isVisible() && metrics->text()!=original);
        QVERIFY(marked(west) && marked(finish) && !marked(crossing));
        QCOMPARE(review->text(),tr("航线检查"));
        QVERIFY2(review->toolTip().contains(tr("未发现匹配项")) || review->toolTip().contains(tr("已复查")),
                 qPrintable(review->toolTip()));
        QVERIFY(reachable(review) && reachable(play) && reachable(save));
        QVERIFY(capture("auto-applied"));
        // 历史自动点可重新搜索，不能冒充锁定的途经点。手工追加的点则必须保留。
        QVERIFY(hasRequiredTurns(0));
        QTest::mouseClick(open,Qt::LeftButton);
        QTRY_VERIFY(reachable(run));
        QVERIFY(!draft->isVisible() && !parameters->isChecked());
        QTest::keyClick(window.get(),Qt::Key_Escape);
        auto* via=window->findChild<QAbstractButton*>("simulationVia");
        auto* undo=window->findChild<QAbstractButton*>("simulationUndo");
        QVERIFY(via && undo);
        QTRY_VERIFY(reachable(via));
        const auto withoutVia=metrics->text();
        QTest::mouseClick(via,Qt::LeftButton);
        pick(east);
        const auto withVia=metrics->text();
        QVERIFY(marked(east) && withVia!=withoutVia);
        QTest::mouseClick(open,Qt::LeftButton);
        QTRY_VERIFY(reachable(run));
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finished(),30000);
        QVERIFY2(reachable(apply),qPrintable(message->text()));
        QTest::mouseClick(apply,Qt::LeftButton);
        QTRY_VERIFY(reachable(via) && !undo->isVisible() && marked(east));
        QVERIFY(hasRequiredTurns(1));
        QTest::keyClick(window.get(),Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(metrics->text(),withVia);
        QTest::keyClick(window.get(),Qt::Key_Z,Qt::ControlModifier);

        // 采用后的实际航线能播放到终点。一次撤销恢复整条原稿，再次撤销才去掉原终点。
        auto* status=window->findChild<QLabel*>("simulationStatus");
        auto* rate=window->findChild<QComboBox*>("simulationRate");
        QVERIFY(status && rate);
        const auto planned=metrics->text();
        QTRY_VERIFY(reachable(play) && reachable(save) && reachable(via));
        QTest::mouseClick(play,Qt::LeftButton);
        QVERIFY(!save->isVisible() && !via->isVisible());
        rate->setCurrentIndex(rate->findData(120));
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains(tr("已到达")),15000);
        QTRY_VERIFY(reachable(stop));
        QTest::mouseClick(stop,Qt::LeftButton);
        QCOMPARE(metrics->text(),planned);
        QTRY_VERIFY(reachable(via) && reachable(save) && !undo->isVisible());
        QTest::keyClick(window.get(),Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(metrics->text(),original);
        QVERIFY(marked(crossing));
        QTest::keyClick(window.get(),Qt::Key_Z,Qt::ControlModifier);
        QVERIFY(!open->isEnabled() && !play->isEnabled() && !save->isEnabled());
    }

    // 独立样例只预填输入。使用与空白场景相同的规划入口，取景后可以对比和放弃。
    void exampleScene()
    {
        QVERIFY(window->replayReferenceScene("auto-route",true));
        QTRY_VERIFY(reachable(run));
        // 示例未填过桥参数，仍能直接按摘要中的水深和侧距运行。
        QVERIFY(!parameters->isChecked() && !draft->isVisible());
        QVERIFY(parameters->text().contains("2.50") && parameters->text().contains("15"));
        QVERIFY(message->isVisible() && message->text().contains(tr("桥梁")));
        QCOMPARE(draft->value(),2.);
        QCOMPARE(allowance->value(),.5);
        QCOMPARE(corridor->value(),15.);
        QVERIFY(!reachable(apply));
        QTRY_VERIFY(marked(crossing));
        QVERIFY(capture("auto-input"));
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finished(),30000);
        QVERIFY2(reachable(apply),qPrintable(message->text()));
        auto* fit=window->findChild<QAbstractButton*>("routePlanFit");
        QVERIFY(fit);
        QTRY_VERIFY(reachable(fit));
        QTest::mouseClick(fit,Qt::LeftButton);
        QTRY_VERIFY(marked(west) && marked(finish) && !marked(crossing));
        QVERIFY(capture("auto-example"));
        QTest::keyClick(window.get(),Qt::Key_Escape);
        QTRY_VERIFY(!panel->isVisible() && marked(crossing));
    }

    // 保留截图中的近岸起点，终点设在桥前。明确过浅时仍拦截，区间跨阈值时绕陆。
    void depthRange()
    {
        map->setNativeViewPixels({-76.39,38.956},360.*3450*map->devicePixelRatioF(),93000);
        auto* beam=window->findChild<QDoubleSpinBox*>("routeBeam");
        auto* air=window->findChild<QDoubleSpinBox*>("routeAirDraft");
        auto* reserve=window->findChild<QDoubleSpinBox*>("routeOverheadMargin");
        auto* evidence=window->findChild<QLabel*>("routePlanDetail");
        auto* choices=window->findChild<QComboBox*>("routePlanDepth");
        auto* locate=window->findChild<QAbstractButton*>("routePlanLocate");
        auto* compare=window->findChild<QAbstractButton*>("routePlanCompare");
        auto* check=window->findChild<QAbstractButton*>("routePlanCheckOriginal");
        auto* move=window->findChild<QAbstractButton*>("routePlanMove");
        auto* list=window->findChild<QListWidget*>("routeCheckResults");
        auto* detail=window->findChild<QLabel*>("routeCheckDetail");
        QVERIFY(beam && air && reserve && evidence && check && move && list && detail);
        QVERIFY(choices && locate && compare);
        pick({-76.48684,38.91588});
        pick({-76.395,38.96});
        const auto original=metrics->text();
        QTRY_VERIFY(reachable(open));
        QTest::mouseClick(open,Qt::LeftButton);
        QVERIFY(expandParameters());
        draft->setValue(5.3);
        allowance->setValue(.2);
        corridor->setValue(2.);
        beam->setValue(5.);
        air->setValue(10.);
        reserve->setValue(10.);
        QTRY_VERIFY(reachable(run));
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finished(),30000);
        QVERIFY2(message->text().contains(tr("起点")) && message->text().contains(tr("图载水深不足")),
                 qPrintable(message->text()));
        QTRY_VERIFY(!reachable(apply) && !choices->isVisible() && reachable(check) && reachable(move));
        QTest::mouseClick(check,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(list->isVisible() && list->currentItem(),30000);
        QVERIFY2(detail->text().contains("#1317") && detail->text().contains("5.50"),qPrintable(detail->text()));
        QVERIFY(expandParameters());
        draft->setValue(1.);
        QTRY_VERIFY(!list->isVisible() && !reachable(check) && !reachable(move));
        QTest::keyClick(window.get(),Qt::Key_Escape);
        QTRY_VERIFY(!panel->isVisible() && reachable(open));
        QTest::mouseClick(open,Qt::LeftButton);
        QTRY_VERIFY(reachable(run));
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finished(),30000);
        QVERIFY2(reachable(apply) && message->text().contains(tr("水深待核实")),qPrintable(message->text()));
        QVERIFY(apply->text().contains(tr("待核实")) && !reachable(check) && !reachable(move));
        QTRY_VERIFY(reachable(choices) && reachable(locate) && reachable(compare));
        QVERIFY(choices->currentText().contains(tr("第 1 段")));
        const auto showsDepth=[](const QString& text) {
            return text.contains("US3MD1AA") && text.contains("#1317") && text.contains("DEPARE") &&
                   text.contains("0.00") && text.contains("5.40") && text.contains("1.20");
        };
        QVERIFY2(showsDepth(evidence->text()),qPrintable(evidence->text()));
        QVERIFY(!evidence->text().contains(tr("避开")) && evidence->text().contains(tr("橙色点线")));
        QCOMPARE(metrics->text(),original);
        QVERIFY(capture("depth-range"));
        QTest::mousePress(compare,Qt::LeftButton);
        QVERIFY(message->text().contains(tr("正在对比")));
        QTest::mouseRelease(compare,Qt::LeftButton);
        QTRY_VERIFY(message->text().contains(tr("水深待核实")) && showsDepth(evidence->text()));
        QTest::mouseClick(locate,Qt::LeftButton);
        QTRY_VERIFY(reachable(apply));
        QTest::mouseClick(apply,Qt::LeftButton);
        QTRY_VERIFY(!panel->isVisible() && reachable(review) && metrics->text()!=original);
        QCOMPARE(review->text(),tr("航线检查"));
        QVERIFY2(review->toolTip().contains(tr("水深待核实")) && !review->toolTip().contains(tr("已复查")),qPrintable(review->toolTip()));
        QTest::mouseClick(review,Qt::LeftButton);
        QTRY_VERIFY(list->isVisible() && list->currentItem());
        QVERIFY2(showsDepth(detail->text()),qPrintable(detail->text()));
        QVERIFY(list->currentItem()->text().contains(tr("待核实")));
        QVERIFY(list->findItems(tr("穿陆"),Qt::MatchContains).isEmpty());
        QVERIFY(capture("depth-report"));
        // 采用后可直接试播，回放期间仍能看到原有风险，结束后可重新打开报告。
        QTest::keyClick(window.get(),Qt::Key_Escape);
        QTRY_VERIFY(!panel->isVisible() && reachable(play) && review->toolTip().contains(tr("待核实")));
        QTest::mouseClick(play,Qt::LeftButton);
        auto* replayCheck=window->findChild<QLabel*>("replayCheckStatus");
        QTRY_VERIFY(reachable(stop) && !review->isVisible() && replayCheck && replayCheck->isVisible());
        QVERIFY(replayCheck->text().contains(tr("待核实")));
        QTest::mouseClick(stop,Qt::LeftButton);
        QTRY_VERIFY(reachable(review) && reachable(save) && !replayCheck->isVisible());
        QCOMPARE(review->text(),tr("航线检查"));
        QTest::mouseClick(review,Qt::LeftButton);
        QTRY_VERIFY(list->isVisible() && showsDepth(detail->text()));
    }

    // 同一水深区内的两段应分别可选。放弃待核实候选后仍可回放已检查的人工草稿。
    void uncertainDraftReplay()
    {
        map->setNativeViewPixels({-76.4854,38.9165},360.*110000*map->devicePixelRatioF(),5000);
        const enc::GeoPoint start{-76.48684,38.91588};
        pick(start);
        pick({-76.48384,38.91718});
        auto* via=window->findChild<QAbstractButton*>("simulationVia");
        auto* choices=window->findChild<QComboBox*>("routePlanDepth");
        auto* drawing=dynamic_cast<SimulationOverlay*>(overlay);
        QVERIFY(via && choices && drawing);
        QTRY_VERIFY(reachable(via));
        QTest::mouseClick(via,Qt::LeftButton);
        pick({-76.48534,38.91653});
        const auto original=metrics->text();
        auto* inspect=window->findChild<QAbstractButton*>("routeCheckRun");
        QVERIFY(inspect && reachable(review));
        QTest::mouseClick(review,Qt::LeftButton);
        QTRY_VERIFY(reachable(inspect));
        QVERIFY(!draft->isVisible() && !parameters->isChecked());
        QTest::mouseClick(inspect,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(review->toolTip().contains(tr("待核实")),30000);
        QTest::keyClick(window.get(),Qt::Key_Escape);
        QTRY_VERIFY(reachable(open));
        // 原稿的两段都在水深待核实区，开面板与放弃候选后仍能点中原记录。
        const auto originalRisk=drawing->riskAt(demoPoint(*map,start));
        QVERIFY(originalRisk>=0);
        QTest::mouseClick(open,Qt::LeftButton);
        QTRY_VERIFY(reachable(run));
        QCOMPARE(drawing->riskAt(demoPoint(*map,start)),originalRisk);
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finished(),30000);
        QVERIFY2(message->text().contains(tr("待核实")) && reachable(apply),qPrintable(message->text()));
        QTRY_VERIFY(reachable(choices) && choices->count()>=2);
        QCOMPARE(drawing->riskAt(demoPoint(*map,start)),choices->currentData().toInt());
        choices->setCurrentIndex(choices->count()-1);
        QVERIFY(!choices->currentText().contains(tr("第 1 段")));
        pick(start);
        QTRY_COMPARE(choices->currentIndex(),0);
        QVERIFY(reachable(apply));
        QVERIFY2(review->toolTip().contains(tr("待核实")) && !review->toolTip().contains(tr("危险")),qPrintable(review->toolTip()));
        QVERIFY(!play->isEnabled() && !save->isEnabled() && reachable(discard));
        QTest::mouseClick(discard,Qt::LeftButton);
        QTRY_VERIFY(reachable(play) && reachable(save) && review->toolTip().contains(tr("待核实")));
        QCOMPARE(drawing->riskAt(demoPoint(*map,start)),originalRisk);
        QCOMPARE(metrics->text(),original);
        QTest::mouseClick(play,Qt::LeftButton);
        QTRY_VERIFY(reachable(stop));
        QTest::mouseClick(stop,Qt::LeftButton);
        QTRY_VERIFY(reachable(via) && reachable(play) && review->toolTip().contains(tr("待核实")));
        QCOMPARE(metrics->text(),original);
    }

    // 用沿岸图的真实限制区检验失败定位、完整面高亮、重选和删除可撤销。
    void restrictedVia()
    {
        map->setNativeViewPixels({-76.43,38.82},360.*1350*map->devicePixelRatioF(),240000);
        const enc::GeoPoint middle{-76.45299,38.74257},inside{-76.46,38.72};
        auto* via=window->findChild<QAbstractButton*>("simulationVia");
        auto* undo=window->findChild<QAbstractButton*>("simulationUndo");
        auto* locate=window->findChild<QAbstractButton*>("routePlanLocate");
        auto* move=window->findChild<QAbstractButton*>("routePlanMove");
        auto* remove=window->findChild<QAbstractButton*>("routePlanRemove");
        auto* detail=window->findChild<QLabel*>("routePlanDetail");
        auto* status=window->findChild<QLabel*>("simulationStatus");
        QVERIFY(via && undo && locate && move && remove && detail && status);
        pick({-76.44728,38.78325});
        pick({-76.35540,39.01814});
        QTRY_VERIFY(reachable(via));
        QTest::mouseClick(via,Qt::LeftButton);
        pick(middle);
        QVERIFY(points->text().contains("3") && marked(middle));
        const auto saved=metrics->text();
        QVERIFY(!marked(inside));
        QTest::mouseClick(open,Qt::LeftButton);
        QVERIFY(expandParameters());
        draft->setValue(.2);
        allowance->setValue(.2);
        corridor->setValue(1);
        QTRY_VERIFY(reachable(run));
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finished(),30000);
        QVERIFY2(message->text().contains(tr("途经点 1")) && message->text().contains(tr("限制进入区")),
                 qPrintable(message->text()));
        QVERIFY(detail->text().contains("US3MD1AA") && detail->text().contains("#2208"));
        QTRY_VERIFY(reachable(locate) && reachable(move) && reachable(remove));
        QVERIFY(marked(inside));
        QCOMPARE(metrics->text(),saved);
        QVERIFY(capture("restricted-via"));
        QTest::mouseClick(locate,Qt::LeftButton);
        QTRY_VERIFY(map->rect().contains(demoPoint(*map,middle)));
        QVERIFY(!undo->isVisible());
        QTest::mouseClick(remove,Qt::LeftButton);
        QTRY_VERIFY(!panel->isVisible() && reachable(undo) && metrics->text()!=saved);
        QTest::mouseClick(undo,Qt::LeftButton);
        QVERIFY(!undo->isVisible());
        QCOMPARE(metrics->text(),saved);
        QTest::mouseClick(open,Qt::LeftButton);
        QTRY_VERIFY(reachable(run));
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finished(),30000);
        QTRY_VERIFY(reachable(move));
        QTest::mouseClick(move,Qt::LeftButton);
        QTRY_VERIFY(!panel->isVisible() && status->text().contains(tr("重选途经点 1")));
        QCOMPARE(metrics->text(),saved);
    }

    // 两条跨湾桥记录须分别显示图载净空和检查带所需净空，不能只因尺度足够就标绿。
    void bridgeDetails()
    {
        map->setNativeViewPixels({-76.43,38.82},360.*1350*map->devicePixelRatioF(),240000);
        auto* inspect=window->findChild<QAbstractButton*>("routeCheckRun");
        auto* results=window->findChild<QListWidget*>("routeCheckResults");
        auto* detail=window->findChild<QLabel*>("routeCheckDetail");
        auto* beam=window->findChild<QDoubleSpinBox*>("routeBeam");
        auto* air=window->findChild<QDoubleSpinBox*>("routeAirDraft");
        auto* reserve=window->findChild<QDoubleSpinBox*>("routeOverheadMargin");
        QVERIFY(inspect && results && detail && beam && air && reserve);
        pick({-76.45299,38.74257});
        pick({-76.35540,39.01814});
        QTRY_VERIFY(reachable(review));
        QTest::mouseClick(review,Qt::LeftButton);
        QVERIFY(expandParameters());
        draft->setValue(.2);
        allowance->setValue(.2);
        corridor->setValue(1);
        beam->setValue(3);
        air->setValue(4);
        reserve->setValue(1);
        QTRY_VERIFY(reachable(inspect));
        QTest::mouseClick(inspect,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(results->isVisible() && results->count()>=2,30000);
        bool first=false,second=false;
        for (int i=0;i<results->count();++i) {
            results->setCurrentRow(i);
            const auto text=detail->text();
            if (!text.contains("BRIDGE")) continue;
            QVERIFY2(text.contains(tr("桥孔位置待核实")) && text.contains(tr("所需净高 5.00 m，净宽 5.00 m")),
                     qPrintable(text));
            first|=text.contains("#790") && text.contains("17.60 m");
            second|=text.contains("#787") && text.contains("55.40 m");
        }
        QVERIFY(first && second);
        QVERIFY(capture("bridge-details"));
    }

    // 目录重新扫描使候选失效，不能接纳后台旧任务。
    void reloadDuringPreview()
    {
        QVERIFY(window->replayReferenceScene("auto-route",true));
        QTRY_VERIFY(reachable(run));
        const auto original=metrics->text();
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finished(),30000);
        QVERIFY2(reachable(apply),qPrintable(message->text()));
        const auto* dir=window->findChild<QLabel*>("directoryPath");
        QVERIFY(dir && !dir->text().isEmpty());
        window->openDirectory(dir->text(),"simulation");
        QVERIFY(!reachable(apply));
        QTRY_VERIFY_WITH_TIMEOUT(!panel->isVisible() && reachable(open),30000);
        QCOMPARE(metrics->text(),original);
        QTest::mouseClick(open,Qt::LeftButton);
        QTRY_VERIFY(reachable(run) && !reachable(apply));
    }

    // 没有图幅覆盖时不能返回直线作为候选。退出计算面板仍能修改原稿。
    void noCoverage()
    {
        map->setNativeViewPixels({0,0},360.*100000*map->devicePixelRatioF(),8000);
        pick({-.002,0});
        pick({.001,.001});
        const auto original=metrics->text();
        QTRY_VERIFY(reachable(open));
        QTest::mouseClick(open,Qt::LeftButton);
        QVERIFY(expandParameters());
        draft->setValue(2.);
        allowance->setValue(.5);
        corridor->setValue(15.);
        QTRY_VERIFY(reachable(run));
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finished(),30000);
        QVERIFY2(!reachable(apply) && message->text().contains(tr("覆盖")),qPrintable(message->text()));
        QTest::keyClick(window.get(),Qt::Key_Escape);
        QTRY_VERIFY(!panel->isVisible() && reachable(open));
        QCOMPARE(metrics->text(),original);
    }

    // 直连不增加航段，改参数要撤回候选，窄窗也能重新计算和采用。
    void directAndInvalidate()
    {
        pick(east);
        pick(finish);
        const auto direct=metrics->text();
        QTRY_VERIFY(reachable(open));
        QTest::mouseClick(open,Qt::LeftButton);
        QVERIFY(expandParameters());
        draft->setValue(2.);
        allowance->setValue(.5);
        corridor->setValue(15.);
        QTRY_VERIFY(reachable(run));
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finished(),30000);
        QVERIFY2(reachable(apply),qPrintable(message->text()));
        QVERIFY(expandParameters());
        auto* shortLeg=window->findChild<QDoubleSpinBox*>("routeShortLegMeters");
        QVERIFY(shortLeg && shortLeg->isVisible());
        shortLeg->setValue(120.);
        QTRY_VERIFY(!reachable(apply) && reachable(run));
        QCOMPARE(metrics->text(),direct);
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finished(),30000);
        QVERIFY2(reachable(apply),qPrintable(message->text()));
        QVERIFY(expandParameters());
        corridor->setValue(16.);
        QTRY_VERIFY(!reachable(apply) && reachable(run));
        QCOMPARE(metrics->text(),direct);
        window->resize(460,380);
        QTRY_VERIFY(panel->parentWidget()->rect().contains(panel->geometry()) && reachable(run));
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finished(),30000);
        QVERIFY2(reachable(apply) && reachable(discard),qPrintable(message->text()));
        // 小窗全程预览临时让出图面，返回候选后仍须明确采用。
        auto* fit=window->findChild<QAbstractButton*>("routePlanFit");
        auto* scroll=panel->findChild<QScrollArea*>();
        QVERIFY(fit && scroll);
        scroll->ensureWidgetVisible(fit);
        QTRY_VERIFY(reachable(fit));
        QTest::mouseClick(fit,Qt::LeftButton);
        QTRY_VERIFY(!panel->isVisible() && reachable(open) && open->text()==tr("查看候选"));
        QVERIFY(!play->isEnabled() && !save->isEnabled());
        QVERIFY(marked(east) && marked(finish));
        QTest::mouseClick(open,Qt::LeftButton);
        QTRY_VERIFY(reachable(apply) && reachable(discard));
        QTest::mouseClick(apply,Qt::LeftButton);
        QTRY_VERIFY(!panel->isVisible() && reachable(play) && reachable(save) && reachable(review));
        QCOMPARE(metrics->text(),direct);
        QVERIFY(reachable(points) && points->text().contains("2"));
    }
};

QTEST_MAIN(AutoRouteUiTest)
#include "auto_route_ui_test.moc"
