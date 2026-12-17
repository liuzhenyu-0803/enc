// Qt 模拟航行的选点、仪表与播放时钟。航程、方向和船位统一由 enc_nav 计算。
#include "simulation_panel.h"
#include "simulation_overlay.h"
#include "route_check_panel.h"

#include <QBoxLayout>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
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

// 复用海图工作区的面板、按钮样式和键盘焦点规则。
SimulationPanel::SimulationPanel(SimulationOverlay* overlay, QWidget* parent)
    : QFrame(parent), overlay_(overlay)
{
    setObjectName("simulationPanel");
    setProperty("chartPanel", true);
    setStyleSheet(QStringLiteral(
        "QWidget {font-family:'Microsoft YaHei UI';}"
        "QLabel {font-size:14px;}"
        "QLabel#simulationStatus {font-size:16px; font-weight:600; color:#91efd5;}"
        "QLabel#simulationNote {font-size:12px; color:#ffcf9d;}"
        "QPushButton {padding:0 9px; min-height:39px; font-size:14px;}"
        "QPushButton#simulationAuto {min-height:30px;font-weight:600;}"
        "QDoubleSpinBox,QComboBox {font-size:14px; min-height:39px; padding-left:6px;}"));
    auto* box = new QVBoxLayout(this);
    box->setContentsMargins(14, 10, 14, 12);
    box->setSpacing(6);
    auto* top = new QHBoxLayout;
    status_ = new QLabel(this);
    status_->setObjectName("simulationStatus");
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* note = new QLabel(tr("仅模拟 · 未检查"), this);
    note->setObjectName("simulationNote");
    top->addWidget(status_, 1);
    top->addWidget(note);
    plan_=new QPushButton(tr("自动规划"),this);
    plan_->setObjectName("simulationAuto");
    plan_->setCursor(Qt::PointingHandCursor);
    plan_->setToolTip(tr("按指定航点搜索并复查候选航线"));
    top->addSpacing(6);
    top->addWidget(plan_);
    box->addLayout(top);
    metrics_ = new QLabel(this);
    metrics_->setObjectName("simulationMetrics");
    metrics_->setWordWrap(true);
    metrics_->setMinimumHeight(22);
    box->addWidget(metrics_);

    controls_ = new QBoxLayout(QBoxLayout::LeftToRight);
    box->addLayout(controls_);
    auto* options = new QHBoxLayout;
    controls_->addLayout(options);
    speed_ = new QDoubleSpinBox(this);
    speed_->setObjectName("simulationSpeed");
    speed_->setAccessibleName(tr("模拟航速（节）"));
    speed_->setDecimals(1);
    speed_->setRange(0.1, 100.);
    speed_->setValue(12.);
    speed_->setSuffix(tr(" 节"));
    speed_->setKeyboardTracking(false);
    options->addWidget(new QLabel(tr("航速"), this));
    options->addWidget(speed_);
    rate_ = new QComboBox(this);
    rate_->setObjectName("simulationRate");
    rate_->setAccessibleName(tr("播放倍速"));
    for (int rate : {1, 10, 30, 120, 600}) rate_->addItem(tr("%1 倍").arg(rate), rate);
    rate_->setCurrentIndex(rate_->findData(multiplier_));
    options->addSpacing(4);
    options->addWidget(new QLabel(tr("播放"), this));
    options->addWidget(rate_);
    options->addStretch();
    check_=new QPushButton(tr("检查航线"),this);
    check_->setObjectName("simulationCheck");
    check_->setCursor(Qt::PointingHandCursor);
    options->addWidget(check_);
    auto* buttons = new QHBoxLayout;
    controls_->addLayout(buttons);
    const auto button = [this, buttons](const char* id, const QString& text) {
        auto* b = new QPushButton(text, this);
        b->setCursor(Qt::PointingHandCursor);
        b->setObjectName(id);
        buttons->addWidget(b);
        return b;
    };
    clear_ = button("simulationClear", tr("清空"));
    undo_ = button("simulationUndo", tr("撤销"));
    via_ = button("simulationVia", tr("加途经点"));
    via_->setCheckable(true);
    stop_ = button("simulationStop", tr("结束模拟"));
    play_ = button("simulationPlay", tr("开始模拟"));
    play_->setProperty("primary", true);
    connect(clear_, &QPushButton::clicked, this, &SimulationPanel::clearRoute);
    connect(undo_, &QPushButton::clicked, this, &SimulationPanel::undoPoint);
    review_=new RouteCheckPanel(overlay_,parent);
    review_->onSummary=[note](const QString& summary,bool warning) {
        note->setText(tr("仅模拟 · %1").arg(summary));
        note->setStyleSheet(warning?"color:#ffbe93;":"color:#bad8de;");
    };
    review_->onInsert=[this](std::size_t leg) {
        if (leg+1>=route_.size()) return;
        insertAt_=leg+1;
        via_->setChecked(true);
        preview();
    };
    connect(check_,&QPushButton::clicked,this,[this] {
        if (!review_->planning() && dismissCheck()) return;
        if (mode_==Mode::Playing) togglePlayback();
        review_->open();
    });
    connect(plan_,&QPushButton::clicked,this,[this] {
        if (review_->planning()) { review_->dismiss(); return; }
        review_->openPlan();
    });
    review_->onPreview=[this] { preview(); };
    review_->onApply=[this](const enc::nav::RoutePlan& candidate) {
        // 重新规划只约束用户指定的点，不能把历史绕行点锁死。
        history_.push_back({0,std::move(route_),std::move(generated_)});
        route_=candidate.points;
        generated_.assign(route_.size(),true);
        for (auto i:candidate.requiredIndices) generated_[i]=false;
        syncRoute();
    };
    connect(via_,&QPushButton::clicked,this,[this] {
        insertAt_.reset();
        dismissCheck();
        preview();
    });
    connect(play_, &QPushButton::clicked, this, &SimulationPanel::togglePlayback);
    connect(stop_, &QPushButton::clicked, this, &SimulationPanel::preview);
    connect(speed_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, &SimulationPanel::preview);
    connect(rate_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        // 换倍率前用旧倍率结算这一段，船位不会瞬间跳跃。
        offsetSeconds_ = seconds();
        clock_.start();
        multiplier_ = rate_->currentData().toInt();
    });
    timer_.setInterval(33);
    connect(&timer_, &QTimer::timeout, this, &SimulationPanel::refresh);
    preview();
    activate(false);
}

// 小窗下为参数与操作留出两行，右侧保留缩放控件和比例尺。
void SimulationPanel::place(int margin)
{
    const int w = std::min(754, parentWidget()->width() - margin - 90);
    controls_->setDirection(w < 719 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    const int h = std::max(layout()->minimumSize().height(), layout()->totalHeightForWidth(w));
    setGeometry(margin, parentWidget()->height() - margin - h, w, h);
    if (!review_->isHidden()) review_->place(margin);
}

// 关闭面板时冻结回放，重新打开后由用户继续。
void SimulationPanel::activate(bool active)
{
    if (!active && mode_ == Mode::Playing) togglePlayback();
    if (!active) dismissCheck();
    overlay_->setVisible(active);
    setVisible(active);
}

// 风险页独立于回放模式，Esc 先返回规划，再退出模拟。
bool SimulationPanel::dismissCheck()
{
    if (review_->isHidden()) return false;
    review_->dismiss();
    return true;
}

// 将目录快照传给检查页，无需从当前显示帧反查数据。
void SimulationPanel::setCatalog(std::shared_ptr<const enc::Catalog> catalog)
{
    review_->setCatalog(std::move(catalog));
}

// 参考场景复用正常编辑入口。保留非空草稿，候选仍须由用户运行和采用。
void SimulationPanel::loadExample(enc::GeoPoint start,enc::GeoPoint end,enc::nav::RiskOptions options)
{
    if (!route_.empty()) return;
    pick(start,{});
    pick(end,{});
    review_->openPlan(options);
    overlay_->fitRoute();
}

// 清空后下一次点击重新选择起点。
void SimulationPanel::clearRoute()
{
    route_.clear();
    generated_.clear();
    history_.clear();
    syncRoute();
}

// 统一刷新编辑器和图面，避免切换候选时保留旧检查结果。
void SimulationPanel::syncRoute()
{
    insertAt_.reset();
    enc::Ring required;
    for (std::size_t i=0;i<route_.size();++i)
        if (!generated_[i]) required.push_back(route_[i]);
    review_->setRoute(route_,required);
    via_->setChecked(false);
    overlay_->setRoute(route_);
    preview();
}

// 撤销按点选顺序回退，已有途经点时保留终点。
void SimulationPanel::undoPoint()
{
    if (history_.empty()) return;
    auto change=std::move(history_.back());
    history_.pop_back();
    if (!change.previous.empty()) {
        route_=std::move(change.previous);
        generated_=std::move(change.generated);
    } else {
        route_.erase(route_.begin()+change.index);
        generated_.erase(generated_.begin()+change.index);
    }
    syncRoute();
}

// 先校验候选航线，拒绝重复点时保留原来的线路和选点状态。
void SimulationPanel::pick(enc::GeoPoint point,QPointF screen)
{
    // 加点手势优先，避免风险图标挡住用户想选的地理位置。
    if (!via_->isChecked() && route_.size()>=2) {
        const int index=overlay_->riskAt(screen);
        if (index>=0) {
            if (mode_==Mode::Playing) togglePlayback();
            review_->open(index);
        }
        return;
    }
    if (mode_ != Mode::Edit || (route_.size() >= 2 && !via_->isChecked())) return;
    if (!std::isfinite(point.lat) || std::abs(point.lat) > 85.05112878 || !std::isfinite(point.lon)) {
        setStatus(tr("请在墨卡托图内选点"));
        return;
    }
    auto next = route_;
    const auto index=insertAt_.value_or(next.size()<2?next.size():next.size()-1);
    next.insert(next.begin()+index,point);
    try {
        if (next.size() >= 2) enc::nav::simulate(next, speed_->value(), 0);
    } catch (const std::invalid_argument& e) {
        setStatus(QString::fromUtf8(e.what()));
        return;
    }
    route_ = std::move(next);
    generated_.insert(generated_.begin()+index,false);
    history_.push_back({index,{},{}});
    syncRoute();
}

// 状态文案同时提示下一次点选的含义。
void SimulationPanel::setStatus(const QString& text)
{
    status_->setText(text);
    status_->setToolTip(text);
}

// 预览使用与回放相同的首帧，初始方向与预计时间不受播放倍速影响。
void SimulationPanel::preview()
{
    timer_.stop();
    mode_ = Mode::Edit;
    offsetSeconds_ = 0;
    review_->setSpeed(speed_->value());
    overlay_->setSample(std::nullopt);
    if (route_.size() < 2) {
        setStatus(route_.empty() ? tr("点选模拟起点") : tr("点选目的地"));
        metrics_->setText(route_.empty() ? tr("依次点选起点、终点，再添加途经点。") : tr("已标记起点，可拖动和缩放海图。"));
    } else {
        const auto info = enc::nav::simulate(route_, speed_->value(), 0);
        setStatus(review_->hasCandidate() ? tr("原航线 · %1 段").arg(route_.size()-1) :
            insertAt_ ? tr("在第 %1 段加点").arg(*insertAt_) :
            via_->isChecked() ? tr("点选下一个途经点") : tr("航线预览 · %1 段").arg(route_.size() - 1));
        metrics_->setText(tr("全程 %1   预计 %2   方位 %3°")
            .arg(distanceText(info.totalMeters), durationText(info.totalMeters, speed_->value()))
            .arg(qRound(info.bearingDegrees) % 360));
    }
    updateControls();
}

// 单调时钟只累计实际播放的区间，暂停期间不推进模拟。
double SimulationPanel::seconds() const
{
    return offsetSeconds_ + (mode_ == Mode::Playing ? clock_.elapsed() * .001 * multiplier_ : 0.);
}

// 暂停保留已走航迹，抵达后可从起点重新播放。
void SimulationPanel::togglePlayback()
{
    if (route_.size() < 2 || via_->isChecked() || review_->hasCandidate()) return;
    if (mode_ == Mode::Playing) {
        offsetSeconds_ = seconds();
        timer_.stop();
        mode_ = Mode::Paused;
    } else {
        dismissCheck();
        if (mode_ != Mode::Paused) offsetSeconds_ = 0;
        clock_.start();
        mode_ = Mode::Playing;
        timer_.start();
    }
    updateControls();
    refresh();
}

// 回放中不改变航线和船速；调整倍速不影响航行参数。
void SimulationPanel::updateControls()
{
    const bool edit = mode_ == Mode::Edit;
    for (auto* b : {clear_, undo_, via_}) b->setVisible(edit);
    clear_->setEnabled(!route_.empty());
    undo_->setEnabled(!route_.empty());
    via_->setEnabled(route_.size() >= 2);
    via_->setText(via_->isChecked() ? tr("取消加点") : tr("加途经点"));
    speed_->setEnabled(edit);
    stop_->setVisible(!edit);
    stop_->setText(mode_ == Mode::Finished ? tr("编辑航线") : tr("结束模拟"));
    plan_->setVisible(edit);
    plan_->setEnabled(route_.size()>=2 && !via_->isChecked());
    play_->setEnabled(route_.size() >= 2 && !via_->isChecked() && !review_->hasCandidate());
    check_->setEnabled(route_.size()>=2 && !via_->isChecked());
    play_->setText(edit ? tr("开始模拟") : mode_ == Mode::Playing ? tr("暂停") :
                   mode_ == Mode::Paused ? tr("继续") : tr("重新模拟"));
    place(18);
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
