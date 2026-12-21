// PC 航线编辑、已保存航线查看与模拟播放。
#include "simulation_panel.h"
#include "simulation_overlay.h"
#include "route_check_panel.h"
#include "route_library_panel.h"
#include <enc/qt/map_view.h>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QShortcut>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {
// 很短的港区航段直接标米，避免非零航程显示为零海里。
QString distanceText(double meters)
{
    if (meters > 0 && meters < 185.2)
        return QStringLiteral("%1 米").arg(std::max(1, qRound(meters)));
    return QStringLiteral("%1 海里").arg(meters / 1852., 0, 'f', 2);
}

// 仪表按模拟时间计时，倍速只影响现实中需要等待的时间。
QString durationText(double meters, double knots)
{
    const auto t = static_cast<qint64>(std::ceil(meters * 3600 / (1852. * knots)));
    return QStringLiteral("%1:%2:%3").arg(t / 3600, 2, 10, QLatin1Char('0'))
        .arg(t / 60 % 60, 2, 10, QLatin1Char('0')).arg(t % 60, 2, 10, QLatin1Char('0'));
}
} // namespace

// 外层面板只管理规划状态。库与检查页是同级浮层，共用原生地图视口。
SimulationPanel::SimulationPanel(enc::qt::MapView* map,SimulationOverlay* overlay,QWidget* parent)
    : QFrame(parent),map_(map),overlay_(overlay),review_(new RouteCheckPanel(overlay,parent)),
      library_(new RouteLibraryPanel(store_,parent))
{
    buildControls();
    buildPointMenu();
    bindActions();
    bindLibrary();
    preview();
    activate(false);
    map_->setMouseTracking(true);
    map_->installEventFilter(this);
    connect(map_,&enc::qt::MapView::viewportChanged,this,&SimulationPanel::cancelDrag);
}

// 编辑与查看共用检查入口，航速和回放倍速的修改互不影响。
void SimulationPanel::bindActions()
{
    // 输入框优先处理自己的撤销，地图编辑保留桌面快捷键。
    auto* undo=new QShortcut(QKeySequence::Undo,this);
    connect(undo,&QShortcut::activated,this,&SimulationPanel::undoPoint);
    connect(points_,&QPushButton::clicked,this,&SimulationPanel::editPoints);
    connect(fit_,&QPushButton::clicked,overlay_,&SimulationOverlay::fitRoute);
    connect(edit_,&QPushButton::clicked,this,[this] {
        dismissCheck();
        mode_=Mode::Edit;
        preview();
    });
    review_->onSummary=[this](bool warning) {
        const auto color=warning?QStringLiteral("color:#ffbe93;"):QStringLiteral("color:#acecde;");
        check_->setStyleSheet(color);
        replayCheck_->setStyleSheet(color);
        // 查看时修改船况也会产生草稿，应直接提供保存修改和另存入口。
        if (mode_==Mode::View && dirty()) {
            mode_=Mode::Edit;
            preview();
        } else updateControls();
    };
    review_->onInsert=[this](std::size_t leg) {
        if (leg+1>=route_.size()) return;
        mode_=Mode::Edit;
        insertAt_=leg+1;
        via_->setChecked(true);
        preview();
    };
    // 规划面板先收起再进入编辑。重选可取消，删除与图面操作共用撤销记录。
    review_->onEditBlocked=[this](std::size_t index,RouteCheckPanel::PointAction action) {
        if (!canDrag() || index>=generated_.size() || generated_[index]) return;
        if (action==RouteCheckPanel::PointAction::Move) movePoint(index);
        else removePoint(index);
    };
    connect(check_,&QPushButton::clicked,this,[this] {
        undoNotice_->hide();
        dismissPointMenu();
        if (!review_->planning() && dismissCheck()) return;
        review_->open();
    });
    connect(plan_,&QPushButton::clicked,this,[this] {
        undoNotice_->hide();
        dismissPointMenu();
        // 小窗口定位或查看全程时暂时让出地图，返回时保留原有候选或失败详情。
        if (review_->planning() && review_->isHidden()) {
            review_->place(18);
            review_->show();
            updateControls();
            return;
        }
        if (review_->planning()) { review_->dismiss(); return; }
        review_->openPlan();
    });
    review_->onPlanningChanged=[this] { updateControls(); };
    review_->onPreview=[this] { preview(); };
    review_->onApply=[this](const enc::nav::RoutePlan& candidate) {
        remember();
        route_=candidate.points;
        generated_.assign(route_.size(),true);
        for (auto i:candidate.requiredIndices) generated_[i]=false;
        syncRoute();
    };
    connect(via_,&QPushButton::clicked,this,[this] {
        insertAt_.reset();
        replaceAt_.reset();
        dismissCheck();
        preview();
    });
    connect(play_,&QPushButton::clicked,this,&SimulationPanel::togglePlayback);
    connect(stop_,&QPushButton::clicked,this,[this] {
        mode_=playbackOrigin_;
        preview();
    });
    connect(speed_,qOverload<double>(&QDoubleSpinBox::valueChanged),this,&SimulationPanel::preview);
    connect(rate_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this] {
        // 换倍率前用旧倍率结算这一段，船位不会瞬间跳跃。
        offsetSeconds_=seconds();
        clock_.start();
        multiplier_=rate_->currentData().toInt();
    });
    timer_.setInterval(33);
    connect(&timer_,&QTimer::timeout,this,&SimulationPanel::refresh);
}

// 风险页独立于回放模式，Esc 先返回规划，再退出模拟。
bool SimulationPanel::dismissCheck()
{
    if (review_->isHidden() && !review_->planning()) return false;
    review_->dismiss();
    return true;
}

// 将目录快照传给检查页，无需从当前显示帧反查数据。
void SimulationPanel::setCatalog(std::shared_ptr<const enc::Catalog> catalog)
{
    // 目录监视器每秒也会回传未变化的快照，只有目录失效或重新扫描才中断手势。
    if (!catalog) {
        cancelDrag();
        dismissPointMenu();
    }
    review_->setCatalog(std::move(catalog));
}

// 历史样例直接进入编辑阶段，并展开自动规划参数。
void SimulationPanel::loadExample(enc::GeoPoint start,enc::GeoPoint end,enc::nav::RiskOptions options)
{
    if (!route_.empty() || dirty()) return;
    loadRoute({});
    pick(start,{});
    pick(end,{});
    name_->setText(tr("Ferry Point 绕行"));
    review_->openPlan(options);
    overlay_->fitRoute();
}

// 每个命令保留一份航点快照，限制历史长度，避免长时间编辑无限占用内存。
void SimulationPanel::remember()
{
    if (history_.size()==100) history_.pop_front();
    history_.push_back({route_,generated_});
}

// 对手工点和自动点分别保留来源，任何几何修改都使旧检查报告失效。
void SimulationPanel::syncRoute(bool needsReview)
{
    insertAt_.reset();
    replaceAt_.reset();
    via_->setChecked(false);
    review_->setRoute(route_,generated_,needsReview);
    overlay_->setRoute(route_);
    preview();
}

// 只有成功删点和清空才显示快捷入口，连续操作重新计时。超时不清除历史。
void SimulationPanel::showUndoNotice(const QString& message)
{
    undoMessage_->setText(message);
    undoNotice_->show();
    undoTimer_.start(5000);
    place(18);
}

// 撤销只改变草稿。已保存的文件始终由用户明确保存时更新。
void SimulationPanel::undoPoint()
{
    if (!active_ || inLibrary_ || mode_!=Mode::Edit || drag_ || review_->planning() || history_.empty()) return;
    route_=std::move(history_.back().points);
    generated_=std::move(history_.back().generated);
    history_.pop_back();
    syncRoute();
}

// 重选航点或在检查结果中指定航段加点后，下一次地图点击才修改草稿。
void SimulationPanel::pick(enc::GeoPoint point,QPointF screen)
{
    if (inLibrary_ || !active_) return;
    if (review_->hasCandidate()) {
        review_->selectCandidateDepth(overlay_->riskAt(screen));
        return;
    }
    // 收起菜单的这一次点按不能同时生成目的地。
    if (dismissPointMenu()) return;
    if (!via_->isChecked() && route_.size()>=2) {
        const int index=overlay_->riskAt(screen);
        if (index>=0 && (mode_==Mode::Edit || mode_==Mode::View)) review_->open(index);
        return;
    }
    if (mode_!=Mode::Edit) return;
    if (!std::isfinite(point.lat) || std::abs(point.lat)>85.05112878 || !std::isfinite(point.lon)) {
        setStatus(tr("请在墨卡托图内选点"));
        return;
    }
    auto next=route_;
    const auto index=replaceAt_.value_or(insertAt_.value_or(next.size()<2?next.size():next.size()-1));
    if (replaceAt_) next.at(index)=point;
    else next.insert(next.begin()+index,point);
    try {
        if (next.size()>=2) enc::nav::simulate(next,speed_->value(),0);
    } catch (const std::invalid_argument& e) {
        setStatus(QString::fromUtf8(e.what()));
        return;
    }
    remember();
    route_=std::move(next);
    if (replaceAt_) generated_[index]=false;
    else generated_.insert(generated_.begin()+index,false);
    syncRoute(replaceAt_.has_value());
}

// 状态文案同时提示下一次点选的含义。
void SimulationPanel::setStatus(const QString& text)
{
    status_->setText(text);
    status_->setToolTip(text);
    status_->setVisible(!text.isEmpty());
}

// 常态只显示总里程和用时，航段和首段方位可在航点列表查看。
void SimulationPanel::showMetrics(const enc::nav::Sample& info)
{
    metrics_->setText(tr("%1  ·  预计 %2")
        .arg(distanceText(info.totalMeters),durationText(info.totalMeters,speed_->value())));
}

// 预览使用与回放相同的首帧，初始方向与预计时间不受播放倍速影响。
void SimulationPanel::preview()
{
    undoNotice_->hide();
    dismissPointMenu();
    timer_.stop();

    offsetSeconds_ = 0;
    review_->setSpeed(speed_->value());
    overlay_->setSample(std::nullopt);
    if (route_.size()<2) {
        setStatus(route_.empty()?tr("点选起点"):replaceAt_?tr("重选起点"):tr("点选终点"));
        metrics_->clear();
    } else {
        const auto info = enc::nav::simulate(route_, speed_->value(), 0);
        setStatus(review_->hasCandidate() ? tr("原航线") :
            replaceAt_ ? (*replaceAt_==0 ? tr("重选起点") : *replaceAt_+1==route_.size() ?
                           tr("重选终点") : tr("重选途经点 %1").arg(*replaceAt_)) :
            insertAt_ ? tr("在第 %1 段加点").arg(*insertAt_) :
            via_->isChecked() ? tr("点选途经点") : QString());
        showMetrics(info);
    }
    updateControls();
}

// 单调时钟只累计实际播放的区间，暂停期间不推进模拟。
double SimulationPanel::seconds() const
{
    return offsetSeconds_ + (mode_ == Mode::Playing ? clock_.elapsed() * .001 * multiplier_ : 0.);
}

// 选点或预览候选时，图上看到的还不是最终草稿，暂时禁止直接保存与试播。
bool SimulationPanel::canUseRoute() const
{
    return route_.size()>=2 && !via_->isChecked() && !review_->planning();
}

// 只在首次进入时记住来源。暂停、继续和抵达后重新模拟不改变返回页。
void SimulationPanel::togglePlayback()
{
    if (inLibrary_ || !canUseRoute()) return;
    if (mode_ == Mode::Playing) {
        offsetSeconds_ = seconds();
        timer_.stop();
        mode_ = Mode::Paused;
    } else {
        if (mode_==Mode::Edit || mode_==Mode::View) playbackOrigin_=mode_;
        undoNotice_->hide();
        dismissPointMenu();
        dismissCheck();
        if (mode_ != Mode::Paused) offsetSeconds_ = 0;
        clock_.start();
        mode_ = Mode::Playing;
        timer_.start();
    }
    updateControls();
    refresh();
}

// 直接按当前时间采样，跨过多个航段时也只发布最后一份有效船位。
void SimulationPanel::refresh()
{
    const auto info = enc::nav::simulate(route_, speed_->value(), seconds());
    overlay_->setSample(info);
    if (info.arrived) {
        timer_.stop();
        mode_ = Mode::Finished;
        setStatus(tr("已到达目的地"));
        metrics_->setText(tr("全程 %1    模拟用时 %2")
            .arg(distanceText(info.totalMeters), durationText(info.totalMeters, speed_->value())));
        updateControls();
        return;
    }
    const auto next = info.nextIndex + 1 == route_.size() ? tr("终点") : tr("途经点 %1").arg(info.nextIndex);
    setStatus((mode_ == Mode::Paused ? tr("已暂停 · ") : tr("驶向")) + next);
    metrics_->setText(tr("剩余 %1   还需 %2   方位 %3°")
        .arg(distanceText(info.remainingMeters), durationText(info.remainingMeters, speed_->value()))
        .arg(qRound(info.bearingDegrees) % 360));
}
