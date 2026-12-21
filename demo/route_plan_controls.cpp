// 自动规划页与手工检查共用参数和目录。只有用户确认时才把候选交给编辑器。
#include "route_check_panel.h"
#include "simulation_overlay.h"
#include <QComboBox>
#include <QDoubleSpinBox>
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
        if (parentWidget()->width()<640 || parentWidget()->height()<530) {
            hide();
            if (onPlanningChanged) onPlanningChanged();
        }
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
        overlay_->selectRisk(selected());
        planStatus_->setText(tr("正在对比原航线，松开返回候选"));
    });
    connect(compare_,&QPushButton::released,this,[this] {
        if (!candidate_) return;
        previewCandidate();
        describeCandidate();
    });
    // 窄窗检查页可能覆盖整张图。临时让出地图，保留候选供用户返回后采用或放弃。
    connect(fit_,&QPushButton::clicked,this,[this] {
        if (x()<=220) {
            hide();
            if (onPlanningChanged) onPlanningChanged();
        }
        overlay_->fitRoute();
    });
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
    planRun_=make("routePlanRun",tr("生成航线"),true);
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

// 打开参数面板不换线。保留图上原稿的风险区间、标记及当前高亮。
void RouteCheckPanel::openPlan(std::optional<RiskOptions> example)
{
    if (required_.size()<2) return;
    if (cancellation_) invalidate(tr("已取消检查。"));
    if (example) restoreOptions(*example);
    planning_=true;
    if (onPlanningChanged) onPlanningChanged();
    parameters_->setChecked(!ready() || options().corridor<=0);
    results_->hide();
    show();
    updateControls();
    place(18);
    scroll_->verticalScrollBar()->setValue(0);
}

// 失败后先检查原稿或返回编辑。只有船况、图源或航点发生变化才恢复本页的生成按钮。
void RouteCheckPanel::updatePlanning()
{
    title_->setText(planning_?tr("自动规划"):tr("航线检查"));
    shortLegRow_->setVisible(planning_);
    run_->setVisible(!planning_);
    status_->setVisible(!planning_ && !status_->text().isEmpty());
    planStatus_->setVisible(planning_);
    planDetail_->setVisible(planning_ && !planDetail_->text().isEmpty());
    planRun_->setVisible(planning_ && !candidate_);
    planCheckOriginal_->setVisible(planning_ && failure_);
    apply_->setVisible(planning_ && candidate_);
    discard_->setVisible(planning_ && candidate_);
    compare_->setVisible(planning_ && candidate_);
    fit_->setVisible(planning_ && candidate_);
    if (!planning_) return;
    const bool valid=ready() && options().corridor>0 && catalog_ && required_.size()>=2;
    planRun_->setEnabled(task_ || valid);
    planRun_->setText(task_?tr("取消规划"):failure_?tr("返回编辑"):tr("生成航线"));
    const bool primary=!failure_;
    if (planRun_->property("primary").toBool()!=primary) {
        planRun_->setProperty("primary",primary);
        planRun_->style()->unpolish(planRun_);
        planRun_->style()->polish(planRun_);
    }
    if (!task_ && !candidate_ && !failure_) {
        // 只在需要补充参数或避开桥梁时提醒，正常状态直接提供生成入口。
        const auto p=options();
        planStatus_->setStyleSheet("color:#ffcc9f;font-size:13px;");
        planStatus_->setText(!catalog_?tr("等待海图加载"):!ready()?tr("请填写吃水、水深预留和单侧距离"):
            p.corridor<=0?tr("单侧距离须大于 0"):
            p.beam<=0 || p.airDraft<=0 || p.overheadMargin<0?tr("桥梁参数不全，将避开桥梁"):QString());
        planStatus_->setVisible(!planStatus_->text().isEmpty());
    }
}

// 令牌作废与恢复原图同一事件内完成。改参数、改图和切换航线都走此处。
void RouteCheckPanel::resetPlan()
{
    const bool restoreReport=candidate_ || failure_;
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
    if (candidate_) {
        candidate_.reset();
        overlay_->setRoute(route_);
        if (onPreview) onPreview();
    }
    // 仅候选或失败结果替换过原标绘。单纯开关面板无需重设报告和选中项。
    if (restoreReport && report_ && overlay_) {
        overlay_->setReport(report_);
        overlay_->selectRisk(selected());
    }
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
        if (onPlanningChanged) onPlanningChanged();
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
    const auto metrics=tr("预计 %1  ·  转向点 %2").arg(time).arg(candidate_->addedPoints);
    const auto& report=candidate_->verification;
    if (candidate_->status==PlanStatus::NeedsReview) {
        planStatus_->setStyleSheet("color:#ffb172;font-size:15px;font-weight:600;");
        planStatus_->setText(tr("水深待核实 %1 项").arg(planDepth_->count()));
        planDetail_->setText(tr("%1\n橙色点线为待核实区间\n%2\n%3")
            .arg(reviewSummary(report),distance,metrics));
    } else {
        planStatus_->setText(distance);
        planDetail_->setText(tr("%1\n%2").arg(metrics,reviewSummary(report)));
    }
}

// 工作线程基于启动时的输入快照。只允许当前页尚未失效的任务发布候选。
void RouteCheckPanel::runPlan()
{
    if (task_) {
        resetPlan();
        updateControls();
        place(18);
        return;
    }
    if (!planning_ || !catalog_ || required_.size()<2 || !ready() || options().corridor<=0 || candidate_) return;
    resetPlan();
    const auto task=task_=std::make_shared<PlanningTask>();
    parameters_->setChecked(false);
    planStatus_->setStyleSheet("color:#95ead4;font-size:15px;font-weight:600;");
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
            // 受阻标记只对应本次生成，不能叠加原稿中其他航段的风险。
            if (report_) overlay_->setReport({});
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
    const ShortLegOptions shortLegs{shortLegMeters_->value()};
    watcher->setFuture(QtConcurrent::run(&worker_,[task,catalog=catalog_,required=required_,p=options(),shortLegs] {
        auto result=std::make_shared<RoutePlan>();
        try {
            *result=planRoute(*catalog,required,p,[task] { return task->cancelled.load(); },
                [task](PlanStage stage,std::size_t index,std::size_t) {
                    task->leg.store(index);
                    task->stage.store(stage);
                },DepthPolicy::AllowUncertain,shortLegs);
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
