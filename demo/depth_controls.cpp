// 日间海图的水深设置与当前帧逐单元选线结果。
#include "main_window.h"
#include <enc/qt/map_view.h>

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QListWidget>
#include <QVBoxLayout>

// 使用 SDK 当前值初始化界面；编辑完成后直接重绘当前缓存。
void MainWindow::addDepthControls(QVBoxLayout* panel)
{
    auto* group = new QGroupBox(tr("水深显示"));
    auto* form = new QFormLayout(group);
    const auto addInput = [&](const QString& label, const char* name, double initial) {
        auto* input = new QDoubleSpinBox(group);
        input->setObjectName(name);
        input->setAccessibleName(label);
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
    contourInput_->setToolTip(tr("每幅图取等于设定值的线，缺少时取下一条更深的线。"));
    depthInput_->setToolTip(tr("等于或浅于此值的测深数字加深显示。"));
    soundings_ = new QCheckBox(tr("显示测深值"), group);
    soundings_->setObjectName("showSoundings");
    soundings_->setChecked(initial.showSoundings);
    form->addRow(soundings_);
    safetyContours_ = new QListWidget(group);
    safetyContours_->setObjectName("effectiveSafetyContours");
    safetyContours_->setAccessibleName(tr("各单元实际安全等深线"));
    safetyContours_->setSelectionMode(QAbstractItemView::NoSelection);
    safetyContours_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    safetyContours_->setMaximumHeight(safetyContours_->fontMetrics().height() * 4 + 8);
    form->addRow(new QLabel(tr("各单元实际安全等深线"), group));
    form->addRow(safetyContours_);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    panel->addWidget(group);

    const auto apply = [this] {
        auto settings = map_->depthDisplaySettings();
        settings.safetyContour = contourInput_->value();
        settings.safetyDepth = depthInput_->value();
        settings.showSoundings = soundings_->isChecked();
        map_->setDepthDisplaySettings(settings);
    };
    connect(contourInput_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, apply);
    connect(depthInput_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, apply);
    connect(soundings_, &QCheckBox::toggled, this, apply);
    connect(map_, &enc::qt::MapView::depthDisplayChanged, this, &MainWindow::showSafetyContours);
}

// 图幅顺序与已发布的拼图一致，列出回退值并明确提示无合适线的单元。
void MainWindow::showSafetyContours()
{
    safetyContours_->clear();
    if (!catalog_)
        return;
    for (const auto& [index, actual] : map_->frameSafetyContours()) {
        const auto id = QString::fromStdString(catalog_->cells.at(index).id);
        QString value = tr("无足够深的线");
        if (actual) {
            value = tr("%1 米").arg(*actual);
            if (*actual > map_->depthDisplaySettings().safetyContour)
                value += tr("（取深一档）");
        }
        auto* row = new QListWidgetItem(id + QStringLiteral("  ") + value, safetyContours_);
        row->setToolTip(row->text());
    }
}
