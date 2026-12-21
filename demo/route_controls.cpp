// 航线底部操作栏。编辑和查看共用检查与模拟入口，回放时只保留播放控件。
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
        "QLabel#routeSaveState {font-size:12px;color:#bcd8dc;}"
        "QPushButton {padding:0 8px;min-height:38px;font-size:14px;}"
        "QPushButton#routeLibraryBack {min-height:32px;color:#acecde;border:0;background:#173c49;}"
        "QPushButton#simulationCheck {min-height:32px;font-size:13px;padding:0 8px;background:#183d49;border-color:#386470;}"
        "QPushButton#simulationCheck:hover {background:#255461;border-color:#74b8b9;}"
        "QLabel#replayCheckStatus {font-size:13px;}"
        "QPushButton#routeSaveAs {padding:0 6px;}"
        "QFrame#routeUndoNotice {background:#193d48;border-radius:9px;}"
        "QLabel#routeUndoMessage {font-size:13px;color:#e6f4f6;}"
        "QPushButton#simulationUndo {color:#94f2d8;border-color:#55988e;}"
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
    back_=button(identity,"routeLibraryBack",tr("‹ 航线"));
    back_->setAccessibleName(tr("返回我的航线"));
    back_->setToolTip(tr("我的航线"));
    name_=new QLineEdit(this);
    name_->setObjectName("routeName");
    name_->setPlaceholderText(tr("航线名称"));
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
    speed_=new QDoubleSpinBox(this);
    speed_->setObjectName("simulationSpeed");
    speed_->setAccessibleName(tr("计划航速（节）"));
    speed_->setToolTip(tr("计划航速"));
    speed_->setDecimals(1);
    speed_->setRange(.1,100.);
    speed_->setValue(12.);
    speed_->setSuffix(tr(" 节"));
    // 从只读页切回编辑时，Qt 会沿用无微调箭头的宽度，给数字、单位及箭头一起留位。
    speed_->setMinimumWidth(86);
    speed_->setKeyboardTracking(false);
    identity->addWidget(speed_);

    info_=new QHBoxLayout;
    heading_->addLayout(info_);
    status_=label("simulationStatus");
    metrics_=label("simulationMetrics");
    info_->addWidget(status_);
    info_->addWidget(metrics_,1);
    check_=button(info_,"simulationCheck",tr("航线检查"));
    check_->setAccessibleName(check_->text());
    replayCheck_=label("replayCheckStatus");
    info_->addWidget(replayCheck_);
    actions_=group();
    auto* tools=new QHBoxLayout;
    auto* steps=new QHBoxLayout;
    actions_->addLayout(tools);
    actions_->addLayout(steps);
    points_=button(tools,"routePoints",tr("航点"));
    via_=button(tools,"simulationVia",tr("＋途经点"));
    via_->setToolTip(tr("在终点前添加途经点，也可直接拖动航段加点"));
    via_->setCheckable(true);
    // 利用编辑栏的空位短暂提示，不覆盖图面，也不移动两组常用操作。
    undoNotice_=new QFrame(this);
    undoNotice_->setObjectName("routeUndoNotice");
    auto* notice=new QHBoxLayout(undoNotice_);
    notice->setContentsMargins(9,0,0,0);
    notice->setSpacing(7);
    undoMessage_=label("routeUndoMessage");
    notice->addWidget(undoMessage_);
    auto* undo=button(notice,"simulationUndo",tr("撤销"));
    tools->addWidget(undoNotice_);
    undoNotice_->hide();
    undoTimer_.setSingleShot(true);
    connect(&undoTimer_,&QTimer::timeout,this,[this] {
        if (undoNotice_->isHidden()) return;
        undoNotice_->hide();
        place(18);
    });
    connect(undo,&QPushButton::clicked,this,&SimulationPanel::undoPoint);
    fit_=button(tools,"routeFit",tr("全程"));
    fit_->setAccessibleName(tr("查看全程"));
    edit_=button(tools,"routeEdit",tr("编辑"));
    edit_->setAccessibleName(tr("编辑航线"));
    rate_=new QComboBox(this);
    rate_->setObjectName("simulationRate");
    rate_->setAccessibleName(tr("回放倍速"));
    for (int rate:{1,10,30,120,600}) rate_->addItem(tr("%1 倍").arg(rate),rate);
    rate_->setCurrentIndex(rate_->findData(multiplier_));
    tools->addWidget(rate_);
    tools->addStretch();
    copy_=button(steps,"routeSaveAs",tr("另存为"));
    plan_=button(steps,"simulationAuto",tr("自动规划"));
    stop_=button(steps,"simulationStop",tr("结束"));
    stop_->setAccessibleName(tr("结束模拟"));
    play_=button(steps,"simulationPlay",tr("模拟"));
    save_=button(steps,"routeSave",tr("保存"),true);
}

// 让地图保留尽可能大的工作区，窄窗口的操作行按功能分组换行。
void SimulationPanel::place(int margin)
{
    if (inLibrary_) {
        if (active_) library_->place(margin);
        return;
    }
    const int w=std::min(710,parentWidget()->width()-margin-90);
    const bool compact=w<640;
    const QString metricsStyle=compact?QStringLiteral("color:#cfdee4;font-size:13px;"):QStringLiteral("color:#cfdee4;");
    if (metrics_->styleSheet()!=metricsStyle) metrics_->setStyleSheet(metricsStyle);
    const int inset=compact?8:12, gap=compact?5:9;
    layout()->setContentsMargins(inset,8,inset,8);
    layout()->setSpacing(gap);
    for (auto* row:{heading_,info_,actions_}) row->setSpacing(gap);
    // 根据两组实际内容决定是否换行。长风险摘要、另存为和短暂撤销都要有完整触控区。
    const auto fitRow=[w,inset](QBoxLayout* row) {
        row->setDirection(QBoxLayout::LeftToRight);
        if (row->minimumSize().width()>w-2*inset) row->setDirection(QBoxLayout::TopToBottom);
    };
    fitRow(info_);
    fitRow(heading_);
    fitRow(actions_);
    const int h=layout()->minimumSize().height();
    setGeometry(margin,parentWidget()->height()-margin-h,w,h);
    if (!review_->isHidden()) review_->place(margin);
}

// 检查入口名称固定，回放时同一位置改用只读状态。
void SimulationPanel::updateControls()
{
    const bool edit=mode_==Mode::Edit,view=mode_==Mode::View;
    const bool replay=!edit && !view;
    const bool candidate=review_->hasCandidate();
    const bool hasRoute=route_.size()>=2;
    const bool complete=hasRoute && !via_->isChecked();
    // 候选预览只保留面板中的采用与放弃，选点期间只保留取消入口。
    points_->setVisible(edit && !route_.empty() && !candidate && !via_->isChecked());
    via_->setVisible(edit && !candidate && (hasRoute || via_->isChecked()));
    plan_->setVisible(edit && complete && (!candidate || review_->isHidden()));
    points_->setText(tr("航点 %1").arg(route_.size()));
    points_->setEnabled(!route_.empty() && !candidate && !via_->isChecked());
    via_->setEnabled((route_.size()>=2 || via_->isChecked()) && !candidate);
    via_->setText(via_->isChecked()?tr("取消选点"):tr("＋途经点"));
    via_->setAccessibleName(via_->isChecked()?tr("取消选点"):tr("加途经点"));
    plan_->setText(candidate?tr("查看候选"):tr("自动规划"));
    plan_->setEnabled(complete && (!candidate || review_->isHidden()));
    check_->setVisible(!replay && complete && !candidate);
    check_->setEnabled(!replay && complete && !candidate);
    const auto summary=review_->summary();
    check_->setToolTip(summary);
    check_->setAccessibleDescription(summary);
    replayCheck_->setVisible(replay);
    if (replay) replayCheck_->setText(tr("仅模拟 · %1").arg(summary));
    back_->setVisible(!replay);
    name_->setVisible(edit);
    title_->setVisible(!edit);
    speed_->setVisible(!replay);
    speed_->setReadOnly(!edit);
    speed_->setButtonSymbols(edit?QAbstractSpinBox::UpDownArrows:QAbstractSpinBox::NoButtons);
    edit_->setVisible(view);
    fit_->setVisible(view);
    rate_->setVisible(replay);
    stop_->setVisible(replay);
    play_->setVisible(canUseRoute());
    play_->setEnabled(canUseRoute());
    play_->setText(!replay?tr("模拟"):mode_==Mode::Playing?tr("暂停"):
                   mode_==Mode::Paused?tr("继续"):tr("重播"));
    play_->setAccessibleName(replay?play_->text():tr("开始模拟"));
    updateSavedState();
    place(18);
}
