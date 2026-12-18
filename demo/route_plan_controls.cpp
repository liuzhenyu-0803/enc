// 自动规划页与手工检查共用参数和目录。只有用户确认时才把候选交给编辑器。
#include "route_check_panel.h"
#include "simulation_overlay.h"
#include <QComboBox>
#include <QFutureWatcher>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <cmath>

using namespace enc::nav;

// 令牌也保存进度，后台线程绝不持有 QWidget 或宿主指针。
struct RouteCheckPanel::PlanningTask {
    std::atomic_bool cancelled{false};
    std::atomic<PlanStage> stage{PlanStage::Checking};
    std::atomic<std::size_t> leg{0};
};

namespace {
// 港内短航段直接比较米数，长距离按海里显示。
QString lengthText(double meters)
{
    return meters<1852 ? QStringLiteral("%1 米").arg(qRound(meters)):
                         QStringLiteral("%1 海里").arg(meters/1852.,0,'f',2);
}
}

// 候选操作固定在滚动区外，缩小窗口后也能取消和放弃。
void RouteCheckPanel::buildPlanning(QVBoxLayout* body,QVBoxLayout* frame)
{
    planStatus_=new QLabel;
    planStatus_->setObjectName("routePlanStatus");
    planDetail_=new QLabel;
    planDetail_->setObjectName("routePlanDetail");
    planDetail_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    for (auto* label:{planStatus_,planDetail_}) {
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
    }
    body->addWidget(planStatus_);
    // 错误操作紧随标题。海图说明可能很长，不要把三项操作挤到说明之后。
    auto* blockedRow=new QHBoxLayout;
    body->addLayout(blockedRow);
    planDepth_=new QComboBox;
    planDepth_->setObjectName("routePlanDepth");
    planDepth_->setAccessibleName(tr("选择水深待核实区间"));
    planDepth_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    blockedRow->addWidget(planDepth_,1);
    planDepth_->hide();
    connect(planDepth_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int row) {
        if (!candidate_ || row<0) return;
        overlay_->selectRisk(planDepth_->currentData().toInt());
        describeCandidate();
        place(18);
    });
    planLocate_=new QPushButton(tr("地图定位"));
    planMove_=new QPushButton(tr("重选位置"));
    planRemove_=new QPushButton(tr("删除航点"));
    planLocate_->setObjectName("routePlanLocate");
    planMove_->setObjectName("routePlanMove");
    planRemove_->setObjectName("routePlanRemove");
    planRemove_->setStyleSheet("color:#ffaca2;");
    for (auto* b:{planLocate_,planMove_,planRemove_}) {
        b->setCursor(Qt::PointingHandCursor);
        blockedRow->addWidget(b);
        b->hide();
    }
    connect(planLocate_,&QPushButton::clicked,this,[this] {
        if (parentWidget()->width()<640 || parentWidget()->height()<530) hide();
        if (candidate_ && planDepth_->currentIndex()>=0) overlay_->focusRisk(planDepth_->currentData().toInt());
        else overlay_->focusConflict();
    });
    connect(planMove_,&QPushButton::clicked,this,[this]{editBlockedPoint(PointAction::Move);});
    connect(planRemove_,&QPushButton::clicked,this,[this]{editBlockedPoint(PointAction::Remove);});
    body->addWidget(planDetail_);
    planDetail_->setStyleSheet("color:#c5dfe5;font-size:13px;");
    auto* compareRow=new QHBoxLayout;
    body->addLayout(compareRow);
    compare_=new QPushButton(tr("按住看原航线"));
    compare_->setObjectName("routePlanCompare");
    fit_=new QPushButton(tr("查看全程"));
    fit_->setObjectName("routePlanFit");
    compareRow->addWidget(compare_,3);
    compareRow->addWidget(fit_,2);
    // 比较只替换标绘。松开时仍须核对候选是否有效，避免把过期方案画回地图。
    connect(compare_,&QPushButton::pressed,this,[this] {
        if (!candidate_) return;
        overlay_->setRoute(route_);
        overlay_->setReport(report_);
        planStatus_->setText(tr("正在对比原航线，松开返回候选"));
    });
    connect(compare_,&QPushButton::released,this,[this] {
        if (!candidate_) return;
        previewCandidate();
        describeCandidate();
    });
    connect(fit_,&QPushButton::clicked,overlay_.data(),&SimulationOverlay::fitRoute);
    auto* actions=new QHBoxLayout;
    frame->addLayout(actions);
    const auto make=[actions](const char* id,const QString& text,bool primary) {
        auto* button=new QPushButton(text);
        button->setCursor(Qt::PointingHandCursor);
        button->setProperty("primary",primary);
        button->setObjectName(id);
        actions->addWidget(button,primary?2:1);
        return button;
    };
    planRun_=make("routePlanRun",tr("生成候选航线"),true);
    planCheckOriginal_=make("routePlanCheckOriginal",tr("检查原航线"),true);
    discard_=make("routePlanDiscard",tr("放弃"),false);
    apply_=make("routePlanApply",tr("采用航线"),true);
    connect(planRun_,&QPushButton::clicked,this,[this] {
        if (failure_) dismiss();
        else runPlan();
    });
    // 失败依据可能来自指定点直连或搜索后的复查。原稿含旧自动点，只复用同一原稿的有效报告。
    connect(planCheckOriginal_,&QPushButton::clicked,this,[this] {
        if (!failure_) return;
        const auto failed=failure_;
        open();
        scroll_->verticalScrollBar()->setValue(0);
        if (report_) {
            filter_->setCurrentIndex(0);
            if (failed->conflict) selectSource(*failed->conflict);
        } else run(failed->conflict);
    });
    connect(discard_,&QPushButton::clicked,this,&RouteCheckPanel::dismiss);
    connect(apply_,&QPushButton::clicked,this,&RouteCheckPanel::applyPlan);
    progress_=new QTimer(this);
    progress_->setInterval(160);
    connect(progress_,&QTimer::timeout,this,&RouteCheckPanel::showProgress);
}

// 保留手工报告，进入自动规划时只切换展示区域。
void RouteCheckPanel::openPlan(std::optional<RiskOptions> example)
{
    if (required_.size()<2) return;
    if (cancellation_) invalidate(tr("已取消检查。"));
    if (example) restoreOptions(*example);
    planning_=true;
    if (report_) overlay_->setReport({});
    if (onPlanningChanged) onPlanningChanged();
    parameters_->setChecked(true);
    results_->hide();
    updateControls();
    place(18);
    show();
    if (example) planStatus_->setText(tr("Ferry Point  ·  历史样例参数"));
    scroll_->verticalScrollBar()->setValue(0);
}

// 失败后先检查原稿或返回编辑。只有船况、图源或航点发生变化才恢复本页的生成按钮。
void RouteCheckPanel::updatePlanning()
{
    title_->setText(planning_?tr("自动规划"):tr("航线检查"));
    run_->setVisible(!planning_);
    status_->setVisible(!planning_);
    planStatus_->setVisible(planning_);
    planDetail_->setVisible(planning_);
    planRun_->setVisible(planning_ && !candidate_);
    planCheckOriginal_->setVisible(planning_ && failure_);
    apply_->setVisible(planning_ && candidate_);
    discard_->setVisible(planning_ && candidate_);
    compare_->setVisible(planning_ && candidate_);
    fit_->setVisible(planning_ && candidate_);
    if (!planning_) return;
    const bool valid=ready() && options().corridor>0 && catalog_ && required_.size()>=2;
    planRun_->setEnabled(task_ || valid);
    planRun_->setText(task_?tr("取消规划"):failure_?tr("返回编辑"):tr("生成候选航线"));
    const bool primary=!failure_;
    if (planRun_->property("primary").toBool()!=primary) {
        planRun_->setProperty("primary",primary);
        planRun_->style()->unpolish(planRun_);
        planRun_->style()->polish(planRun_);
    }
    if (!task_ && !candidate_ && planStatus_->text().isEmpty()) {
        planStatus_->setStyleSheet("color:#95ead4;font-size:15px;font-weight:600;");
        planStatus_->setText(!catalog_?tr("等待海图加载"):!ready()?tr("请填写首行三项参数"):
            options().corridor<=0?tr("自动规划需要大于 0 米的单侧距离"):
            required_.size()<=2?tr("保留起点和终点"):
            tr("保留起终点和 %1 个指定途经点").arg(required_.size()-2));
        planDetail_->setText(tr("优先走水深满足要求的水域。无法避开的待核实区间会标为橙色点线，仍会避开陆地、明确浅水和障碍。"));
    }
}

// 令牌作废与恢复原图同一事件内完成。改参数、改图和切换航线都走此处。
void RouteCheckPanel::resetPlan()
{
    progress_->stop();
    if (task_) task_->cancelled.store(true);
    task_.reset();
    failure_.reset();
    blockedPoint_.reset();
    if (overlay_) overlay_->setConflict(nullptr);
    for (auto* b:{planLocate_,planMove_,planRemove_}) b->hide();
    planDepth_->hide();
    planDepth_->clear();
    planStatus_->clear();
    planDetail_->clear();
    if (!candidate_) return;
    candidate_.reset();
    overlay_->setRoute(route_);
    overlay_->setReport({});
    if (onPreview) onPreview();
}

// 分阶段反馈真实进度，不用假百分比代替图幅解码时间。
void RouteCheckPanel::showProgress()
{
    if (!task_) return;
    const auto leg=tr("第 %1 / %2 段").arg(task_->leg.load()).arg(required_.size()-1);
    switch (task_->stage.load()) {
    case PlanStage::Checking: planStatus_->setText(tr("正在检查指定航段…")); break;
    case PlanStage::Building: planStatus_->setText(tr("正在分析海图水域 · %1").arg(leg)); break;
    case PlanStage::Searching: planStatus_->setText(tr("正在搜索绕行路线 · %1").arg(leg)); break;
    case PlanStage::Verifying: planStatus_->setText(tr("正在用原始海图复查全程…")); break;
    }
}

// 航速只影响预计时间，改变倍速不改变航程。
void RouteCheckPanel::setSpeed(double knots)
{
    knots_=knots;
    if (candidate_) describeCandidate();
}

// 预览和结束对比时同时换入候选的复查标记。采用前不替换原航线的报告。
void RouteCheckPanel::previewCandidate()
{
    overlay_->setRoute(candidate_->points);
    overlay_->setReport(std::shared_ptr<const RiskReport>(candidate_,&candidate_->verification));
    if (planDepth_->currentIndex()>=0) overlay_->selectRisk(planDepth_->currentData().toInt());
}

// 预览时点选橙色区间只更换候选的水深说明，不切到原航线的检查记录。
void RouteCheckPanel::selectCandidateDepth(int index)
{
    if (!candidate_ || index<0 || compare_->isDown()) return;
    const int row=planDepth_->findData(index);
    if (row<0) return;
    planDepth_->setCurrentIndex(row);
    if (isHidden()) {
        place(18);
        show();
    }
    scroll_->ensureWidgetVisible(planDepth_);
}

// 原航程和候选各自取整到米后再做差，保证短航线显示的三个数一致。
void RouteCheckPanel::describeCandidate()
{
    const auto original=simulate(route_,1.,0).totalMeters;
    const auto change=qRound(candidate_->lengthMeters)-qRound(original);
    const auto delta=change==0?tr("航程不变"):
        (change>0?tr("增加 %1"):tr("减少 %1")).arg(lengthText(std::abs(change)));
    const auto seconds=static_cast<qint64>(std::ceil(candidate_->lengthMeters*3600/(1852.*knots_)));
    const auto time=tr("%1:%2:%3").arg(seconds/3600,2,10,QLatin1Char('0'))
        .arg(seconds/60%60,2,10,QLatin1Char('0')).arg(seconds%60,2,10,QLatin1Char('0'));
    const auto distance=tr("候选 %1  ·  %2").arg(lengthText(candidate_->lengthMeters),delta);
    const auto metrics=tr("原航线 %1   ·   候选预计用时 %2\n"
                          "自动转向点 %3 个   ·   指定途经点 %4 个")
        .arg(lengthText(original),time).arg(candidate_->addedPoints).arg(required_.size()-2);
    const auto& report=candidate_->verification;
    if (candidate_->status==PlanStatus::NeedsReview) {
        planStatus_->setStyleSheet("color:#ffb172;font-size:15px;font-weight:600;");
        planStatus_->setText(tr("水深待核实 %1 项 · 仅供模拟").arg(planDepth_->count()));
        planDetail_->setText(tr("%1\n橙色点线标出待核实区间。\n\n%2\n%3\n复查 %4 幅图，共 %5 项记录。")
            .arg(reviewSummary(report),distance,metrics).arg(report.cellsRead).arg(report.items.size()));
    } else {
        planStatus_->setText(distance);
        planDetail_->setText(tr("%1\n避开 %2 项，复查 %3 幅图，%4。\n蓝线为候选，采用前保留原航线。")
            .arg(metrics).arg(candidate_->avoidedItems).arg(report.cellsRead).arg(reviewSummary(report)));
    }
}

// 工作线程基于启动时的输入快照。只允许当前页尚未失效的任务发布候选。
void RouteCheckPanel::runPlan()
{
    if (task_) {
        resetPlan();
        planStatus_->setText(tr("已取消规划"));
        planDetail_->setText(tr("原航线已保留，可调整参数后重试。"));
        parameters_->setChecked(true);
        updateControls();
        place(18);
        return;
    }
    if (!planning_ || !catalog_ || required_.size()<2 || !ready() || options().corridor<=0 || candidate_) return;
    resetPlan();
    const auto task=task_=std::make_shared<PlanningTask>();
    parameters_->setChecked(false);
    planStatus_->setStyleSheet("color:#95ead4;font-size:15px;font-weight:600;");
    planDetail_->setText(tr("可取消规划，原航线不受影响。"));
    showProgress();
    progress_->start();
    updateControls();
    place(18);
    using Result=std::shared_ptr<RoutePlan>;
    auto* watcher=new QFutureWatcher<Result>(this);
    connect(watcher,&QFutureWatcher<Result>::finished,this,[this,watcher,task] {
        watcher->deleteLater();
        if (task_!=task) return;
        progress_->stop();
        task_.reset();
        const auto plan=watcher->result();
        if (plan->hasCandidate()) {
            candidate_=plan;
            apply_->setText(plan->status==PlanStatus::NeedsReview?tr("采用待核实航线"):tr("采用航线"));
            if (plan->status==PlanStatus::NeedsReview) buildDepthChoices();
            describeCandidate();
            previewCandidate();
            if (onPreview) onPreview();
        } else {
            failure_=plan;
            // required_ 只从原稿中去掉旧自动点。两者等长时才能共享已完成的全线检查。
            if (plan->directCheck && required_.size()==route_.size()) {
                publish(plan->directCheck);
                if (plan->conflict) selectSource(*plan->conflict);
            }
            showFailure(*plan);
        }
        updateControls();
        place(18);
        scroll_->verticalScrollBar()->setValue(0);
    });
    watcher->setFuture(QtConcurrent::run(&worker_,[task,catalog=catalog_,required=required_,p=options()] {
        auto result=std::make_shared<RoutePlan>();
        try {
            *result=planRoute(*catalog,required,p,[task] { return task->cancelled.load(); },
                [task](PlanStage stage,std::size_t index,std::size_t) {
                    task->leg.store(index);
                    task->stage.store(stage);
                },DepthPolicy::AllowUncertain);
        } catch (...) {
            result->message="规划未完成，请检查海图资料。";
        }
        return result;
    }));
}

// 单次采用作为一个撤销动作，报告指向刚刚独立复查过的同一条航线。
void RouteCheckPanel::applyPlan()
{
    if (!planning_ || !candidate_ || !onApply) return;
    const auto selectedPlan=std::move(candidate_);
    dismiss();
    onApply(*selectedPlan);
    publish(std::shared_ptr<const RiskReport>(selectedPlan,&selectedPlan->verification),true);
}
