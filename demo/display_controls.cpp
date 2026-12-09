// 图示面板以触控控件操作海图，各控件与命令行参考场景同步使用同一份设置。
#include "main_window.h"
#include <enc/qt/map_view.h>

#include <QActionGroup>
#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

namespace {
// 整行都可触控，保持 Qt 复选框的键盘及辅助功能语义。
class SettingCheckBox final : public QCheckBox {
public:
    using QCheckBox::QCheckBox;
protected:
    bool hitButton(const QPoint& position) const override { return rect().contains(position); }
};
}

// 控件通过同一动作修改地图，并在参考场景或其他控件改动时同步状态。
void MainWindow::addDisplayControls(QVBoxLayout* panel)
{
    using Settings = enc::DepthDisplaySettings;
    auto* card = new QWidget;
    card->setObjectName("settingsCard");
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(8);
    auto* title = new QLabel(tr("海图显示"), card);
    title->setObjectName("settingsSectionTitle");
    layout->addWidget(title);
    panel->addWidget(card);

    const auto bind = [&](const QString& label, const QString& id, QActionGroup* group,
                          std::function<bool(const Settings&)> checked,
                          std::function<void(Settings&, bool)> change) {
        auto* action = new QAction(label, this);
        action->setObjectName(id);
        action->setCheckable(true);
        if (group) group->addAction(action);
        const auto sync = [this, action, checked] {
            action->setChecked(checked(map_->depthDisplaySettings()));
        };
        connect(action, &QAction::triggered, this, [this, change](bool value) {
            auto settings = map_->depthDisplaySettings();
            change(settings, value);
            map_->setDepthDisplaySettings(settings);
        });
        connect(map_, &enc::qt::MapView::depthDisplayChanged, this, sync);
        sync();
        return action;
    };
    const auto checkbox = [this](QAction* action, QWidget* parent) {
        auto* result = new SettingCheckBox(action->text(), parent);
        result->setObjectName(action->objectName() + QStringLiteral("Control"));
        result->setMinimumHeight(44);
        result->setChecked(action->isChecked());
        connect(result, &QCheckBox::clicked, action, &QAction::trigger);
        connect(action, &QAction::toggled, result, &QCheckBox::setChecked);
        return result;
    };
    auto* categories = new QActionGroup(this);
    const QStringList labels{tr("基本"), tr("标准"), tr("全部")};
    const QStringList names{tr("基本显示"), tr("标准显示"), tr("其他显示（全部类别）")};
    auto* segments = new QWidget(card);
    segments->setObjectName("displayCategorySegments");
    auto* row = new QHBoxLayout(segments);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(4);
    for (int i = 0; i < labels.size(); ++i) {
        auto* action = bind(labels[i], QStringLiteral("displayCategory%1").arg(i), categories,
            [i](const Settings& s) { return s.displayCategory == i; },
            [i](Settings& s, bool) { s.displayCategory = i; });
        auto* segment = new QToolButton(segments);
        segment->setObjectName(QStringLiteral("displayCategoryButton%1").arg(i));
        segment->setProperty("settingsSegment", true);
        segment->setDefaultAction(action);
        segment->setAccessibleName(names[i]);
        segment->setToolTip(names[i]);
        segment->setMinimumHeight(44);
        segment->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        row->addWidget(segment, 1);
    }
    layout->addWidget(segments);
    layout->addWidget(checkbox(bind(tr("避让重叠文字"), "declutterText", nullptr,
        [](const Settings& s) { return s.declutterText; },
        [](Settings& s, bool value) { s.declutterText = value; }), card));

    // 图示细节展开后仍直接操作地图，收起时减少常用设置的滚动距离。
    auto* disclosure = new QToolButton(card);
    disclosure->setObjectName("settingsDisclosure");
    disclosure->setText(tr("更多图示与文字"));
    disclosure->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    disclosure->setArrowType(Qt::RightArrow);
    disclosure->setCheckable(true);
    disclosure->setMinimumHeight(44);
    disclosure->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    layout->addWidget(disclosure);
    auto* advanced = new QWidget(card);
    auto* advancedLayout = new QVBoxLayout(advanced);
    advancedLayout->setContentsMargins(0, 0, 0, 0);
    advancedLayout->setSpacing(4);
    advanced->hide();
    layout->addWidget(advanced);
    connect(disclosure, &QToolButton::toggled, advanced, &QWidget::setVisible);
    connect(disclosure, &QToolButton::toggled, disclosure, [disclosure](bool open) {
        disclosure->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
    });

    const auto addOption = [&](const QString& label, const char* id,
                               std::function<bool(const Settings&)> checked,
                               std::function<void(Settings&, bool)> change) {
        advancedLayout->addWidget(checkbox(bind(label, QString::fromLatin1(id), nullptr, checked, change), advanced));
    };
    addOption(tr("符号化边界"), "symbolizedBoundaries", [](const Settings& s) { return s.symbolizedBoundaries; },
        [](Settings& s, bool value) { s.symbolizedBoundaries = value; });
    addOption(tr("简化点符号"), "simplifiedPoints", [](const Settings& s) { return s.simplifiedPoints; },
        [](Settings& s, bool value) { s.simplifiedPoints = value; });
    addOption(tr("海图元对象"), "showMeta", [](const Settings& s) { return s.showMeta; },
        [](Settings& s, bool value) { s.showMeta = value; });
    addOption(tr("测量质量叠加"), "showQuality", [](const Settings& s) { return s.showQuality; },
        [](Settings& s, bool value) {
            s.showQuality = value;
            if (value) s.showMeta = true;
        });
    addOption(tr("锚泊信息"), "showAnchorInfo", [](const Settings& s) { return s.showAnchorInfo; },
        [](Settings& s, bool value) { s.showAnchorInfo = value; });
    addOption(tr("航标名称"), "showAtonText", [](const Settings& s) { return s.showAtonText; },
        [](Settings& s, bool value) { s.showAtonText = value; });
    addOption(tr("灯质说明"), "showLightDescriptions", [](const Settings& s) { return s.showLightDescriptions; },
        [](Settings& s, bool value) { s.showLightDescriptions = value; });

    auto* textTitle = new QLabel(tr("海图文字组"), advanced);
    textTitle->setObjectName("settingsSectionTitle");
    advancedLayout->addWidget(textTitle);
    auto* textButtons = new QHBoxLayout;
    for (const bool on : {true, false}) {
        auto* action = new QAction(on ? tr("显示全部文字") : tr("关闭全部文字"), this);
        action->setObjectName(on ? "allChartText" : "noChartText");
        connect(action, &QAction::triggered, this, [this, on] {
            auto settings = map_->depthDisplaySettings();
            settings.textGroups = on ? std::set<int>{-1} : std::set<int>{};
            map_->setDepthDisplaySettings(settings);
        });
        auto* button = new QPushButton(action->text(), advanced);
        button->setMinimumHeight(44);
        connect(button, &QPushButton::clicked, action, &QAction::trigger);
        textButtons->addWidget(button, 1);
    }
    advancedLayout->addLayout(textButtons);
    const std::set<int> groups{11, 21, 23, 24, 25, 26, 27, 28, 29, 30, 31, 50, 52};
    // 保留 IHO 文字组编号，重要文字和其余文字可以分别批量操作。
    for (bool important : {true, false}) {
        const auto matches = [important](int n) { return important == (n < 20); };
        addOption(important ? tr("重要文字") : tr("其他文字"),
            important ? "importantChartText" : "otherChartText",
            [matches, groups](const Settings& s) {
                return s.textGroups.count(-1) || std::all_of(groups.begin(), groups.end(), [&](int n) {
                    return !matches(n) || s.textGroups.count(n);
                });
            }, [matches, groups](Settings& s, bool on) {
                if (s.textGroups.count(-1)) s.textGroups = groups;
                for (int n : groups) {
                    if (!matches(n)) continue;
                    if (on) s.textGroups.insert(n); else s.textGroups.erase(n);
                }
            });
    }
    auto* textGroups = new QGridLayout;
    textGroups->setHorizontalSpacing(8);
    textGroups->setVerticalSpacing(0);
    int index = 0;
    for (int group : groups) {
        const auto label = group == 21 ? tr("21 名称") :
                           group == 23 ? tr("23 灯质") : tr("文字组 %1").arg(group);
        auto* action = bind(label, QStringLiteral("chartText%1").arg(group), nullptr,
            [group](const Settings& s) { return s.textGroups.count(-1) || s.textGroups.count(group); },
            [group, groups](Settings& s, bool on) {
                if (s.textGroups.count(-1)) s.textGroups = groups;
                if (on) s.textGroups.insert(group); else s.textGroups.erase(group);
            });
        textGroups->addWidget(checkbox(action, advanced), index / 2, index % 2);
        ++index;
    }
    advancedLayout->addLayout(textGroups);
}
