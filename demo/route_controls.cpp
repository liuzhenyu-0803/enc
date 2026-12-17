// 航线底部操作栏。标题、航段摘要、操作按工作阶段切换，编辑时不显示回放控件。
#include "simulation_panel.h"
#include "route_check_panel.h"
#include "simulation_overlay.h"
#include "route_library_panel.h"
#include <QBoxLayout>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <algorithm>

// 统一使用主窗口的触控样式，名称输入和检查状态可在窄窗口缩短。
void SimulationPanel::buildControls()
{
    setObjectName("simulationPanel");
    setProperty("chartPanel",true);
    setStyleSheet(QStringLiteral(
        "QWidget {font-family:'Microsoft YaHei UI';}"
        "QLabel {font-size:14px;}"
        "QLabel#simulationStatus,QLabel#routeTitle {font-size:16px;font-weight:600;color:#91efd5;}"
        "QLabel#simulationNote,QLabel#routeSaveState {font-size:12px;color:#bcd8dc;}"
        "QPushButton {padding:0 10px;min-height:37px;font-size:14px;}"
        "QPushButton#routeLibraryBack {min-height:32px;color:#acecde;border:0;background:#173c49;}"
        "QDoubleSpinBox,QComboBox {font-size:14px;min-height:32px;padding-left:5px;}"
        "QLineEdit {font-size:15px;min-height:32px;background:#183946;color:#f1fcff;"
        "border:1px solid #426873;border-radius:7px;padding:0 9px;selection-background-color:#346776;}"
        "QLineEdit:focus {border-color:#91efd5;}"));
    auto* box=new QVBoxLayout(this);
    box->setContentsMargins(14,11,14,13);
    box->setSpacing(9);
    const auto group=[box] {
        auto* row=new QBoxLayout(QBoxLayout::LeftToRight);
        box->addLayout(row);
        row->setSpacing(9);
        return row;
    };
    const auto label=[this](const char* id,const QString& caption=QString()) {
        auto* field=new QLabel(caption,this);
        field->setTextFormat(Qt::PlainText);
        field->setObjectName(id);
        return field;
    };
    const auto button=[this](QBoxLayout* row,const char* id,const QString& text,bool primary=false) {
        auto* b=new QPushButton(text,this);
        b->setCursor(Qt::PointingHandCursor);
        b->setObjectName(id);
        if (primary) b->setProperty("primary",true);
        row->addWidget(b);
        return b;
    };
    heading_=group();
    auto* identity=new QHBoxLayout;
    heading_->addLayout(identity,1);
    back_=button(identity,"routeLibraryBack",tr("‹  我的航线"));
    name_=new QLineEdit(this);
    name_->setObjectName("routeName");
    name_->setPlaceholderText(tr("输入航线名称"));
    name_->setAccessibleName(tr("航线名称"));
    name_->setMaxLength(64);
    name_->setMinimumWidth(68);
    name_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    identity->addWidget(name_,1);
    title_=label("routeTitle");
    title_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    identity->addWidget(title_,1);
    state_=label("routeSaveState");
    identity->addWidget(state_);
    auto* conditions=new QHBoxLayout;
    heading_->addLayout(conditions);
    note_=label("simulationNote",tr("仅模拟 · 未检查"));
    conditions->addWidget(note_);
    conditions->addStretch();
    speedLabel_=label("routeSpeedLabel",tr("计划航速"));
    conditions->addWidget(speedLabel_);
    speed_=new QDoubleSpinBox(this);
    speed_->setObjectName("simulationSpeed");
    speed_->setAccessibleName(tr("计划航速（节）"));
    speed_->setDecimals(1);
    speed_->setRange(.1,100.);
    speed_->setValue(12.);
    speed_->setSuffix(tr(" 节"));
    speed_->setKeyboardTracking(false);
    conditions->addWidget(speed_);

    info_=group();
    status_=label("simulationStatus");
    metrics_=label("simulationMetrics");
    metrics_->setStyleSheet("color:#cfdee4;");
    info_->addWidget(status_);
    info_->addWidget(metrics_,1);
    hint_=label("routeDragHint");
    hint_->setStyleSheet("color:#afd2d9;font-size:13px;");
    info_->addWidget(hint_);
    actions_=group();
    auto* tools=new QHBoxLayout;
    auto* steps=new QHBoxLayout;
    actions_->addLayout(tools);
    actions_->addLayout(steps);
    points_=button(tools,"routePoints",tr("航点"));
    undo_=button(tools,"simulationUndo",tr("撤销"));
    clear_=button(tools,"simulationClear",tr("清空"));
    via_=button(tools,"simulationVia",tr("加途经点"));
    via_->setCheckable(true);
    fit_=button(tools,"routeFit",tr("查看全程"));
    edit_=button(tools,"routeEdit",tr("编辑航线"));
    copy_=button(tools,"routeSaveAs",tr("另存为"));
    rateLabel_=label("simulationRateLabel",tr("回放倍速"));
    tools->addWidget(rateLabel_);
    rate_=new QComboBox(this);
    rate_->setObjectName("simulationRate");
    rate_->setAccessibleName(tr("回放倍速"));
    for (int rate:{1,10,30,120,600}) rate_->addItem(tr("%1 倍").arg(rate),rate);
    rate_->setCurrentIndex(rate_->findData(multiplier_));
    tools->addWidget(rate_);
    tools->addStretch();
    plan_=button(steps,"simulationAuto",tr("自动规划"));
    check_=button(steps,"simulationCheck",tr("检查航线"));
    finish_=button(steps,"routeFinish",tr("完成规划"),true);
    save_=button(steps,"routeSave",tr("保存航线"),true);
    stop_=button(steps,"simulationStop",tr("结束模拟"));
    play_=button(steps,"simulationPlay",tr("开始模拟"));
}

// 让地图保留尽可能大的工作区，窄窗口的操作行按功能分组换行。
void SimulationPanel::place(int margin)
{
    if (inLibrary_) {
        if (active_) library_->place(margin);
        return;
    }
    const int w=std::min(802,parentWidget()->width()-margin-90);
    // 提示集中在宽窗口的空位，窄窗口优先显示实时航程。
    hint_->setText(drag_ && drag_->moved?tr("松开确认，按 Esc 取消"):tr("拖动航点调整位置，拖动航段加点"));
    hint_->setVisible(w>=735 && canDrag() && route_.size()>=2);
    const auto direction=[w](int threshold) {
        return w<threshold?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight;
    };
    heading_->setDirection(direction(626));
    info_->setDirection(direction(510));
    actions_->setDirection(direction(635));
    // 小窗将六行间距一起缩紧，为图面选点和比例尺留下连续的可见区域。
    const bool compact=w<635 && parentWidget()->height()<430;
    layout()->setContentsMargins(14,compact?6:11,14,compact?7:13);
    for (auto* row:{heading_,info_,actions_}) row->setSpacing(compact?4:9);
    layout()->setSpacing(compact?4:9);
    const int h=layout()->minimumSize().height();
    setGeometry(margin,parentWidget()->height()-margin-h,w,h);
    if (!review_->isHidden()) review_->place(margin);
}

// 播放仅从完成态进入。候选尚未采用时禁用完成，不让候选与原稿混在一起。
void SimulationPanel::updateControls()
{
    const bool edit=mode_==Mode::Edit,ready=mode_==Mode::Ready;
    const bool replay=!edit && !ready;
    const bool candidate=review_->hasCandidate();
    const bool usable=route_.size()>=2 && !via_->isChecked() && !candidate;
    for (auto* b:{points_,clear_,undo_,via_,plan_,finish_}) b->setVisible(edit);
    points_->setText(tr("航点 %1").arg(route_.size()));
    points_->setEnabled(!route_.empty() && !candidate && !via_->isChecked());
    clear_->setEnabled(!route_.empty() && !candidate);
    undo_->setEnabled(!history_.empty() && !candidate);
    via_->setEnabled((route_.size()>=2 || via_->isChecked()) && !candidate);
    via_->setText(via_->isChecked()?tr("取消选点"):tr("加途经点"));
    plan_->setEnabled(usable || candidate);
    finish_->setEnabled(edit && usable && !review_->planning());
    check_->setVisible(!replay);
    check_->setEnabled(route_.size()>=2 && !via_->isChecked() && !candidate);
    back_->setVisible(!replay);
    name_->setVisible(edit);
    title_->setVisible(!edit);
    state_->setVisible(!replay);
    speed_->setVisible(!replay);
    speedLabel_->setVisible(!replay);
    speed_->setReadOnly(!edit);
    speed_->setButtonSymbols(edit?QAbstractSpinBox::UpDownArrows:QAbstractSpinBox::NoButtons);
    edit_->setVisible(ready);
    fit_->setVisible(ready);
    rateLabel_->setVisible(replay);
    rate_->setVisible(replay);
    stop_->setVisible(replay);
    play_->setVisible(!edit);
    play_->setEnabled(!edit && usable);
    play_->setText(!replay?tr("开始模拟"):mode_==Mode::Playing?tr("暂停"):
                   mode_==Mode::Paused?tr("继续"):tr("重新模拟"));
    updateSavedState();
    place(18);
}
