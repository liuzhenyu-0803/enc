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
    QLabel *metrics=nullptr,*note=nullptr;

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
        note=window->findChild<QLabel*>("simulationNote");
        auto* library=window->findChild<QWidget*>("routeLibrary");
        auto* entry=button("simulationButton");
        if (!map || !list || !search || !name || !rate || !speed || !draft || !allowance ||
            !corridor || !beam || !airDraft || !overheadMargin || !metrics || !note ||
            !entry || !library || !button("simulationPlay")) return false;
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
            if (!answered && !newName.isEmpty()) {
                if (auto* input=qobject_cast<QInputDialog*>(dialog)) {
                    answered=true;
                    input->setTextValue(newName);
                    input->accept();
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

    // 所有点可删除，只有非终点可以在后面插点。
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
            auto* insert=dialog->findChild<QAbstractButton*>("routePointInsert");
            if (points && control && remove && insert && row<points->count()) {
                points->setCurrentRow(row);
                const bool last=row+1==points->count();
                if (remove->isEnabled() && insert->isEnabled()==!last && reachable(control)) {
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
        return clicked;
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
        QVERIFY(!reachable(button("routeFinish")));
        QVERIFY(!button("simulationPlay")->isVisible() && !rate->isVisible());
        const auto title=tr("费里角 · 港内试航");
        replaceText(name,title);
        speed->setValue(15.5);
        map->setNativeViewPixels({-76.5772,39.21585},360.*130000*map->devicePixelRatioF(),5000);
        const auto crossing=enc::reference::demoPoint(*map,{-76.578977,39.216081});
        QTRY_VERIFY_WITH_TIMEOUT(enc::reference::demoHitNear(*map,crossing,"LNDARE",618,1),30000);
        QTest::mouseClick(map,Qt::LeftButton,Qt::NoModifier,enc::reference::demoPoint(*map,{-76.58055,39.21520}));
        QVERIFY(!reachable(button("routeFinish")));
        QTest::mouseClick(map,Qt::LeftButton,Qt::NoModifier,enc::reference::demoPoint(*map,{-76.57680,39.21730}));
        const auto direct=metrics->text();
        QVERIFY(click("simulationAuto"));
        draft->setValue(2.);
        allowance->setValue(.5);
        // 加上半船宽仍按原样例的 15 米单侧检查带规划。
        corridor->setValue(13.75);
        QTRY_VERIFY(reachable(beam) && reachable(airDraft) && reachable(overheadMargin));
        QCOMPARE(beam->value(),0.);
        QCOMPARE(airDraft->value(),0.);
        QCOMPARE(overheadMargin->value(),-.01);
        beam->setValue(2.50);
        airDraft->setValue(4.25);
        overheadMargin->setValue(.4);
        QVERIFY(click("routePlanRun"));
        QTRY_VERIFY_WITH_TIMEOUT(reachable(button("routePlanApply")),30000);
        QVERIFY(!reachable(button("routeFinish")));
        QVERIFY(click("routePlanApply"));
        QTRY_VERIFY(metrics->text()!=direct && reachable(button("routeFinish")));
        QVERIFY(!button("simulationPlay")->isVisible() && !rate->isVisible());
        const auto planned=metrics->text();
        const auto report=note->text();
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
        QVERIFY(click("routeFinish"));
        QTRY_VERIFY(reachable(button("simulationPlay")) && reachable(button("routeSave")));
        QVERIFY(!rate->isVisible() && !button("simulationStop")->isVisible());
        QVERIFY(capture("finish"));
        QVERIFY(click("routeSave"));
        QTRY_VERIFY(!button("routeSave")->isEnabled() && reachable(button("routeSaveAs")));
        QVERIFY(capture("ready"));
        QVERIFY(click("simulationPlay"));
        QTRY_VERIFY(reachable(rate) && reachable(button("simulationStop")));
        QVERIFY(!reachable(button("routeEdit")));
        QVERIFY(capture("play"));
        QVERIFY(click("simulationStop"));
        QTRY_VERIFY(reachable(button("routeEdit")) && !rate->isVisible());

        // 新窗口只应从文件恢复输入参数与航线，不得复用上一次图幅的复查结论。
        QVERIFY(openWindow());
        QCOMPARE(list->count(),1);
        QCOMPARE(list->item(0)->text(),title);
        const auto id=list->item(0)->data(Qt::UserRole).toString();
        QVERIFY(!id.isEmpty());
        QVERIFY(click("routeOpen"));
        QTRY_VERIFY(reachable(button("simulationPlay")));
        QVERIFY(click("routeEdit"));
        QTRY_VERIFY(reachable(name));
        QCOMPARE(name->text(),title);
        QCOMPARE(metrics->text(),planned);
        QCOMPARE(speed->value(),15.5);
        QVERIFY(note->text()!=report);
        QVERIFY(click("simulationAuto"));
        QCOMPARE(draft->value(),2.);
        QCOMPARE(allowance->value(),.5);
        QCOMPARE(corridor->value(),13.75);
        QCOMPARE(beam->value(),2.50);
        QCOMPARE(airDraft->value(),4.25);
        QCOMPARE(overheadMargin->value(),.4);
        auto* planning=window->findChild<QLabel*>("routePlanStatus");
        QVERIFY(planning && planning->text().contains(tr("保留起点和终点")));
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
        QVERIFY(click("routeFinish"));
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

    // 在地图和列表间往返，确认取消、撤销、选择指定航段和关闭保护都能保留原稿。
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
        QVERIFY(!reachable(button("routeFinish")));
        pick(120,-60);
        QVERIFY(metrics->text()!=direct);
        QVERIFY(click("simulationUndo"));
        QCOMPARE(metrics->text(),direct);
        QVERIFY(changePoint(0,"routePointInsert"));
        pick(0,-144);
        const auto turn=metrics->text();
        QVERIFY(turn!=direct);
        QVERIFY(changePoint(1,"routePointRemove"));
        QCOMPARE(metrics->text(),direct);
        QVERIFY(click("simulationUndo"));
        QCOMPARE(metrics->text(),turn);
        QVERIFY(click("simulationClear"));
        QVERIFY(!reachable(button("routeFinish")));
        QVERIFY(click("simulationUndo"));
        QCOMPARE(metrics->text(),turn);

        // 点击关闭后选择取消，窗口、编辑内容和模拟门槛必须全部保持原样。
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
        QVERIFY(reachable(button("routeFinish")) && !button("simulationPlay")->isVisible());
        QCOMPARE(metrics->text(),turn);
        QVERIFY(click("routeFinish"));
        QVERIFY(click("routeSave",QMessageBox::NoButton,tr("航点调整")));
        QVERIFY(click("routeSaveAs",QMessageBox::NoButton,tr("航点调整备选")));
        QCOMPARE(name->text(),tr("航点调整备选"));

        // 模拟另一窗口写入后，回库重命名不能让旧草稿覆盖新版本。
        QVERIFY(click("routeEdit"));
        speed->setValue(14.);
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
        QVERIFY(click("routeFinish"));
        QVERIFY(click("routeSave",QMessageBox::Ok));
        QVERIFY(reachable(button("routeSaveAs")));
        QVERIFY(click("routeSaveAs",QMessageBox::NoButton,tr("保留旧稿")));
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
        QVERIFY(reachable(button("simulationPlay")) && !button("routeSave")->isVisible());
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
