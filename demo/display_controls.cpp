// 图示选项直接作用于当前地图，各场景和宿主通过同一份设置读取与切换。
#include "main_window.h"
#include <enc/qt/map_view.h>
#include "../sdk/qt/lookup_engine.h"
#include <QActionGroup>
#include <QMenu>
#include <QToolBar>
#include <QToolButton>
#include <QSignalBlocker>
#include <QStatusBar>
#include <functional>
#include <algorithm>

// 同步工具栏、参考场景与当前显示设置，菜单打开时也能看到真实状态。
void MainWindow::addDisplayControls(QToolBar* bar)
{
    using Settings = enc::DepthDisplaySettings;
    auto* button = new QToolButton(bar);
    button->setText(tr("图示设置"));
    button->setObjectName("displayOptions");
    button->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(button);
    button->setMenu(menu);
    bar->addWidget(button);
    if (!enc::qt::lookupEngine().ready())
        menu->addAction(tr("显示库不可用：%1").arg(enc::qt::lookupEngine().error()))->setEnabled(false);
    auto* gpu = menu->addAction(tr("GPU 绘制（实验）"));
    gpu->setObjectName("gpuRenderingAction");
    gpu->setCheckable(true);
    connect(gpu, &QAction::triggered, map_, &enc::qt::MapView::setGpuRenderingEnabled);
    connect(map_, &enc::qt::MapView::gpuRenderingChanged, this, [this, gpu](bool enabled, QString detail) {
        const QSignalBlocker lock(gpu);
        gpu->setChecked(enabled);
        if (enabled)
            statusBar()->showMessage(tr("GPU 绘制：%1").arg(detail));
        else if (!detail.isEmpty())
            statusBar()->showMessage(tr("已切回普通绘制：%1").arg(detail));
        else
            statusBar()->clearMessage();
    });
    menu->addSeparator();
    auto bind = [&](QMenu* parent, QString title, QString id, QActionGroup* exclusive,
                    std::function<bool(const Settings&)> checked, std::function<void(Settings&,bool)> change) {
        auto* action = parent->addAction(title);
        action->setObjectName(id);
        action->setCheckable(true);
        if (exclusive) exclusive->addAction(action);
        auto sync = [this, action, checked] {
            const QSignalBlocker lock(action);
            action->setChecked(checked(map_->depthDisplaySettings()));
        };
        connect(action, &QAction::triggered, this, [this, change](bool value) {
            auto settings = map_->depthDisplaySettings();
            change(settings, value);
            map_->setDepthDisplaySettings(settings);
        });
        connect(map_, &enc::qt::MapView::depthDisplayChanged, this, sync);
        sync();
    };
    auto* guides = menu->addAction(tr("附加尺度提示（用途接边和局部倍率）"));
    guides->setObjectName("scaleGuides");
    guides->setCheckable(true);
    connect(guides, &QAction::toggled, map_, &enc::qt::MapView::setScaleGuidesEnabled);
    auto* cats = new QActionGroup(menu);
    const QStringList titles{tr("基本显示"), tr("标准显示"), tr("其他显示（全部类别）")};
    for (int i = 0; i < titles.size(); ++i)
        bind(menu, titles[i], QString("displayCategory%1").arg(i), cats,
             [i](const Settings& s){ return s.displayCategory == i; }, [i](Settings& s,bool){ s.displayCategory = i; });
    menu->addSeparator();
    bind(menu,tr("符号化边界"), "symbolizedBoundaries", nullptr, [](const Settings& s){return s.symbolizedBoundaries;},
         [](Settings& s,bool value){s.symbolizedBoundaries = value;});
    bind(menu,tr("简化点符号"), "simplifiedPoints", nullptr, [](const Settings& s){return s.simplifiedPoints;},
         [](Settings& s,bool value){s.simplifiedPoints = value;});
    bind(menu,tr("海图元对象"), "showMeta", nullptr, [](const Settings& s){return s.showMeta;},
         [](Settings& s,bool value){s.showMeta = value;});
    bind(menu,tr("测量质量叠加"), "showQuality", nullptr, [](const Settings& s){return s.showQuality;},
         [](Settings& s,bool value){s.showQuality = value; if (value) s.showMeta = true;});
    bind(menu,tr("锚泊信息"), "showAnchorInfo", nullptr, [](const Settings& s){return s.showAnchorInfo;},
         [](Settings& s,bool value){s.showAnchorInfo = value;});
    bind(menu,tr("航标名称"), "showAtonText", nullptr, [](const Settings& s){return s.showAtonText;},
         [](Settings& s,bool value){s.showAtonText = value;});
    bind(menu,tr("灯质说明"), "showLightDescriptions", nullptr, [](const Settings& s){return s.showLightDescriptions;},
         [](Settings& s,bool value){s.showLightDescriptions = value;});
    bind(menu,tr("避让重叠文字"), "declutterText", nullptr, [](const Settings& s){return s.declutterText;},
         [](Settings& s,bool value){s.declutterText = value;});
    auto* text = menu->addMenu(tr("文字组"));
    const std::set<int> groups{11,21,23,24,25,26,27,28,29,30,31,50,52};
    for (const bool on : {true,false}) {
        auto* action = text->addAction(on ? tr("显示全部文字") : tr("关闭全部文字"));
        action->setObjectName(on ? "allChartText" : "noChartText");
        connect(action,&QAction::triggered,this,[this,on] {
            auto s = map_->depthDisplaySettings();
            s.textGroups = on ? std::set<int>{-1} : std::set<int>{};
            map_->setDepthDisplaySettings(s);
        });
    }
    text->addSeparator();
    // IHO 将图面文字分为重要文字和其他文字，细分组可以单独选择。
    for (bool important : {true,false}) {
        const auto matches = [important](int n){return important == (n < 20);};
        bind(text,important ? tr("重要文字") : tr("其他文字"),
             important ? "importantChartText" : "otherChartText",nullptr,
             [matches,groups](const Settings& s){
                 return s.textGroups.count(-1) || std::all_of(groups.begin(),groups.end(),[&](int n){
                     return !matches(n) || s.textGroups.count(n);
                 });
             },[matches,groups](Settings& s,bool on){
                 if (s.textGroups.count(-1)) s.textGroups = groups;
                 for (int n : groups) {
                     if (!matches(n)) continue;
                     if (on) s.textGroups.insert(n); else s.textGroups.erase(n);
                 }
             });
    }
    text->addSeparator();
    for (int group : groups)
        bind(text,group == 21 ? tr("21  名称") : (group == 23 ? tr("23  灯质") : tr("文字组 %1").arg(group)),
             QString("chartText%1").arg(group),nullptr,
             [group](const Settings& s){return s.textGroups.count(-1) || s.textGroups.count(group);},
             [group,groups](Settings& s,bool on){
                 if (s.textGroups.count(-1)) s.textGroups = groups;
                 if (on) s.textGroups.insert(group); else s.textGroups.erase(group);
             });
}
