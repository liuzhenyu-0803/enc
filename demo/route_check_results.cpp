// 风险列表与标绘层共用报告下标，地图点击、定位和插点均回到原航段。
#include "route_check_panel.h"
#include "simulation_overlay.h"
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <array>
#include <cmath>

using namespace enc::nav;

namespace {
// 同一片陆地在检查带内与穿过中心线是两种不同情形。
QString kindName(const RiskItem& item)
{
    switch (item.kind) {
    case RiskKind::Land: return item.level==RiskLevel::Danger?QStringLiteral("航线穿陆"):QStringLiteral("邻近陆地");
    case RiskKind::ShallowArea: return QStringLiteral("浅水区");
    case RiskKind::Sounding: return QStringLiteral("浅测深点");
    case RiskKind::Rock: return QStringLiteral("水下岩礁");
    case RiskKind::Wreck: return QStringLiteral("沉船");
    case RiskKind::Obstruction: return QStringLiteral("碍航物");
    case RiskKind::NoCoverage: return QStringLiteral("缺少海图覆盖");
    case RiskKind::NoDepth: return QStringLiteral("水深资料不足");
    case RiskKind::DataError: return QStringLiteral("图幅读取异常");
    case RiskKind::Barrier: return QStringLiteral("构筑物或进入限制");
    }
    return {};
}

// 里程按整条航线累计，短距离保留米，长距离换算海里。
QString mileage(double m)
{
    return m<1852 ? QStringLiteral("%1 m").arg(qRound(m)):QStringLiteral("%1 海里").arg(m/1852.,0,'f',2);
}
}

// 上半部分按等级查看发现，下半部分给出源记录与选中航段的动作。
void RouteCheckPanel::buildResults(QVBoxLayout* body)
{
    results_=new QWidget;
    auto* box=new QVBoxLayout(results_);
    box->setContentsMargins(0,0,0,0);
    box->setSpacing(7);
    filter_=new QComboBox;
    filter_->setObjectName("routeCheckFilter");
    filter_->setAccessibleName(tr("按风险等级筛选列表"));
    box->addWidget(filter_);
    list_=new QListWidget;
    list_->setObjectName("routeCheckResults");
    list_->setAccessibleName(tr("按航程排列的检查记录"));
    list_->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Ignored);
    list_->setUniformItemSizes(true);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    box->addWidget(list_,1);
    detail_=new QLabel;
    detail_->setTextFormat(Qt::PlainText);
    detail_->setWordWrap(true);
    detail_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detail_->setObjectName("routeCheckDetail");
    box->addWidget(detail_);
    auto* actions=new QHBoxLayout;
    locate_=new QPushButton(tr("地图定位"));
    locate_->setObjectName("routeCheckLocate");
    insert_=new QPushButton(tr("在本段加点"));
    insert_->setObjectName("routeCheckInsert");
    actions->addWidget(locate_);
    actions->addWidget(insert_);
    box->addLayout(actions);
    body->addWidget(results_,1);
    results_->hide();
    connect(filter_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{ populate(); });
    connect(list_,&QListWidget::currentRowChanged,this,[this]{select(selected());});
    connect(list_,&QListWidget::itemActivated,this,[this]{locate();});
    connect(locate_,&QPushButton::clicked,this,&RouteCheckPanel::locate);
    connect(insert_,&QPushButton::clicked,this,[this] {
        const int i=selected();
        if (i>=0 && onInsert) {
            dismiss();
            onInsert(report_->items[i].leg);
        }
    });
}

// 统计危险、注意与资料不足，不能用风险数量为零推断可以通航。
void RouteCheckPanel::publish(std::shared_ptr<const RiskReport> report)
{
    report_=std::move(report);
    stale_=false;
    overlay_->setReport(report_);
    const auto cells=tr("读取 %1 幅图").arg(report_->cellsRead);
    if (report_->items.empty()) {
        status(tr("在所选范围内未发现匹配项 · %1").arg(cells),tr("未发现匹配项"));
        return;
    }
    std::array<int,3> counts{};
    for (const auto& item:report_->items) ++counts[int(item.level)];
    const QSignalBlocker blocker(filter_);
    filter_->clear();
    filter_->addItem(tr("全部 %1 项   ·   %2").arg(report_->items.size()).arg(cells),-1);
    const QStringList levels={tr("危险"),tr("注意"),tr("资料不足")};
    QStringList breakdown;
    for (int i=0;i<3;++i) {
        if (!counts[i]) continue;
        const auto text=tr("%1 %2").arg(levels[i]).arg(counts[i]);
        filter_->addItem(text,i);
        breakdown<<text;
    }
    status(breakdown.join(tr("    ")),breakdown.join(tr(" · ")),true);
    results_->show();
    populate();
}

// 筛选后首先选中最高等级的首项，切换结果时不擅自移动相机。
void RouteCheckPanel::populate()
{
    if (!report_) return;
    const int level=filter_->currentData().toInt();
    int bestRow=-1;
    auto highest=RiskLevel::Unknown;
    {
        const QSignalBlocker blocker(list_);
        list_->clear();
        list_->setUpdatesEnabled(false);
        for (int i=0;i<int(report_->items.size());++i) {
            const auto& r=report_->items[i];
            if (level>=0 && level!=int(r.level)) continue;
            const QString prefix=r.level==RiskLevel::Danger?tr("危险"):r.level==RiskLevel::Caution?tr("注意"):tr("未知");
            const bool located=r.kind!=RiskKind::DataError || !r.cellId.empty();
            auto text=tr("%1  %2").arg(prefix,kindName(r));
            if (located) text+=tr("   第 %1 段 · %2").arg(r.leg+1).arg(mileage(r.fromMeters));
            if (r.depth) text+=tr("   %1%2 m").arg(r.kind==RiskKind::ShallowArea?tr("下限 "):tr("标深 ")).arg(*r.depth);
            auto* item=new QListWidgetItem(text,list_);
            item->setToolTip(text);
            item->setData(Qt::UserRole,int(r.kind));
            item->setData(Qt::UserRole+1,i);
            item->setForeground(QColor(r.level==RiskLevel::Danger?"#ffaca2":r.level==RiskLevel::Caution?"#ffcf86":"#d2e0e7"));
            if (bestRow<0 || r.level<highest) {
                bestRow=list_->count()-1;
                highest=r.level;
            }
        }
        list_->setMinimumHeight(list_->count()==1?36:68);
        list_->setMaximumHeight(6+std::min(list_->count(),7)*34);
        list_->setUpdatesEnabled(true);
    }
    if (bestRow>=0) list_->setCurrentRow(bestRow);
    else select(-1);
}

// 保留报告原始下标，防止筛选后误操作另一个航段。
int RouteCheckPanel::selected() const
{
    const auto* item=list_->currentItem();
    return item && report_ ? item->data(Qt::UserRole+1).toInt() : -1;
}

// 详情明确标注是下限、标深还是缺测，显示对应的图幅和原始记录。
void RouteCheckPanel::select(int index)
{
    overlay_->selectRisk(index);
    locate_->setEnabled(index>=0);
    insert_->setEnabled(index>=0);
    if (index<0) { detail_->clear(); return; }
    const auto& r=report_->items[index];
    auto range=tr("距起点 %1").arg(mileage(r.fromMeters));
    if (r.toMeters-r.fromMeters>=1.) range+=tr(" – %1").arg(mileage(r.toMeters));
    if (r.depth)
        range+=tr("   %1 %2 m").arg(r.kind==RiskKind::ShallowArea?tr("下限"):tr("标深")).arg(*r.depth);
    QString source=QString::fromStdString(r.cellId);
    if (r.recordId) source+=tr("  #%1").arg(r.recordId);
    QStringList lines{range};
    if (!r.note.empty()) lines<<QString::fromStdString(r.note);
    if (r.featurePosition) {
        const auto pos=*r.featurePosition;
        lines<<tr("物标 %1°%2  %3°%4")
            .arg(std::abs(pos.lat),0,'f',5).arg(pos.lat<0?"S":"N")
            .arg(std::abs(pos.lon),0,'f',5).arg(pos.lon<0?"W":"E");
    }
    if (!source.isEmpty()) lines<<source;
    const bool global=r.kind==RiskKind::DataError && r.cellId.empty();
    if (global) {
        lines.removeFirst();
        locate_->setEnabled(false);
        insert_->setEnabled(false);
        overlay_->selectRisk(-1);
    }
    detail_->setText(lines.join(QChar::LineFeed));
    revealActions();
}

// 小窗口先收起挡住视野的检查页，用户可从检查入口返回同一条记录。
void RouteCheckPanel::locate()
{
    const int i=selected();
    if (i<0 || !locate_->isEnabled()) return;
    if (parentWidget()->width()<850 || parentWidget()->height()<530) dismiss();
    overlay_->focusRisk(i);
}
