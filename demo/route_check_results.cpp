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
#include <algorithm>
#include <array>
#include <cmath>

using namespace enc::nav;

namespace {
// 显示顺序独立于 SDK 枚举值。待核实优先于一般注意，明确通过排在最后。
constexpr std::array<RiskLevel,4> priority{
    RiskLevel::Danger,RiskLevel::Unknown,RiskLevel::Caution,RiskLevel::Clear
};

// 手动检查与规划预览都使用同一组风险名称。
QString levelName(RiskLevel level)
{
    switch (level) {
    case RiskLevel::Danger: return QStringLiteral("危险");
    case RiskLevel::Unknown: return QStringLiteral("待核实");
    case RiskLevel::Caution: return QStringLiteral("注意");
    case RiskLevel::Clear: return QStringLiteral("满足条件");
    }
    return {};
}

// 保留文字级别，在深色底上用高亮前景区分同一路段里的多条记录。
QColor levelColor(RiskLevel level)
{
    switch (level) {
    case RiskLevel::Danger: return QColor("#ffaca2");
    case RiskLevel::Unknown: return QColor("#ffb172");
    case RiskLevel::Caution: return QColor("#ffe483");
    case RiskLevel::Clear: return QColor("#89e7bd");
    }
    return {};
}

// 同一片陆地在检查带内与穿过中心线是两种不同情形。
QString kindName(const RiskItem& item)
{
    if (!item.title.empty()) return QString::fromStdString(item.title);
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
    case RiskKind::Barrier: return QStringLiteral("构筑物");
    case RiskKind::Restriction: return QStringLiteral("通行限制");
    case RiskKind::Bridge: return QStringLiteral("桥梁");
    case RiskKind::Pier: return QStringLiteral("桥墩");
    }
    return {};
}

// 里程按整条航线累计，短距离保留米，长距离换算海里。
QString mileage(double m)
{
    return m<1852 ? QStringLiteral("%1 m").arg(qRound(m)):QStringLiteral("%1 海里").arg(m/1852.,0,'f',2);
}

// 图号与记录号成对显示，避免误把同一编号的其他图幅物标当作依据。
QString sourceId(const RiskItem& item)
{
    auto source=QString::fromStdString(item.cellId);
    if (item.recordId) source+=QStringLiteral("  #%1").arg(item.recordId);
    return source;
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
    auto* actions=new QHBoxLayout;
    locate_=new QPushButton(tr("地图定位"));
    locate_->setObjectName("routeCheckLocate");
    insert_=new QPushButton(tr("在本段加点"));
    insert_->setObjectName("routeCheckInsert");
    actions->addWidget(locate_);
    actions->addWidget(insert_);
    box->addLayout(actions);
    // 说明可能引用长篇海图原文，先放定位操作，使选中记录与操作始终相邻。
    box->addWidget(detail_);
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

// 按风险等级筛选。底部状态保持简短，单独指出缺图或缺深，避免把资料不足说成通行条件。
void RouteCheckPanel::publish(std::shared_ptr<const RiskReport> report,bool verified)
{
    report_=std::move(report);
    stale_=false;
    overlay_->setReport(report_);
    const auto cells=tr("读取 %1 幅图").arg(report_->cellsRead);
    if (report_->items.empty()) {
        status(tr("在所选范围内未发现匹配项 · %1").arg(cells),tr("未发现匹配项"));
        return;
    }
    std::array<int,priority.size()> counts{};
    bool incomplete=false;
    for (const auto& item:report_->items) {
        ++counts[int(item.level)];
        if (item.kind==RiskKind::DataError || item.kind==RiskKind::NoCoverage || item.kind==RiskKind::NoDepth)
            incomplete=true;
    }
    const QSignalBlocker blocker(filter_);
    filter_->clear();
    filter_->addItem(tr("全部 %1 项   ·   %2").arg(report_->items.size()).arg(cells),-1);
    QStringList breakdown;
    for (auto level:priority) {
        const int i=int(level);
        if (!counts[i]) continue;
        const auto text=tr("%1 %2").arg(levelName(level)).arg(counts[i]);
        filter_->addItem(text,i);
        breakdown<<text;
    }
    auto summary=breakdown.size()>2?breakdown.first()+tr(" 等"):breakdown.join(tr(" · "));
    if (incomplete) summary=counts[int(RiskLevel::Danger)]?breakdown.first()+tr(" · 资料不足"):tr("资料不足 · 待核实");
    if (verified) summary=tr("已复查 · %1").arg(breakdown.first());
    status(breakdown.join(tr("    ")),summary,counts[int(RiskLevel::Clear)]!=int(report_->items.size()));
    parameters_->setChecked(false);
    results_->show();
    populate();
}

// 筛选后首先选中最高等级的首项，切换结果时不擅自移动相机。
void RouteCheckPanel::populate()
{
    if (!report_) return;
    const int level=filter_->currentData().toInt();
    int bestRow=-1;
    auto highest=priority.end();
    {
        const QSignalBlocker blocker(list_);
        list_->clear();
        list_->setUpdatesEnabled(false);
        for (int i=0;i<int(report_->items.size());++i) {
            const auto& r=report_->items[i];
            if (level>=0 && level!=int(r.level)) continue;
            const auto prefix=levelName(r.level);
            const bool located=r.kind!=RiskKind::DataError || !r.cellId.empty();
            auto name=kindName(r);
            if (name.endsWith(prefix)) name.chop(prefix.size());
            auto text=tr("%1  %2").arg(prefix,name);
            if (located) text+=tr("   第 %1 段 · %2").arg(r.leg+1).arg(mileage(r.fromMeters));
            if (r.depth) text+=tr("   %1%2 m").arg(r.kind==RiskKind::ShallowArea?tr("下限 "):tr("标深 ")).arg(*r.depth);
            auto* item=new QListWidgetItem(text,list_);
            item->setToolTip(QStringLiteral("<qt>")+text.toHtmlEscaped()+QStringLiteral("</qt>"));
            item->setData(Qt::UserRole,int(r.kind));
            item->setData(Qt::UserRole+1,i);
            item->setForeground(levelColor(r.level));
            const auto rank=std::find(priority.begin(),priority.end(),r.level);
            if (rank<highest) {
                bestRow=list_->count()-1;
                highest=rank;
            }
        }
        list_->setMinimumHeight(4+32*std::min(4,list_->count()));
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
    const auto source=sourceId(r);
    QStringList lines{range};
    if (!r.title.empty()) lines<<kindName(r);
    if (!source.isEmpty()) lines<<source;
    if (r.level==RiskLevel::Caution)
        lines<<(r.blocksPlanning?tr("自动规划将避让此处。"):tr("此项不阻断航行规划。"));
    if (!r.note.empty()) lines<<QString::fromStdString(r.note);
    if (r.featurePosition) {
        const auto pos=*r.featurePosition;
        lines<<tr("物标 %1°%2  %3°%4")
            .arg(std::abs(pos.lat),0,'f',5).arg(pos.lat<0?"S":"N")
            .arg(std::abs(pos.lon),0,'f',5).arg(pos.lon<0?"W":"E");
    }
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

// 确认采用前即可看到复查所含的注意事项。候选通过不意味着没有任何提示。
QString RouteCheckPanel::reviewSummary(const RiskReport& report) const
{
    if (report.items.empty()) return tr("未发现匹配项");
    const auto first=std::find_if(report.items.begin(),report.items.end(),[](const RiskItem& item) {
        return item.level!=RiskLevel::Clear;
    });
    if (first==report.items.end()) return tr("%1 项满足条件").arg(report.items.size());
    return tr("共 %1 项\n%2 · 第 %3 段 · %4").arg(report.items.size())
        .arg(levelName(first->level)).arg(first->leg+1).arg(kindName(*first));
}

// 失败记录来自指定点之间的规划，里程与原稿可能不同。仅在有实际航点或记录时提供定位。
void RouteCheckPanel::showFailure(const RoutePlan& plan)
{
    auto title=QString::fromStdString(plan.message);
    QStringList lines;
    const auto* hit=plan.conflict?&*plan.conflict:nullptr;
    const auto level=hit?hit->level:RiskLevel::Unknown;
    if (plan.blockedWaypoint && *plan.blockedWaypoint<requiredIndices_.size()) {
        const auto n=*plan.blockedWaypoint;
        blockedPoint_=requiredIndices_[n];
        if (n>0 && n+1<required_.size() && *blockedPoint_!=n)
            title+=tr("（图上标记 %1）").arg(*blockedPoint_);
        // 栅格受阻时可能没有直接命中的原始物标。此时只标示受阻航点，不推断记录号。
        auto marker=hit?*hit:RiskItem{};
        marker.position=required_[n];
        overlay_->setConflict(&marker);
        planMove_->show();
        planRemove_->show();
    }
    const bool mapped=hit && (hit->kind!=RiskKind::DataError || !hit->cellId.empty());
    if (!blockedPoint_ && mapped) overlay_->setConflict(hit);
    if (hit) {
        if (!title.contains(kindName(*hit))) lines<<kindName(*hit);
        if (blockedPoint_ && hit->kind==RiskKind::Restriction)
            lines<<tr("航点检查范围触及限制区。请将航点移到区外，或删除该点后重新规划。");
        const auto source=sourceId(*hit);
        if (!source.isEmpty()) lines<<tr("海图记录  %1").arg(source);
        if (!hit->note.empty()) lines<<QString::fromStdString(hit->note);
    }
    const bool located=mapped || blockedPoint_.has_value();
    planLocate_->setVisible(located);
    if (located) lines<<tr("未生成候选，原航线已保留。");
    else lines<<tr("未生成候选，原航线已保留。可用「检查航线」查看原航段的记录。");
    planStatus_->setStyleSheet(QStringLiteral("color:%1;font-size:14px;font-weight:600;").arg(levelColor(level).name()));
    planStatus_->setText(title);
    planDetail_->setText(lines.join(QChar::LineFeed));
    parameters_->setChecked(!located);
}

// 收起面板时会清空失败信息，先记下经过映射的原稿下标，再由编辑器执行显式请求。
void RouteCheckPanel::editBlockedPoint(PointAction action)
{
    if (!planning_ || !blockedPoint_ || !onEditBlocked) return;
    const auto index=*blockedPoint_;
    dismiss();
    onEditBlocked(index,action);
}
