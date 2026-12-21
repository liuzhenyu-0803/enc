// 风险列表与标绘层共用报告下标，地图点击、定位和插点均回到原航段。
#include "route_check_panel.h"
#include "simulation_overlay.h"
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QtMath>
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
    case RiskKind::ShallowArea: return item.level==RiskLevel::Unknown?QStringLiteral("水深待核实"):QStringLiteral("水深不足");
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

// 水深区间、测点及缺测的解释来自同一份 SDK 记录。仅对障碍物等另列标深。
bool depthRecord(const RiskItem& item)
{
    return item.kind==RiskKind::ShallowArea || item.kind==RiskKind::Sounding || item.kind==RiskKind::NoDepth;
}

// 区间跨越阈值和资料空白都不能确认通行，但不能将区间下限当成该点的实际水深。
bool needsDepthData(const RiskItem& item)
{
    return item.level==RiskLevel::Unknown && (depthRecord(item) || item.kind==RiskKind::NoCoverage);
}

// 两个入口给出相同依据。建议针对可编辑的航点或整段航线，不引导降低船况要求。
QStringList evidence(const RiskItem& item,bool waypoint)
{
    QStringList lines;
    if (!item.note.empty()) lines<<QString::fromStdString(item.note);
    if (item.kind==RiskKind::NoCoverage)
        lines<<QStringLiteral("请加载覆盖此处的海图，或调整航线避开这段水域。");
    else if (needsDepthData(item))
        lines<<(waypoint?QStringLiteral("请加载更详细的海图，或将航点移到水深可确认的区域。"):
                         QStringLiteral("请加载更详细的海图，或调整航线避开这段水域。"));
    else if (waypoint && depthRecord(item))
        lines<<QStringLiteral("请重选航点，避开水深不足的区域。");
    return lines;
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
    if (!planning_) overlay_->setReport(report_);
    const auto cells=tr("读取 %1 幅图").arg(report_->cellsRead);
    if (report_->items.empty()) {
        status(tr("在所选范围内未发现匹配项 · %1").arg(cells),tr("未发现匹配项"));
        return;
    }
    std::array<int,priority.size()> counts{};
    bool incomplete=false;
    for (const auto& item:report_->items) {
        ++counts[int(item.level)];
        if (item.kind==RiskKind::DataError || needsDepthData(item))
            incomplete=true;
    }
    const QSignalBlocker blocker(filter_);
    filter_->clear();
    filter_->addItem(tr("全部 %1 项").arg(report_->items.size()),-1);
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
    if (verified && !incomplete) summary=tr("已复查 · %1").arg(breakdown.first());
    if (verified && incomplete) summary=tr("水深待核实 %1 项").arg(counts[int(RiskLevel::Unknown)]);
    // 默认筛选项兼作统计行，选中等级后不再重复显示整份报告的统计。
    const auto totals=breakdown.join(tr("   "));
    filter_->setItemText(0,tr("全部 %1  ·  %2").arg(report_->items.size()).arg(totals));
    filter_->setToolTip(tr("%1   ·   %2").arg(totals,cells));
    status({},summary,counts[int(RiskLevel::Clear)]!=int(report_->items.size()));
    parameters_->setChecked(false);
    results_->setVisible(!planning_);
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
            // 列表只负责辨认问题和航段，里程范围与标深在选中后的详情中分开标注。
            if (located) text+=tr("   第 %1 段").arg(r.leg+1);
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

// 原稿与规划的航段编号可能不同。按海图来源查找，同一测深组还须核对测点实位。
void RouteCheckPanel::selectSource(const RiskItem& source)
{
    if (source.cellId.empty() || !source.recordId) return;
    const auto scale=std::cos(qDegreesToRadians(source.position.lat));
    int best=-1;
    double nearest=0;
    for (int row=0;row<list_->count();++row) {
        const auto& item=report_->items[list_->item(row)->data(Qt::UserRole+1).toInt()];
        if (item.cellId!=source.cellId || item.recordId!=source.recordId || item.kind!=source.kind ||
            item.blocksPlanning!=source.blocksPlanning) continue;
        if (source.featurePosition && (!item.featurePosition || item.featurePosition->lon!=source.featurePosition->lon ||
                                      item.featurePosition->lat!=source.featurePosition->lat)) continue;
        // 航线可多次穿过同一水深面，用离受阻位置最近的记录，找不到时保留默认选中项。
        const auto distance=std::hypot(std::remainder(item.position.lon-source.position.lon,360.)*scale,
                                       item.position.lat-source.position.lat);
        if (best<0 || distance<nearest) {
            nearest=distance;
            best=row;
        }
    }
    if (best>=0) list_->setCurrentRow(best);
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
    if (r.depth && !depthRecord(r)) range+=tr("   标深 %1 m").arg(*r.depth);
    const auto source=sourceId(r);
    QStringList lines{range};
    if (!r.title.empty()) lines<<kindName(r);
    if (!source.isEmpty()) lines<<source;
    if (r.level==RiskLevel::Caution)
        lines<<(r.blocksPlanning?tr("自动规划将避让此处。"):tr("此项不阻断航行规划。"));
    lines<<evidence(r,false);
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

// 区间按候选航程排列，存下完整报告的下标，避免同一海图记录的多个交段选错位置。
void RouteCheckPanel::buildDepthChoices()
{
    const QSignalBlocker block(planDepth_);
    const auto& items=candidate_->verification.items;
    for (int i=0;i<int(items.size());++i) {
        const auto& item=items[i];
        if (item.level!=RiskLevel::Unknown || item.kind!=RiskKind::ShallowArea) continue;
        auto text=tr("第 %1 段 · 距起点 %2").arg(item.leg+1).arg(mileage(item.fromMeters));
        planDepth_->addItem(text,i);
    }
    planDepth_->setVisible(planDepth_->count()>0);
    planLocate_->setVisible(planDepth_->count()>0);
}

// 待核实时显示当前区间的证据。常规候选仍报告首项注意事项。
QString RouteCheckPanel::reviewSummary(const RiskReport& report) const
{
    if (planDepth_->currentIndex()>=0) {
        const auto& item=report.items[planDepth_->currentData().toInt()];
        auto range=tr("距起点 %1").arg(mileage(item.fromMeters));
        if (item.toMeters-item.fromMeters>=1.) range+=tr(" – %1").arg(mileage(item.toMeters));
        return tr("%1   ·   %2\n%3").arg(range,sourceId(item),QString::fromStdString(item.note));
    }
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
        lines<<evidence(*hit,blockedPoint_.has_value());
    } else if (blockedPoint_ && plan.status==PlanStatus::NoData) {
        lines<<tr("请加载覆盖航点及两侧检查带的详细海图，或重选位置。");
    }
    const bool located=mapped || blockedPoint_.has_value();
    planLocate_->setVisible(located);
    // 起点缺深与后面明确的穿陆等危险要同时呈现，避免只看第一条就误判全程。
    if (plan.directCheck && level!=RiskLevel::Danger) {
        const auto& items=plan.directCheck->items;
        const auto danger=[](const RiskItem& item){return item.level==RiskLevel::Danger;};
        const auto first=std::find_if(items.begin(),items.end(),danger);
        if (first!=items.end()) {
            const auto route=required_.size()==route_.size()?tr("原航线"):tr("指定点直连");
            lines<<tr("%1还有 %2 项危险，首处为%3，距起点 %4。")
                       .arg(route).arg(std::count_if(first,items.end(),danger))
                       .arg(kindName(*first),mileage(first->fromMeters));
        }
    }
    planStatus_->setStyleSheet(QStringLiteral("color:%1;font-size:14px;font-weight:600;").arg(levelColor(level).name()));
    planStatus_->setText(title);
    planDetail_->setText(lines.join(QChar::LineFeed));
    parameters_->setChecked(!ready() || options().corridor<=0);
}

// 收起面板时会清空失败信息，先记下经过映射的原稿下标，再由编辑器执行显式请求。
void RouteCheckPanel::editBlockedPoint(PointAction action)
{
    if (!planning_ || !blockedPoint_ || !onEditBlocked) return;
    const auto index=*blockedPoint_;
    dismiss();
    onEditBlocked(index,action);
}
