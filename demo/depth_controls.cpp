// 日间海图的水深设置与当前帧逐单元选线结果。
#include "main_window.h"
#include <enc/qt/map_view.h>

#include <QCheckBox>
#include <QComboBox>
#include <QSignalBlocker>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QListWidget>
#include <QVBoxLayout>

// 使用 SDK 当前值初始化界面；编辑完成后直接重绘当前缓存。
void MainWindow::addDepthControls(QVBoxLayout* panel)
{
    auto* group = new QWidget;
    group->setObjectName("settingsCard");
    auto* card = new QVBoxLayout(group);
    card->setContentsMargins(16, 14, 16, 14);
    card->setSpacing(8);
    auto* title = new QLabel(tr("水深显示"), group);
    title->setObjectName("settingsSectionTitle");
    card->addWidget(title);
    auto* form = new QFormLayout;
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(8);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    card->addLayout(form);
    const auto addInput = [&](const QString& label, const char* name, double initial) {
        auto* input = new QDoubleSpinBox(group);
        input->setObjectName(name);
        input->setAccessibleName(label);
        input->setMinimumHeight(44);
        input->setButtonSymbols(QAbstractSpinBox::PlusMinus);
        input->setDecimals(2);
        input->setRange(0, 12000);
        input->setSuffix(tr(" 米"));
        input->setKeyboardTracking(false);
        input->setValue(initial);
        form->addRow(label, input);
        return input;
    };
    const auto initial = map_->depthDisplaySettings();
    contourInput_ = addInput(tr("安全等深线"), "safetyContourInput", initial.safetyContour);
    depthInput_ = addInput(tr("安全水深"), "safetyDepthInput", initial.safetyDepth);
    auto* shallow = addInput(tr("浅水等深线"), "shallowContourInput", initial.shallowContour);
    auto* deep = addInput(tr("深水等深线"), "deepContourInput", initial.deepContour);
    auto* twoShades = new QCheckBox(tr("两档水色"), group);
    twoShades->setObjectName("twoDepthShades");
    twoShades->setMinimumHeight(44);
    twoShades->setChecked(initial.twoDepthShades);
    form->addRow(twoShades);
    auto* units = new QComboBox(group);
    units->setObjectName("soundingDepthUnit");
    units->setMinimumHeight(44);
    units->addItems({tr("英尺"), tr("米"), tr("英寻")});
    units->setCurrentIndex(static_cast<int>(initial.depthUnit));
    form->addRow(tr("测深标注单位"), units);
    contourInput_->setToolTip(tr("每幅图在深水等深线以内选取达到设定值的最浅一档。"));
    depthInput_->setToolTip(tr("原版在所选单位中修正 0.01 后比较安全水深，修正值不超过阈值时用深色显示。"));
    soundings_ = new QCheckBox(tr("显示测深值"), group);
    soundings_->setObjectName("showSoundings");
    soundings_->setMinimumHeight(44);
    soundings_->setChecked(initial.showSoundings);
    form->addRow(soundings_);
    safetyContours_ = new QListWidget(group);
    safetyContours_->setObjectName("effectiveSafetyContours");
    safetyContours_->setAccessibleName(tr("各单元实际安全等深线"));
    safetyContours_->setSelectionMode(QAbstractItemView::NoSelection);
    safetyContours_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    safetyContours_->setMinimumHeight(52);
    safetyContours_->setMaximumHeight(qMax(76, safetyContours_->fontMetrics().height() * 4 + 16));
    auto* actualTitle = new QLabel(tr("各单元实际安全等深线"), group);
    actualTitle->setObjectName("settingsSectionTitle");
    actualTitle->setWordWrap(true);
    card->addWidget(actualTitle);
    card->addWidget(safetyContours_);
    panel->addWidget(group);

    const auto apply = [this, shallow, deep, twoShades, units] {
        auto settings = map_->depthDisplaySettings();
        settings.shallowContour = shallow->value();
        settings.deepContour = deep->value();
        settings.depthUnit = static_cast<enc::DepthUnit>(units->currentIndex());
        settings.twoDepthShades = twoShades->isChecked();
        settings.safetyContour = contourInput_->value();
        settings.safetyDepth = depthInput_->value();
        settings.showSoundings = soundings_->isChecked();
        map_->setDepthDisplaySettings(settings);
    };
    connect(shallow, qOverload<double>(&QDoubleSpinBox::valueChanged), this, apply);
    connect(deep, qOverload<double>(&QDoubleSpinBox::valueChanged), this, apply);
    connect(units, qOverload<int>(&QComboBox::currentIndexChanged), this, apply);
    connect(twoShades, &QCheckBox::toggled, this, apply);
    connect(map_, &enc::qt::MapView::depthDisplayChanged, this, [this, shallow, deep, twoShades, units] {
        const auto& settings = map_->depthDisplaySettings();
        const QSignalBlocker a(shallow), b(deep), c(twoShades), d(units), e(contourInput_), f(depthInput_), g(soundings_);
        shallow->setValue(settings.shallowContour);
        deep->setValue(settings.deepContour);
        units->setCurrentIndex(static_cast<int>(settings.depthUnit));
        twoShades->setChecked(settings.twoDepthShades);
        contourInput_->setValue(settings.safetyContour);
        depthInput_->setValue(settings.safetyDepth);
        soundings_->setChecked(settings.showSoundings);
    });
    connect(contourInput_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, apply);
    connect(depthInput_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, apply);
    connect(soundings_, &QCheckBox::toggled, this, apply);
    connect(map_, &enc::qt::MapView::depthDisplayChanged, this, &MainWindow::showSafetyContours);
}

// 图幅顺序与已发布的拼图一致，列出回退值并明确提示无合适线的单元。
void MainWindow::showSafetyContours()
{
    if (!catalog_) {
        safetyContours_->clear();
        return;
    }
    int rowIndex = 0;
    for (const auto& [index, actual] : map_->frameSafetyContours()) {
        const auto id = QString::fromStdString(catalog_->cells.at(index).id);
        QString value = tr("深水分界以内无足够深的线");
        if (actual) {
            value = tr("%1 米").arg(*actual);
            if (*actual > map_->depthDisplaySettings().safetyContour)
                value += tr("（取深一档）");
        }
        // 各单元结果未变时复用行，保持设置面板内当前的滚动位置。
        const auto text = id + QStringLiteral("  ") + value;
        auto* row = safetyContours_->item(rowIndex++);
        if (!row) row = new QListWidgetItem(safetyContours_);
        if (row->text() != text) {
            row->setText(text);
            row->setToolTip(text);
        }
    }
    while (rowIndex < safetyContours_->count()) delete safetyContours_->takeItem(rowIndex);
}
