// 点选属性页与 SDK 值类型交互，查询期间无需重新打开海图。
#include "feature_inspector.h"
#include <enc/qt/nav_text.h>

#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

// 用选择框保留重叠要素的绘制次序，属性值可直接选择和复制。
FeatureInspector::FeatureInspector(QWidget* parent) : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    status_ = new QLabel(this);
    status_->setWordWrap(true);
    status_->setObjectName("featureStatus");
    objects_ = new QComboBox(this);
    objects_->setObjectName("pickedObjects");
    objects_->setAccessibleName(tr("命中要素"));
    objects_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    table_ = new QTableWidget(0, 2, this);
    table_->setObjectName("featureProperties");
    table_->setHorizontalHeaderLabels({tr("属性"), tr("值")});
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->verticalHeader()->hide();
    table_->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setAlternatingRowColors(true);
    layout->addWidget(status_);
    layout->addWidget(objects_);
    layout->addWidget(table_, 1);
    connect(objects_, qOverload<int>(&QComboBox::currentIndexChanged), this, &FeatureInspector::showObject);
    clear();
}

void FeatureInspector::clear()
{
    if (!hits_.empty())
        showHits({}, false);
    objects_->setEnabled(false);
    status_->setText(tr("请在日间海图上点击要素。"));
}

void FeatureInspector::showHits(std::vector<enc::qt::FeatureHit> hits, bool preserveSelection)
{
    int selected = 0;
    const int current = objects_->currentIndex();
    if (preserveSelection && current >= 0 && current < static_cast<int>(hits_.size())) {
        const auto& old = hits_[current];
        for (int i = 0; i < static_cast<int>(hits.size()); ++i) {
            if (hits[i].cellId == old.cellId && hits[i].feature.recordId == old.feature.recordId &&
                hits[i].feature.objectClass == old.feature.objectClass && hits[i].soundingDepth == old.soundingDepth) {
                selected = i;
                break;
            }
        }
    }
    hits_ = std::move(hits);
    const QSignalBlocker blocker(objects_);
    objects_->clear();
    for (const auto& hit : hits_) {
        auto title = QString::fromStdString(hit.feature.objectClass);
        if (!hit.feature.name.empty())
            title += QStringLiteral(" · ") + QString::fromStdString(hit.feature.name);
        title += tr("  #%1").arg(hit.feature.recordId);
        objects_->addItem(title);
        objects_->setItemData(objects_->count() - 1, title, Qt::ToolTipRole);
    }
    objects_->setEnabled(!hits_.empty());
    objects_->setCurrentIndex(hits_.empty() ? -1 : selected);
    status_->setText(hits_.empty() ? tr("此处没有可查询的可见要素。")
                                   : tr("命中 %1 个要素，按图上从上到下排列。").arg(hits_.size()));
    showObject(objects_->currentIndex());
}

void FeatureInspector::showObject(int index)
{
    table_->setRowCount(0);
    if (index < 0 || index >= static_cast<int>(hits_.size()))
        return;
    const auto& hit = hits_[index];
    const auto row = [this](const QString& label, const QString& value) {
        const int i = table_->rowCount();
        table_->insertRow(i);
        table_->setItem(i, 0, new QTableWidgetItem(label));
        auto* cell = new QTableWidgetItem(value);
        cell->setToolTip(value);
        table_->setItem(i, 1, cell);
    };
    row(tr("来源单元"), QString::fromStdString(hit.cellId));
    row(tr("要素类别"), QString::fromStdString(hit.feature.objectClass));
    row(tr("记录号 RCID"), QString::number(hit.feature.recordId));
    if (!hit.feature.name.empty())
        row(tr("名称"), QString::fromStdString(hit.feature.name));
    if (hit.feature.objectClass == "LIGHTS") {
        const auto description = enc::qt::lightDescription(hit.feature);
        if (!description.isEmpty())
            row(tr("灯质"), description);
    }
    if (hit.soundingDepth)
        row(tr("测深（米）"), QString::number(*hit.soundingDepth));
    for (const auto& [name, value] : hit.feature.attributes)
        row(QString::fromStdString(name), QString::fromStdString(value));
}
