// 点选属性页与 SDK 值类型交互，查询期间无需重新打开海图。
#include "feature_inspector.h"
#include <enc/qt/nav_text.h>

#include <QAbstractItemView>
#include <QComboBox>
#include <QCoreApplication>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QScroller>
#include <QSignalBlocker>
#include <QStyleOption>
#include <QStylePainter>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

namespace {

// 用常见海图类别的名称作标题，其他类别保留其 S-57 缩写供查询。
QString categoryName(std::string_view code)
{
    static constexpr std::pair<std::string_view,const char*> names[] = {
        {"ACHARE",QT_TRANSLATE_NOOP("FeatureInspector","锚地")},
        {"BCNCAR",QT_TRANSLATE_NOOP("FeatureInspector","方位立标")},
        {"BCNLAT",QT_TRANSLATE_NOOP("FeatureInspector","侧面立标")},
        {"BOYCAR",QT_TRANSLATE_NOOP("FeatureInspector","方位浮标")},
        {"BOYISD",QT_TRANSLATE_NOOP("FeatureInspector","孤立危险浮标")},
        {"BOYLAT",QT_TRANSLATE_NOOP("FeatureInspector","侧面浮标")},
        {"BOYSAW",QT_TRANSLATE_NOOP("FeatureInspector","安全水域浮标")},
        {"BOYSPP",QT_TRANSLATE_NOOP("FeatureInspector","专用浮标")},
        {"BRIDGE",QT_TRANSLATE_NOOP("FeatureInspector","桥梁")},
        {"COALNE",QT_TRANSLATE_NOOP("FeatureInspector","岸线")},
        {"DAYMAR",QT_TRANSLATE_NOOP("FeatureInspector","日标")},
        {"DEPARE",QT_TRANSLATE_NOOP("FeatureInspector","水深区")},
        {"DEPCNT",QT_TRANSLATE_NOOP("FeatureInspector","等深线")},
        {"DRGARE",QT_TRANSLATE_NOOP("FeatureInspector","疏浚区")},
        {"FAIRWY",QT_TRANSLATE_NOOP("FeatureInspector","航道")},
        {"LIGHTS",QT_TRANSLATE_NOOP("FeatureInspector","灯光")},
        {"LNDARE",QT_TRANSLATE_NOOP("FeatureInspector","陆地")},
        {"LNDMRK",QT_TRANSLATE_NOOP("FeatureInspector","地标")},
        {"OBSTRN",QT_TRANSLATE_NOOP("FeatureInspector","碍航物")},
        {"RESARE",QT_TRANSLATE_NOOP("FeatureInspector","限制区")},
        {"SOUNDG",QT_TRANSLATE_NOOP("FeatureInspector","测深点")},
        {"UWTROC",QT_TRANSLATE_NOOP("FeatureInspector","岩礁")},
        {"WEDKLP",QT_TRANSLATE_NOOP("FeatureInspector","海藻区")},
        {"WRECKS",QT_TRANSLATE_NOOP("FeatureInspector","沉船")}
    };
    for (const auto& [key,name] : names)
        if (code==key) return QCoreApplication::translate("FeatureInspector",name);
    return QString::fromUtf8(code.data(),int(code.size()));
}

// 下拉列表使用可辨认的名称和触摸行高，数据仍保留源记录标识。
class FeatureChoiceDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    // 在不同字体和 DPI 下为手指保留最小点击高度。
    QSize sizeHint(const QStyleOptionViewItem& option,const QModelIndex& index) const override
    {
        const auto size=QStyledItemDelegate::sizeHint(option,index);
        return {size.width(),std::max(size.height(),44)};
    }

protected:
    // 保留系统主题绘制、文本截断和键盘选中样式。
    void initStyleOption(QStyleOptionViewItem* option,const QModelIndex& index) const override
    {
        QStyledItemDelegate::initStyleOption(option,index);
        option->text=index.data(Qt::UserRole).toString();
    }
};

// Qt 5 的折叠组合框不使用列表委托，单独绘制当前项的可读名称。
class FeatureChoices final : public QComboBox {
public:
    using QComboBox::QComboBox;

protected:
    // 只替换标签文字，其余边框、焦点和箭头继续交给主题。
    void paintEvent(QPaintEvent*) override
    {
        QStylePainter painter(this);
        QStyleOptionComboBox option;
        initStyleOption(&option);
        option.currentText=currentData(Qt::UserRole).toString();
        painter.drawComplexControl(QStyle::CC_ComboBox,option);
        painter.drawControl(QStyle::CE_ComboBoxLabel,option);
    }
};

// 同一图幅可在局部更换要素，匹配完整点选标识才能保留原选择。
bool sameFeature(const enc::qt::FeatureHit& a,const enc::qt::FeatureHit& b)
{
    return a.cellId==b.cellId && a.feature.recordId==b.feature.recordId &&
           a.feature.objectClass==b.feature.objectClass && a.soundingDepth==b.soundingDepth;
}

} // namespace

// 用选择框保留重叠要素的绘制次序，属性值可直接选择和复制。
FeatureInspector::FeatureInspector(QWidget* parent) : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(8);
    title_ = new QLabel(this);
    title_->setObjectName("featureTitle");
    title_->setWordWrap(true);
    title_->setTextFormat(Qt::PlainText);
    status_ = new QLabel(this);
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::PlainText);
    status_->setObjectName("featureStatus");
    objects_ = new FeatureChoices(this);
    objects_->setObjectName("pickedObjects");
    objects_->setAccessibleName(tr("选择此处的海图要素"));
    objects_->setMinimumHeight(44);
    objects_->setMinimumContentsLength(12);
    objects_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    objects_->setItemDelegate(new FeatureChoiceDelegate(objects_));
    QScroller::grabGesture(objects_->view()->viewport(),QScroller::TouchGesture);
    table_ = new QTableWidget(0, 2, this);
    table_->setObjectName("featureProperties");
    table_->setAccessibleName(tr("海图要素信息"));
    table_->setHorizontalHeaderLabels({tr("属性"), tr("值")});
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->horizontalHeader()->hide();
    table_->verticalHeader()->hide();
    table_->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    table_->verticalHeader()->setDefaultSectionSize(40);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setAlternatingRowColors(true);
    table_->setShowGrid(false);
    table_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    QScroller::grabGesture(table_->viewport(),QScroller::TouchGesture);
    technical_ = new QPushButton(tr("查看原始属性"),this);
    technical_->setObjectName("featureTechnicalDetails");
    technical_->setCheckable(true);
    technical_->setMinimumHeight(44);
    layout->addWidget(title_);
    layout->addWidget(status_);
    layout->addWidget(objects_);
    layout->addWidget(technical_);
    layout->addWidget(table_);
    layout->addStretch();
    connect(objects_, qOverload<int>(&QComboBox::currentIndexChanged), this, &FeatureInspector::showObject);
    connect(technical_, &QPushButton::toggled, this, &FeatureInspector::updateTechnicalRows);
    showHits({},false);
}

// 清空点选对象和展开状态，下一次选择从常用信息开始。
void FeatureInspector::clear()
{
    if (!hits_.empty()) showHits({},false);
}

// 帧更新时只在源数据变化后重建下拉内容，避免打断正在进行的选择。
void FeatureInspector::showHits(std::vector<enc::qt::FeatureHit> hits, bool preserveSelection)
{
    if (preserveSelection && std::equal(hits.begin(),hits.end(),hits_.begin(),hits_.end(),[](const auto& a,const auto& b) {
            return sameFeature(a,b) && a.feature.name==b.feature.name && a.feature.attributes==b.feature.attributes;
        })) return;
    int selected = 0;
    const int current = objects_->currentIndex();
    if (preserveSelection && current >= 0 && current < static_cast<int>(hits_.size())) {
        const auto& old = hits_[current];
        for (int i = 0; i < static_cast<int>(hits.size()); ++i) {
            if (sameFeature(hits[i],old)) {
                selected = i;
                break;
            }
        }
    }
    if (!preserveSelection) technical_->setChecked(false);
    hits_ = std::move(hits);
    const QSignalBlocker blocker(objects_);
    objects_->clear();
    for (const auto& hit : hits_) {
        const auto name=QString::fromStdString(hit.feature.name).simplified();
        auto title = QString::fromStdString(hit.feature.objectClass);
        if (!name.isEmpty()) title += QStringLiteral(" · ") + name;
        title += tr("  #%1").arg(hit.feature.recordId);
        const auto readable=name.isEmpty() ? categoryName(hit.feature.objectClass) : name;
        const auto choice=tr("%1 · #%2").arg(readable).arg(hit.feature.recordId);
        objects_->addItem(title,choice);
        objects_->setItemData(objects_->count()-1,choice,Qt::ToolTipRole);
    }
    objects_->setVisible(hits_.size()>1);
    objects_->setCurrentIndex(hits_.empty() ? -1 : selected);
    showObject(objects_->currentIndex());
}

// 把安全相关读数提前显示，完整的源记录供进一步核对。
void FeatureInspector::showObject(int index)
{
    table_->setRowCount(0);
    summaryRows_=0;
    const bool valid=index>=0 && index<static_cast<int>(hits_.size());
    title_->setVisible(valid);
    technical_->setVisible(valid);
    table_->setVisible(valid);
    if (!valid) {
        status_->setText(tr("此处没有可查询的海图要素。"));
        status_->show();
        return;
    }
    const auto& hit = hits_[index];
    const auto name=QString::fromStdString(hit.feature.name).simplified();
    const auto kind=categoryName(hit.feature.objectClass);
    title_->setText(name.isEmpty() ? kind : name);
    status_->setText(kind);
    status_->setVisible(!name.isEmpty());
    objects_->setAccessibleDescription(objects_->currentData(Qt::UserRole).toString());
    const auto row = [this](const QString& label, const QString& value) {
        const int i = table_->rowCount();
        table_->insertRow(i);
        table_->setItem(i, 0, new QTableWidgetItem(label));
        auto* cell = new QTableWidgetItem(value);
        cell->setToolTip(value);
        table_->setItem(i, 1, cell);
    };
    row(tr("来源单元"), QString::fromStdString(hit.cellId));
    if (hit.feature.objectClass == "LIGHTS") {
        const auto description = enc::qt::lightDescription(hit.feature);
        if (!description.isEmpty())
            row(tr("灯质"), description);
    }
    if (hit.soundingDepth)
        row(tr("测深（米）"), QString::number(*hit.soundingDepth));
    if (hit.feature.objectClass=="DEPARE" || hit.feature.objectClass=="DRGARE") {
        const auto lower=hit.feature.attribute("DRVAL1"),upper=hit.feature.attribute("DRVAL2");
        if (!lower.empty() && !upper.empty())
            row(tr("水深范围（米）"),tr("%1 至 %2").arg(QString::fromUtf8(lower.data(),int(lower.size())),
                                                QString::fromUtf8(upper.data(),int(upper.size()))));
    } else {
        const auto value=hit.feature.attribute(hit.feature.objectClass=="DEPCNT" ? "VALDCO" : "VALSOU");
        if (!value.empty()) row(tr("海图水深（米）"),QString::fromUtf8(value.data(),int(value.size())));
    }
    summaryRows_=table_->rowCount();
    row(tr("要素类别"), QString::fromStdString(hit.feature.objectClass));
    row(tr("记录号 RCID"), QString::number(hit.feature.recordId));
    if (!name.isEmpty()) row(tr("名称"),QString::fromStdString(hit.feature.name));
    for (const auto& [name, value] : hit.feature.attributes)
        row(QString::fromStdString(name), QString::fromStdString(value));
    updateTechnicalRows();
}

// 核查时可展开全部记录；收起后缩短列表并回到顶部。
void FeatureInspector::updateTechnicalRows()
{
    const bool expanded=technical_->isChecked();
    technical_->setText(expanded ? tr("收起原始属性") : tr("查看原始属性"));
    for (int i=summaryRows_;i<table_->rowCount();++i) table_->setRowHidden(i,!expanded);
    const int rows=expanded ? table_->rowCount() : summaryRows_;
    table_->setMaximumHeight(std::min(rows,6)*table_->verticalHeader()->defaultSectionSize()+2*table_->frameWidth());
    if (!expanded) table_->scrollToTop();
}
