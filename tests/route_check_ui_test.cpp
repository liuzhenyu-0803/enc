// 在真实 S-57 港图上经由主窗口验证航线检查、图面与结果列表联动及修改后复查。
#include "main_window.h"
#include "native_demo_window.h"
#include "simulation_overlay.h"
#include <enc/route_check.h>

#include <QAbstractButton>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QListWidget>
#include <QtTest>

namespace {
using enc::nav::RiskKind;
using enc::reference::demoPoint;

// 用 US5BALBA 原始几何独立核对。直线穿过 LNDARE #618，绕行后仍穿过 DEPARE #373。
constexpr enc::GeoPoint start{-76.58055,39.21520};
constexpr enc::GeoPoint finish{-76.57680,39.21730};
constexpr enc::GeoPoint crossing{-76.578977,39.216081};
constexpr enc::GeoPoint turn{-76.57750,39.21515};

// 按报告类别定位行，不依赖排序、颜色或界面文案。
QListWidgetItem* finding(QListWidget* results,RiskKind kind)
{
    for (int i=0;i<results->count();++i) {
        auto* item=results->item(i);
        const auto tag=item->data(Qt::UserRole);
        if (tag.isValid() && tag.toInt()==static_cast<int>(kind)) return item;
    }
    return nullptr;
}

// Qt 测试可以把事件直送被遮住的控件，另检查用户确实能点到它。
bool reachable(QWidget* widget)
{
    auto* window=widget->window();
    const auto point=widget->mapTo(window,widget->rect().center());
    auto* hit=window->childAt(point);
    return widget->isEnabled() && widget->isVisible() && (hit==widget || widget->isAncestorOf(hit));
}

// 单独渲染航线透明层，逐像素核对检查带、风险区间和当前高亮，不受底图换帧影响。
QImage routeDrawing(SimulationOverlay* overlay)
{
    QImage image(overlay->size(),QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    overlay->render(&image,QPoint(),QRegion(),QWidget::DrawChildren);
    return image;
}

// 普通测试不落盘。需要人工核对时保存完成布局和绘制的整窗画面。
bool capture(MainWindow& window,const QString& name)
{
    const auto directory=qEnvironmentVariable("ENC_ROUTE_CHECK_SCREENSHOTS");
    if (directory.isEmpty()) return true;
    QTest::qWait(220);
    return window.grab().save(directory+"/"+name+".png");
}
} // namespace

// 从航线规划入口出发，所有报告都由真实目录和用户点选触发。
class RouteCheckUiTest final : public QObject {
    Q_OBJECT
private slots:
    // 比较同一对起终点修改前后的穿陆与浅水结果。
    void checkAndRevise()
    {
        MainWindow window;
        window.resize(1240,820);
        window.show();
        auto* map=window.findChild<enc::qt::MapView*>();
        auto* overlay=dynamic_cast<SimulationOverlay*>(window.findChild<QWidget*>("simulationOverlay"));
        auto* entry=window.findChild<QAbstractButton*>("simulationButton");
        auto* open=window.findChild<QAbstractButton*>("simulationCheck");
        auto* undo=window.findChild<QAbstractButton*>("simulationUndo");
        auto* metrics=window.findChild<QLabel*>("simulationMetrics");
        QVERIFY(map && overlay && entry && open && undo && metrics);
        QVERIFY(window.replayReferenceScene("simulation",true));
        QTRY_VERIFY_WITH_TIMEOUT(entry->isChecked() && !map->featuresAt(map->rect().center()).empty(),30000);

        auto* create=window.findChild<QAbstractButton*>("routeNew");
        QVERIFY(create && reachable(create));
        QTest::mouseClick(create,Qt::LeftButton);
        // 用相同地理视野覆盖多种桌面像素比，给检查面板预留右侧空间。
        const auto overview=[&] {
            map->setNativeViewPixels({-76.5772,39.21585},360.*130000*map->devicePixelRatioF(),5000);
        };
        const auto pick=[&](enc::GeoPoint point) {
            QTest::mouseClick(map,Qt::LeftButton,Qt::NoModifier,demoPoint(*map,point));
        };
        const auto onLand=[&] {
            return enc::reference::demoHitNear(*map,demoPoint(*map,crossing),"LNDARE",618,1);
        };
        overview();
        QTRY_VERIFY_WITH_TIMEOUT(onLand(),30000);
        pick(start);
        pick(finish);
        const auto direct=metrics->text();
        QTRY_VERIFY(reachable(open));
        QCOMPARE(open->text(),tr("航线检查"));
        QCOMPARE(open->toolTip(),tr("未检查"));
        auto* plan=window.findChild<QAbstractButton*>("simulationAuto");
        auto* generate=window.findChild<QAbstractButton*>("routePlanRun");
        QVERIFY(plan && generate && reachable(plan));
        const auto unchecked=routeDrawing(overlay);
        QTest::mouseClick(plan,Qt::LeftButton);
        QTRY_VERIFY(reachable(generate));
        QCOMPARE(routeDrawing(overlay),unchecked);
        QTest::mouseClick(plan,Qt::LeftButton);
        QTRY_VERIFY(!generate->isVisible() && reachable(open));
        QTest::mouseClick(open,Qt::LeftButton);
        auto* panel=window.findChild<QWidget*>("routeCheckPanel");
        auto* draft=window.findChild<QDoubleSpinBox*>("routeDraft");
        auto* allowance=window.findChild<QDoubleSpinBox*>("routeAllowance");
        auto* corridor=window.findChild<QDoubleSpinBox*>("routeCorridor");
        auto* run=window.findChild<QAbstractButton*>("routeCheckRun");
        auto* close=window.findChild<QAbstractButton*>("routeCheckClose");
        auto* locate=window.findChild<QAbstractButton*>("routeCheckLocate");
        auto* insert=window.findChild<QAbstractButton*>("routeCheckInsert");
        auto* parameters=window.findChild<QAbstractButton*>("routeCheckParameters");
        auto* status=window.findChild<QLabel*>("routeCheckStatus");
        auto* results=window.findChild<QListWidget*>("routeCheckResults");
        QVERIFY(panel && draft && allowance && corridor && run && close && locate && insert &&
                parameters && status && results);
        // 检查参数齐全时，首页只需摘要和执行按钮，按需展开才占用表单高度。
        QTRY_VERIFY(panel->isVisible() && reachable(parameters) && reachable(run));
        QVERIFY(!parameters->isChecked() && !draft->isVisible() && !corridor->isVisible());
        QVERIFY(parameters->text().contains("1.00") && parameters->text().contains("3.25"));
        QVERIFY(!status->isVisible() || status->text().isEmpty());
        // 从检查页直接切换到规划页，尚未执行检查时已有的检查带也应保留。
        const auto band=routeDrawing(overlay);
        QVERIFY(band!=unchecked);
        QTest::mouseClick(plan,Qt::LeftButton);
        QTRY_VERIFY(reachable(generate));
        QCOMPARE(routeDrawing(overlay),band);
        QTest::mouseClick(open,Qt::LeftButton);
        QTRY_VERIFY(reachable(run));
        const auto foldedHeight=panel->height();
        QVERIFY(capture(window,"route-summary"));
        QTest::mouseClick(parameters,Qt::LeftButton);
        QTRY_VERIFY(reachable(draft) && reachable(allowance) && reachable(corridor));
        QVERIFY(panel->height()>foldedHeight+80);
        QCOMPARE(draft->value(),.80);
        QCOMPARE(allowance->value(),.20);
        QCOMPARE(corridor->value(),2.);
        // 手动清空必填参数后仍要阻止检查，不在重开或编辑时覆盖用户输入。
        corridor->setValue(corridor->minimum());
        QVERIFY(!run->isEnabled());
        QTest::mouseClick(close,Qt::LeftButton);
        QTRY_VERIFY(!panel->isVisible() && reachable(open));
        QTest::mouseClick(open,Qt::LeftButton);
        QTRY_VERIFY(parameters->isChecked() && reachable(corridor));
        QCOMPARE(corridor->value(),corridor->minimum());
        QVERIFY(!run->isEnabled());
        // 复现历史港图按中心线向两侧各检查 15 米的场景。
        auto* beam=window.findChild<QDoubleSpinBox*>("routeBeam");
        QVERIFY(beam && reachable(beam));
        beam->setValue(beam->minimum());
        const auto fill=[](QDoubleSpinBox* input,const QString& text) {
            input->setFocus();
            input->selectAll();
            QTest::keyClicks(input,text);
            QTest::keyClick(input,Qt::Key_Tab);
        };
        fill(draft,"2");
        fill(allowance,"0.5");
        QVERIFY(!run->isEnabled());
        fill(corridor,"15");
        QCOMPARE(draft->value(),2.);
        QCOMPARE(allowance->value(),.5);
        QCOMPARE(corridor->value(),15.);
        QTRY_VERIFY(reachable(run) && reachable(parameters) && parameters->isChecked());
        QVERIFY(capture(window,"route-input"));
        QTest::mouseClick(parameters,Qt::LeftButton);
        QTRY_VERIFY(!draft->isVisible() && !beam->isVisible() && reachable(run));
        QVERIFY(parameters->text().contains("2.50") && parameters->text().contains("15"));
        QVERIFY(capture(window,"route-input-summary"));
        // 在同一次事件派发内启动并取消，避免依赖后台线程的快慢。
        run->click();
        QVERIFY(run->isEnabled() && run->text().contains(tr("取消")));
        QCOMPARE(open->text(),tr("航线检查"));
        QCOMPARE(open->toolTip(),tr("检查中"));
        run->click();
        QTRY_VERIFY(run->isEnabled() && !run->text().contains(tr("取消")));
        QCOMPARE(results->count(),0);
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(results->count()>0,30000);
        auto* land=finding(results,RiskKind::Land);
        QVERIFY2(land,qPrintable(status->text()));
        QVERIFY(finding(results,RiskKind::ShallowArea));
        results->scrollToItem(land);
        QTest::mouseClick(results->viewport(),Qt::LeftButton,Qt::NoModifier,results->visualItemRect(land).center());
        QCOMPARE(results->currentItem(),land);
        const int initialCount=results->count();
        const auto anchor=demoPoint(*map,crossing);
        QVERIFY(overlay->riskAt(anchor)>=0);
        QVERIFY(capture(window,"route-land"));
        auto* filter=window.findChild<QComboBox*>("routeCheckFilter");
        auto* detail=window.findChild<QLabel*>("routeCheckDetail");
        QVERIFY(filter && detail && detail->text().contains("618"));
        QVERIFY(!status->isVisible() && filter->currentText().contains(tr("危险")));
        // 列表不再混排水深与距离，选中后可在详情查看起始里程。
        QCOMPARE(open->text(),tr("航线检查"));
        QCOMPARE(open->accessibleName(),open->text());
        QCOMPARE(open->accessibleDescription(),open->toolTip());
        QVERIFY(open->toolTip().contains(tr("危险")) && detail->text().contains(tr("距起点")));
        QVERIFY(land->text().contains(tr("第 1 段")));
        for (int i=0;i<results->count();++i) {
            const auto text=results->item(i)->text();
            QVERIFY2(!text.contains(" m") && !text.contains(tr("海里")) && !text.contains(tr("标深")),qPrintable(text));
        }
        const int caution=filter->findData(int(enc::nav::RiskLevel::Caution));
        QVERIFY(caution>=0);
        filter->setCurrentIndex(caution);
        QVERIFY(!finding(results,RiskKind::Land));
        auto* sounding=finding(results,RiskKind::Sounding);
        QVERIFY(sounding);
        results->setCurrentItem(sounding);
        QVERIFY(detail->text().contains(tr("物标")));
        QVERIFY(capture(window,"route-sounding"));

        // 收起列表后可由图上交叉区间重新选中结果。改变相机不会重置分析。
        QTest::mouseClick(close,Qt::LeftButton);
        QTRY_VERIFY(!panel->isVisible() && reachable(plan));
        const auto checked=routeDrawing(overlay);
        const int risk=overlay->riskAt(anchor);
        QVERIFY(risk>=0);
        QTest::mouseClick(plan,Qt::LeftButton);
        QTRY_VERIFY(reachable(generate));
        QCOMPARE(routeDrawing(overlay),checked);
        QCOMPARE(overlay->riskAt(anchor),risk);
        QTest::mouseClick(close,Qt::LeftButton);
        QTRY_VERIFY(!panel->isVisible());
        QCOMPARE(routeDrawing(overlay),checked);
        QTest::mouseClick(open,Qt::LeftButton);
        QTRY_VERIFY(panel->isVisible() && results->currentItem()==sounding);
        QCOMPARE(filter->currentIndex(),caution);
        QTest::mouseClick(close,Qt::LeftButton);
        pick(crossing);
        QTRY_VERIFY(panel->isVisible() && results->currentItem()==finding(results,RiskKind::Land));
        QCOMPARE(filter->currentIndex(),0);
        QTRY_VERIFY(reachable(locate));
        QTest::mouseClick(locate,Qt::LeftButton);
        QTRY_VERIFY(demoPoint(*map,crossing)!=anchor);
        QTRY_VERIFY_WITH_TIMEOUT(onLand(),30000);
        QCOMPARE(results->count(),initialCount);
        QVERIFY(overlay->riskAt(demoPoint(*map,crossing))>=0);
        QVERIFY(capture(window,"route-located"));

        // 参数变化立即作废标绘和列表，不允许旧参数的检查结果继续留在图上。
        if (!panel->isVisible()) QTest::mouseClick(open,Qt::LeftButton);
        QTRY_VERIFY(reachable(parameters) && !parameters->isChecked());
        QTest::mouseClick(parameters,Qt::LeftButton);
        QTRY_VERIFY(reachable(corridor));
        corridor->setValue(10.);
        QCOMPARE(results->count(),0);
        QCOMPARE(open->text(),tr("航线检查"));
        QCOMPARE(open->toolTip(),tr("待复查"));
        QVERIFY(parameters->isChecked() && corridor->isVisible());
        QCOMPARE(overlay->riskAt(demoPoint(*map,crossing)),-1);
        corridor->setValue(15.); // 前后使用同一组检查参数，仅改变航线。
        overview();
        QTRY_VERIFY(reachable(run));
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finding(results,RiskKind::Land),30000);
        results->setCurrentItem(finding(results,RiskKind::Land));

        // 从问题航段插入途经点。穿陆消失不能掩盖另一项浅水问题。
        QTRY_VERIFY(reachable(insert));
        QTest::mouseClick(insert,Qt::LeftButton);
        QTRY_VERIFY(!panel->isVisible());
        pick(turn);
        QVERIFY(metrics->text()!=direct);
        QCOMPARE(results->count(),0);
        QCOMPARE(overlay->riskAt(demoPoint(*map,crossing)),-1);
        QTest::mouseClick(open,Qt::LeftButton);
        QTRY_VERIFY(reachable(run));
        QVERIFY(!parameters->isChecked() && !draft->isVisible());
        QCOMPARE(corridor->value(),15.);
        QVERIFY(capture(window,"route-edited"));
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(results->count()>0,30000);
        QVERIFY2(finding(results,RiskKind::ShallowArea),qPrintable(status->text()));
        QVERIFY(!finding(results,RiskKind::Land));
        QTRY_VERIFY(reachable(locate) && reachable(insert));
        QVERIFY(detail->text().contains("373"));
        QVERIFY(capture(window,"route-rechecked"));

        // 最小窗口依旧可以关闭检查面板并回到航线编辑。撤销后恢复原航程而不复用旧结论。
        window.resize(460,380);
        if (!panel->isVisible()) QTest::mouseClick(open,Qt::LeftButton);
        QTRY_VERIFY(reachable(close));
        QVERIFY(panel->parentWidget()->rect().contains(panel->geometry()));
        QTRY_VERIFY(reachable(locate) && reachable(insert));
        QVERIFY(capture(window,"route-compact"));
        QTest::mouseClick(close,Qt::LeftButton);
        QTRY_VERIFY(!panel->isVisible() && reachable(open) && !undo->isVisible());
        QVERIFY(open->width()>=open->fontMetrics().horizontalAdvance(open->text()));
        QTest::keyClick(&window,Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(metrics->text(),direct);
        QCOMPARE(results->count(),0);
    }

    // 无覆盖也必须有可查询的结果。重新打开同一目录时撤下旧报告，保留航线。
    void missingCoverageAndReload()
    {
        MainWindow window;
        window.show();
        auto* map=window.findChild<enc::qt::MapView*>();
        auto* entry=window.findChild<QAbstractButton*>("simulationButton");
        auto* open=window.findChild<QAbstractButton*>("simulationCheck");
        auto* panel=window.findChild<QWidget*>("routeCheckPanel");
        auto* results=window.findChild<QListWidget*>("routeCheckResults");
        auto* run=window.findChild<QAbstractButton*>("routeCheckRun");
        auto* dir=window.findChild<QLabel*>("directoryPath");
        QVERIFY(map && entry && open && panel && run && results && dir);
        QVERIFY(window.replayReferenceScene("simulation",true));
        QTRY_VERIFY_WITH_TIMEOUT(entry->isChecked() && !map->featuresAt(map->rect().center()).empty(),30000);
        auto* create=window.findChild<QAbstractButton*>("routeNew");
        QVERIFY(create && reachable(create));
        QTest::mouseClick(create,Qt::LeftButton);
        map->setNativeViewPixels({0,0},360.*100000*map->devicePixelRatioF(),8000);
        QTest::mouseClick(map,Qt::LeftButton,Qt::NoModifier,{205,215});
        QTest::mouseClick(map,Qt::LeftButton,Qt::NoModifier,{547,381});
        auto* parameters=window.findChild<QAbstractButton*>("routeCheckParameters");
        QTRY_VERIFY(reachable(open));
        QTest::mouseClick(open,Qt::LeftButton);
        QTRY_VERIFY(parameters && reachable(parameters) && !parameters->isChecked());
        QTest::mouseClick(parameters,Qt::LeftButton);
        for (const auto* name:{"routeDraft","routeAllowance","routeCorridor"}) {
            auto* input=window.findChild<QDoubleSpinBox*>(name);
            QTRY_VERIFY(input && reachable(input));
            input->setValue(QString(name)=="routeDraft"?1.:0.);
        }
        QTRY_VERIFY(reachable(run));
        QTest::mouseClick(run,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(finding(results,RiskKind::NoCoverage),10000);
        QCOMPARE(open->text(),tr("航线检查"));
        QVERIFY(open->toolTip().contains(tr("资料不足")));
        QTest::keyClick(&window,Qt::Key_Escape);
        QVERIFY(entry->isChecked() && !panel->isVisible());
        QVERIFY(!dir->text().isEmpty());
        window.openDirectory(dir->text(),"simulation");
        QCOMPARE(results->count(),0);
        QTRY_VERIFY_WITH_TIMEOUT(entry->isChecked() && open->isEnabled(),30000);
        QCOMPARE(open->text(),tr("航线检查"));
        QCOMPARE(open->toolTip(),tr("待复查"));
    }
};

QTEST_MAIN(RouteCheckUiTest)
#include "route_check_ui_test.moc"
