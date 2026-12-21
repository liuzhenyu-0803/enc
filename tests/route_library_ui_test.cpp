// 在真实港图和独立临时航线库中，以用户可触达的按钮验证规划、保存、回放与管理。
#include "main_window.h"
#include "native_demo_window.h"
#include "route_store.h"
#include <QAbstractButton>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>
#include <algorithm>
#include <memory>

namespace {
// 防止 Qt 测试把事件直接发给被浮层遮住或滚出视野的控件。
bool reachable(QWidget* widget)
{
    if (!widget || !widget->isVisible() || !widget->isEnabled()) return false;
    auto* window=widget->window();
    const auto* hit=window->childAt(widget->mapTo(window,widget->rect().center()));
    return hit==widget || widget->isAncestorOf(hit);
}

// 模拟选中并替换中文输入。直接设置属性会跳过部分编辑信号。
void replaceText(QLineEdit* field,const QString& text)
{
    field->setFocus();
    field->selectAll();
    field->insert(text);
}
} // namespace

// 每次重开都销毁整个主窗口，防止内存中的旧草稿让保存测试误通过。
class RouteLibraryUiTest final : public QObject {
    Q_OBJECT
    QTemporaryDir directory;
    std::unique_ptr<MainWindow> window;
    enc::qt::MapView* map=nullptr;
    QListWidget* list=nullptr;
    QLineEdit *name=nullptr,*search=nullptr;
    QDoubleSpinBox *speed=nullptr,*draft=nullptr,*allowance=nullptr,*corridor=nullptr;
    QDoubleSpinBox *beam=nullptr,*airDraft=nullptr,*overheadMargin=nullptr;
    QComboBox* rate=nullptr;
    QLabel* metrics=nullptr;
    QAbstractButton *check=nullptr,*play=nullptr,*save=nullptr;

    // 通过稳定的对象名定位操作，按钮文案可随阶段改变。
    QAbstractButton* button(const char* id) const
    {
        return window->findChild<QAbstractButton*>(id);
    }

    // 从普通规划入口加载历史样本，等待实际海图完成绘制。
    bool openWindow()
    {
        window.reset();
        window=std::make_unique<MainWindow>();
        window->resize(1240,820);
        window->show();
        map=window->findChild<enc::qt::MapView*>();
        list=window->findChild<QListWidget*>("routeList");
        search=window->findChild<QLineEdit*>("routeSearch");
        name=window->findChild<QLineEdit*>("routeName");
        rate=window->findChild<QComboBox*>("simulationRate");
        speed=window->findChild<QDoubleSpinBox*>("simulationSpeed");
        draft=window->findChild<QDoubleSpinBox*>("routeDraft");
        allowance=window->findChild<QDoubleSpinBox*>("routeAllowance");
        corridor=window->findChild<QDoubleSpinBox*>("routeCorridor");
        beam=window->findChild<QDoubleSpinBox*>("routeBeam");
        airDraft=window->findChild<QDoubleSpinBox*>("routeAirDraft");
        overheadMargin=window->findChild<QDoubleSpinBox*>("routeOverheadMargin");
        metrics=window->findChild<QLabel*>("simulationMetrics");
        check=button("simulationCheck");
        play=button("simulationPlay");
        save=button("routeSave");
        auto* library=window->findChild<QWidget*>("routeLibrary");
        auto* entry=button("simulationButton");
        if (!map || !list || !search || !name || !rate || !speed || !draft || !allowance ||
            !corridor || !beam || !airDraft || !overheadMargin || !metrics || !check ||
            !entry || !library || !play || !save) return false;
        if (!window->replayReferenceScene("simulation",true)) return false;
        return QTest::qWaitFor([&] {
            return entry->isChecked() && library->isVisible() && reachable(button("routeNew")) &&
                   !map->featuresAt(map->rect().center()).empty();
        },30000);
    }

    // 模态操作必须实际出现指定对话框。意外警告会终止该步，避免测试悬挂。
    bool click(const char* id,QMessageBox::StandardButton answer=QMessageBox::NoButton,
               const QString& newName={})
    {
        auto* control=button(id);
        if (!control || !QTest::qWaitFor([&] { return reachable(control); })) return false;
        bool answered=false,unexpected=false;
        QTimer timer;
        connect(&timer,&QTimer::timeout,this,[&] {
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog) return;
            if (!answered && (!newName.isEmpty() || answer==QMessageBox::Cancel)) {
                if (auto* input=qobject_cast<QInputDialog*>(dialog)) {
                    answered=true;
                    if (answer==QMessageBox::Cancel) input->reject();
                    else {
                        input->setTextValue(newName);
                        input->accept();
                    }
                    return;
                }
            }
            if (!answered && answer!=QMessageBox::NoButton) {
                if (auto* box=qobject_cast<QMessageBox*>(dialog)) {
                    if (auto* choice=box->button(answer)) {
                        answered=true;
                        QTest::mouseClick(choice,Qt::LeftButton);
                        return;
                    }
                }
            }
            unexpected=true;
            qWarning()<<"出现非预期对话框"<<dialog->windowTitle();
            dialog->reject();
        });
        timer.start(20);
        QTest::mouseClick(control,Qt::LeftButton);
        return !unexpected && answered==(answer!=QMessageBox::NoButton || !newName.isEmpty());
    }

    // 列表管理已有航点，新增途经点由地图编辑器处理。
    bool changePoint(int row,const char* action)
    {
        bool clicked=false;
        QTimer timer;
        connect(&timer,&QTimer::timeout,this,[&] {
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog) return;
            auto* points=dialog->findChild<QListWidget*>("routePointList");
            auto* control=dialog->findChild<QAbstractButton*>(action);
            auto* remove=dialog->findChild<QAbstractButton*>("routePointRemove");
            auto* move=dialog->findChild<QAbstractButton*>("routePointMove");
            auto* close=dialog->findChild<QAbstractButton*>("routePointClose");
            if (points && control && remove && move && close && row<points->count() &&
                !dialog->findChild<QAbstractButton*>("routePointInsert")) {
                points->setCurrentRow(row);
                if (reachable(move) && reachable(remove) && reachable(close) && reachable(control)) {
                    clicked=true;
                    QTest::mouseClick(control,Qt::LeftButton);
                    return;
                }
            }
            dialog->reject();
        });
        auto* open=button("routePoints");
        if (!QTest::qWaitFor([&]{return reachable(open);})) return false;
        timer.start(20);
        QTest::mouseClick(open,Qt::LeftButton);
        // 模态窗口退出后，要等系统把快捷键焦点还给主窗口。
        return clicked && QTest::qWaitForWindowActive(window.get());
    }

    // 只在显式指定目录时采集整窗图片。
    bool capture(const QString& stage) const
    {
        const auto dir=qEnvironmentVariable("ENC_LIBRARY_SCREENSHOTS");
        if (dir.isEmpty()) return true;
        QTest::qWait(240);
        return window->grab().save(dir+"/library-"+stage+".png");
    }

private slots:
    // 在创建任何窗口或航线库之前隔离整个进程，防止接触用户保存的航线。
    void initTestCase()
    {
        QVERIFY(directory.isValid());
        QVERIFY(qputenv("ENC_ROUTE_STORE_DIRECTORY",directory.path().toLocal8Bit()));
        QCOMPARE(qEnvironmentVariable("ENC_ROUTE_STORE_DIRECTORY"),directory.path());
    }

    // 将 Ferry Point 绕行候选作为保存对象，复验转向点、船况与临时检查结论的生命周期。
    void saveAndManage()
    {
        QVERIFY(openWindow());
        QCOMPARE(list->count(),0);
        QVERIFY(capture("home"));
        QVERIFY(click("routeNew"));
        QTRY_VERIFY(reachable(name) && reachable(speed));
        QVERIFY(!save->isEnabled() && !play->isEnabled() && !rate->isVisible());
        const auto title=tr("费里角 · 港内试航");
        replaceText(name,title);
        speed->setValue(15.5);
        map->setNativeViewPixels({-76.5772,39.21585},360.*130000*map->devicePixelRatioF(),5000);
        const auto crossing=enc::reference::demoPoint(*map,{-76.578977,39.216081});
        QTRY_VERIFY_WITH_TIMEOUT(enc::reference::demoHitNear(*map,crossing,"LNDARE",618,1),30000);
        QTest::mouseClick(map,Qt::LeftButton,Qt::NoModifier,enc::reference::demoPoint(*map,{-76.58055,39.21520}));
        QVERIFY(!save->isEnabled() && !play->isEnabled());
        QTest::mouseClick(map,Qt::LeftButton,Qt::NoModifier,enc::reference::demoPoint(*map,{-76.57680,39.21730}));
        const auto direct=metrics->text();
        QTRY_VERIFY(reachable(save) && reachable(play));
        QVERIFY(click("simulationAuto"));
        QVERIFY(!save->isEnabled() && !play->isEnabled());
        QVERIFY(!draft->isVisible() && click("routeCheckParameters"));
        QTRY_VERIFY(reachable(draft));
        draft->setValue(2.);
        allowance->setValue(.5);
        // 加上半船宽仍按原样例的 15 米单侧检查带规划。
        corridor->setValue(13.50);
        QTRY_VERIFY(reachable(beam) && reachable(airDraft) && reachable(overheadMargin));
        QCOMPARE(beam->value(),2.50);
        QCOMPARE(airDraft->value(),1.60);
        QCOMPARE(overheadMargin->value(),.50);
        beam->setValue(3.);
        airDraft->setValue(4.25);
        overheadMargin->setValue(.4);
        QVERIFY(click("routePlanRun"));
        QTRY_VERIFY_WITH_TIMEOUT(reachable(button("routePlanApply")),30000);
        QVERIFY(!save->isEnabled() && !play->isEnabled());
        QVERIFY(click("routePlanApply"));
        QTRY_VERIFY(metrics->text()!=direct && reachable(save) && reachable(play) && reachable(check));
        QVERIFY(!rate->isVisible());
        const auto planned=metrics->text();
        const auto report=check->toolTip();
        QVERIFY(report.contains(tr("未发现匹配项")) || report.contains(tr("已复查")));
        QVERIFY(capture("edit"));

        // 返回航线库保留草稿，取消另建后可回到相同的编辑状态。
        QVERIFY(click("routeLibraryBack"));
        QTRY_VERIFY(reachable(button("routeResume")));
        QCOMPARE(list->count(),0);
        QVERIFY(click("routeNew",QMessageBox::Cancel));
        QVERIFY(click("routeResume"));
        QTRY_COMPARE(name->text(),title);
        QCOMPARE(metrics->text(),planned);
        QTRY_VERIFY(reachable(play) && reachable(save));
        QVERIFY(!rate->isVisible() && !button("simulationStop")->isVisible());
        // 草稿试播不写入航线库，结束后恢复名称、航程、风险摘要及编辑入口。
        QVERIFY(click("simulationPlay"));
        QTRY_VERIFY(reachable(button("simulationStop")) && !save->isVisible());
        QVERIFY(click("simulationStop"));
        QTRY_VERIFY(reachable(name) && reachable(save) && reachable(check));
        QCOMPARE(name->text(),title);
        QCOMPARE(metrics->text(),planned);
        QCOMPARE(check->toolTip(),report);
        QString error;
        QVERIFY(RouteStore().list(error).empty() && error.isEmpty());
        QVERIFY(click("routeSave"));
        QTRY_VERIFY(!save->isVisible() && reachable(button("routeSaveAs")) && reachable(button("routeEdit")));
        QVERIFY(!name->isVisible() && speed->isReadOnly() && reachable(button("routeFit")));
        QCOMPARE(check->text(),tr("航线检查"));
        QCOMPARE(check->toolTip(),report);
        QVERIFY(capture("ready"));
        // 窄窗内仍能打开检查面板和已保存航线的各个操作。
        const auto wide=window->size();
        window->resize(460,380);
        for (const auto* action:{"routeEdit","routeFit","routeSaveAs","simulationPlay","simulationCheck"})
            QTRY_VERIFY2(reachable(button(action)),action);
        // 查看全程时按底栏上方的实际可见区域取景，起点和终点不能落在浮层下。
        QVERIFY(click("routeFit"));
        const auto* controls=window->findChild<QWidget*>("simulationPanel");
        QVERIFY(controls);
        const auto onMap=[&](enc::GeoPoint point) {
            const auto pos=enc::reference::demoPoint(*map,point);
            return map->rect().contains(pos) && pos.y()<controls->y();
        };
        QTRY_VERIFY(onMap({-76.58055,39.21520}) && onMap({-76.57680,39.21730}));
        QVERIFY(capture("compact-ready"));
        window->resize(wide);
        QVERIFY(click("routeFit"));
        QVERIFY(click("simulationPlay"));
        QTRY_VERIFY(reachable(rate) && reachable(button("simulationStop")));
        QVERIFY(!reachable(button("routeEdit")));
        QVERIFY(capture("play"));
        QVERIFY(click("simulationStop"));
        QTRY_VERIFY(reachable(button("routeEdit")) && !rate->isVisible());
        QVERIFY(!name->isVisible() && !save->isVisible() && reachable(check));
        QCOMPARE(metrics->text(),planned);
        QCOMPARE(check->toolTip(),report);

        // 新窗口只应从文件恢复输入参数与航线，不得复用上一次图幅的复查结论。
        QVERIFY(openWindow());
        QCOMPARE(list->count(),1);
        QCOMPARE(list->item(0)->text(),title);
        const auto id=list->item(0)->data(Qt::UserRole).toString();
        QVERIFY(!id.isEmpty());
        QVERIFY(click("routeOpen"));
        QTRY_VERIFY(reachable(play) && reachable(check));
        QCOMPARE(check->text(),tr("航线检查"));
        QCOMPARE(check->toolTip(),tr("未检查"));
        // 在查看状态调整检查参数会进入编辑，恢复参数后无需重写文件。
        QVERIFY(click("simulationCheck"));
        QVERIFY(!draft->isVisible() && click("routeCheckParameters"));
        QTRY_VERIFY(reachable(draft));
        const auto savedDraft=draft->value();
        draft->setValue(savedDraft+.1);
        QTRY_VERIFY(reachable(name) && reachable(save) && save->text()==tr("保存修改"));
        draft->setValue(savedDraft);
        QVERIFY(click("routeCheckClose"));
        QVERIFY(save->text()==tr("结束编辑") && click("routeSave"));
        // 没有改动时可以直接返回查看，不产生新的保存操作。
        QVERIFY(click("routeEdit"));
        QTRY_VERIFY(reachable(save) && save->text()==tr("结束编辑") && !button("routeSaveAs")->isVisible());
        QVERIFY(click("routeSave"));
        QTRY_VERIFY(reachable(button("routeEdit")) && !save->isVisible());
        QVERIFY(click("routeEdit"));
        QTRY_VERIFY(reachable(name));
        QCOMPARE(name->text(),title);
        QCOMPARE(metrics->text(),planned);
        QCOMPARE(speed->value(),15.5);
        QVERIFY(check->toolTip()!=report);
        QVERIFY(click("simulationAuto"));
        QVERIFY(!draft->isVisible() && click("routeCheckParameters"));
        QTRY_VERIFY(reachable(draft));
        QCOMPARE(draft->value(),2.);
        QCOMPARE(allowance->value(),.5);
        QCOMPARE(corridor->value(),13.50);
        QCOMPARE(beam->value(),3.);
        QCOMPARE(airDraft->value(),4.25);
        QCOMPARE(overheadMargin->value(),.4);
        auto* planning=window->findChild<QLabel*>("routePlanStatus");
        QVERIFY(planning && !planning->isVisible());
        // 净空和船宽参数各自影响脏状态，恢复原值后无需重复保存。
        auto* state=window->findChild<QLabel*>("routeSaveState");
        QVERIFY(state && state->text()==tr("已保存"));
        for (auto* input:{beam,airDraft,overheadMargin}) {
            const auto saved=input->value();
            input->setValue(saved+.5);
            QCOMPARE(state->text(),tr("已修改"));
            input->setValue(saved);
            QCOMPARE(state->text(),tr("已保存"));
        }
        QVERIFY(click("routeCheckClose"));
        speed->setValue(11.5);
        QTRY_VERIFY(reachable(save) && save->text()==tr("保存修改") && reachable(button("routeSaveAs")));
        window->resize(460,380);
        for (const auto* action:{"routePoints","simulationVia","simulationAuto","routeSaveAs","simulationPlay","routeSave"})
            QTRY_VERIFY2(reachable(button(action)),action);
        QVERIFY(capture("compact-edit"));
        window->resize(wide);
        QVERIFY(click("routeSave"));
        QVERIFY(click("routeLibraryBack"));
        QTRY_VERIFY(reachable(list));
        QCOMPARE(list->count(),1);
        QCOMPARE(list->item(0)->data(Qt::UserRole).toString(),id);

        // 同名筛选能区分原件与副本。取消删除后必须仍有两个条目。
        const auto renamed=tr("费里角南侧");
        QVERIFY(click("routeRename",QMessageBox::NoButton,renamed));
        QTRY_COMPARE(list->item(0)->text(),renamed);
        QVERIFY(click("routeDuplicate"));
        QTRY_COMPARE(list->count(),2);
        QVERIFY(capture("list"));
        // 小窗仍要能选择航线、搜索和操作列表，不允许底部按钮被裁掉。
        const auto normalSize=window->size();
        window->resize(460,380);
        QTRY_VERIFY(reachable(list) && reachable(search));
        auto* scale=window->findChild<QLabel*>("chartScale");
        auto* library=window->findChild<QWidget*>("routeLibrary");
        QVERIFY(scale && library && !scale->geometry().intersects(library->geometry()));
        for (const auto* action:{"routeOpen","routeRename","routeDuplicate","routeDelete"})
            QTRY_VERIFY2(reachable(button(action)),action);
        QVERIFY(capture("compact"));
        window->resize(normalSize);
        QTRY_VERIFY(reachable(search));
        replaceText(search,tr("不存在的航线"));
        QTRY_COMPARE(list->count(),0);
        replaceText(search,tr("副本"));
        QTRY_COMPARE(list->count(),1);
        QVERIFY(list->item(0)->text().contains(renamed));
        QVERIFY(list->item(0)->data(Qt::UserRole).toString()!=id);
        QVERIFY(click("routeDelete",QMessageBox::Cancel));
        search->clear();
        QTRY_COMPARE(list->count(),2);
        replaceText(search,tr("副本"));
        QTRY_COMPARE(list->count(),1);
        QVERIFY(click("routeDelete",QMessageBox::Yes));

        // 再开窗口验证删除只影响副本，原件保留重命名和最近一次保存的修改。
        QVERIFY(openWindow());
        QCOMPARE(list->count(),1);
        QCOMPARE(list->item(0)->data(Qt::UserRole).toString(),id);
        QCOMPARE(list->item(0)->text(),renamed);
        QVERIFY(click("routeOpen"));
        QVERIFY(click("routeEdit"));
        QCOMPARE(name->text(),renamed);
        QCOMPARE(speed->value(),11.5);
    }

    // 在地图和列表间往返，确认加点、重选、删除、撤销和关闭保护都能保留原稿。
    void editWaypoints()
    {
        QVERIFY(openWindow());
        QVERIFY(click("routeNew"));
        const auto center=map->rect().center();
        auto pick=[&](int dx,int dy) {
            const auto point=center+QPoint(dx,dy);
            QTest::mouseClick(map,Qt::LeftButton,Qt::NoModifier,point);
        };
        pick(-165,-75);
        QVERIFY(changePoint(0,"routePointRemove"));
        QVERIFY(!reachable(button("routePoints")));
        QVERIFY(click("simulationUndo"));
        QVERIFY(changePoint(0,"routePointMove"));
        QVERIFY(click("simulationVia"));
        pick(170,8);
        const auto direct=metrics->text();
        QVERIFY(changePoint(1,"routePointMove"));
        QVERIFY(!save->isEnabled() && !play->isEnabled() && !check->isEnabled());
        pick(120,-60);
        QVERIFY(metrics->text()!=direct);
        QTest::keyClick(window.get(),Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(metrics->text(),direct);
        QVERIFY(changePoint(0,"routePointClose"));
        QCOMPARE(metrics->text(),direct);
        QVERIFY(click("simulationVia"));
        pick(0,-144);
        const auto turn=metrics->text();
        QVERIFY(turn!=direct);
        QVERIFY(changePoint(1,"routePointRemove"));
        QCOMPARE(metrics->text(),direct);
        QVERIFY(click("simulationUndo"));
        QCOMPARE(metrics->text(),turn);
        // 窄窗中的清空入口只在航点列表内。关闭列表后可一键恢复整条草稿。
        const auto normalSize=window->size();
        window->resize(460,380);
        QTRY_VERIFY(reachable(button("routePoints")));
        QVERIFY(!button("simulationClear"));
        QVERIFY(changePoint(1,"simulationClear"));
        QVERIFY(!QApplication::activeModalWidget());
        auto* message=window->findChild<QLabel*>("routeUndoMessage");
        QVERIFY(message && message->isVisible() && message->text()==tr("已清空航点"));
        QVERIFY(!save->isEnabled() && !play->isEnabled());
        QVERIFY(click("simulationUndo"));
        QCOMPARE(metrics->text(),turn);
        QVERIFY(!message->isVisible());
        window->resize(normalSize);
        QTRY_COMPARE(map->rect().center(),center);

        // 新的选点不能继续显示针对旧草稿的清空提示。两次键盘撤销依次恢复两份快照。
        QVERIFY(changePoint(0,"simulationClear"));
        QVERIFY(reachable(button("simulationUndo")));
        pick(-165,-75);
        QVERIFY(!message->isVisible() && !button("simulationUndo")->isVisible());
        QVERIFY(reachable(button("routePoints")));
        QTest::keyClick(window.get(),Qt::Key_Z,Qt::ControlModifier);
        QVERIFY(!reachable(button("routePoints")));
        QTest::keyClick(window.get(),Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(metrics->text(),turn);

        // 点击关闭后选择取消，窗口、编辑内容和试播、保存入口必须全部保持原样。
        bool cancelled=false;
        QTimer timer;
        connect(&timer,&QTimer::timeout,this,[&] {
            auto* box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (box && box->button(QMessageBox::Cancel)) {
                cancelled=true;
                box->button(QMessageBox::Cancel)->click();
            }
        });
        timer.start(25);
        QVERIFY(!window->close() && cancelled);
        timer.stop();
        QVERIFY(reachable(save) && reachable(play));
        QCOMPARE(metrics->text(),turn);
        // 取消命名保留未命名草稿，重试保存后才进入查看页。
        QVERIFY(click("routeSave",QMessageBox::Cancel));
        QTRY_VERIFY(reachable(name) && name->text().isEmpty() && reachable(save) && reachable(play));
        QCOMPARE(metrics->text(),turn);
        QVERIFY(click("routeSave",QMessageBox::NoButton,tr("航点调整")));
        QVERIFY(click("routeSaveAs",QMessageBox::NoButton,tr("航点调整备选")));
        QCOMPARE(name->text(),tr("航点调整备选"));

        // 模拟另一窗口写入后，回库重命名不能让旧草稿覆盖新版本。
        QVERIFY(click("routeEdit"));
        speed->setValue(14.);
        const auto modified=metrics->text();
        RouteStore store;
        QString error;
        auto records=store.list(error);
        auto version=std::find_if(records.begin(),records.end(),[&](const auto& r){return r.name==name->text();});
        QVERIFY(version!=records.end());
        version->knots=9.;
        QVERIFY(store.save(*version,error));
        QVERIFY(click("routeLibraryBack"));
        replaceText(search,tr("航点调整备选"));
        QCOMPARE(list->count(),1);
        QVERIFY(click("routeRename",QMessageBox::NoButton,tr("新命名")));
        QVERIFY(click("routeResume"));
        QVERIFY(click("routeSave",QMessageBox::Ok));
        QTRY_VERIFY(reachable(name) && reachable(save) && reachable(button("routeSaveAs")));
        QCOMPARE(speed->value(),14.);
        QCOMPARE(metrics->text(),modified);
        QVERIFY(click("routeSaveAs",QMessageBox::NoButton,tr("保留旧稿")));
        QTRY_VERIFY(!save->isVisible() && reachable(button("routeEdit")));
        QVERIFY(click("routeLibraryBack"));
        replaceText(search,tr("新命名"));
        QCOMPARE(list->count(),1);
        QVERIFY(click("routeOpen"));
        QCOMPARE(speed->value(),9.);
        // 选择同一条记录并在提示中保存，不能重新载入选择前的旧版本。
        QVERIFY(click("routeEdit"));
        speed->setValue(8.);
        QVERIFY(click("routeLibraryBack"));
        replaceText(search,tr("新命名"));
        QCOMPARE(list->count(),1);
        QVERIFY(click("routeOpen",QMessageBox::Save));
        QCOMPARE(speed->value(),8.);
        QVERIFY(reachable(play) && !save->isVisible());
        QVERIFY(click("routeEdit"));
        speed->setValue(10.);
        QVERIFY(click("routeLibraryBack"));
        replaceText(search,tr("新命名"));
        QVERIFY(click("routeOpen",QMessageBox::Discard));
        QCOMPARE(speed->value(),8.);
    }
};

QTEST_MAIN(RouteLibraryUiTest)
#include "route_library_ui_test.moc"
