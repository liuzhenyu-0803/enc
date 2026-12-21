// 一份在用草稿对应一个已保存版本。版本、来源和检查参数都跟随航线，报告只属于当前会话。
#include "simulation_panel.h"
#include "simulation_overlay.h"
#include "route_library_panel.h"
#include "route_check_panel.h"
#include <enc/qt/map_view.h>
#include <QDoubleSpinBox>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <algorithm>

// 不使用单向修改标志。撤销到保存版本时，界面自动恢复已保存状态。
bool SimulationPanel::dirty() const
{
    const auto p=review_->options();
    if (saved_.id.isEmpty()) return !route_.empty() || !name_->text().trimmed().isEmpty();
    return name_->text().trimmed()!=saved_.name || speed_->value()!=saved_.knots ||
           p.draft!=saved_.options.draft || p.allowance!=saved_.options.allowance ||
           p.corridor!=saved_.options.corridor || p.beam!=saved_.options.beam ||
           p.airDraft!=saved_.options.airDraft || p.overheadMargin!=saved_.options.overheadMargin ||
           generated_!=saved_.generated ||
           !std::equal(route_.begin(),route_.end(),saved_.points.begin(),saved_.points.end(),
                       [](const auto& a,const auto& b){return a.lon==b.lon && a.lat==b.lat;});
}

// 未修改的已有航线可直接退出编辑。仅在可写入草稿时显示保存动作。
void SimulationPanel::updateSavedState()
{
    const bool pending=dirty(),exists=!saved_.id.isEmpty();
    const bool edit=mode_==Mode::Edit,view=mode_==Mode::View;
    const auto label=name_->text().trimmed();
    title_->setText(label.isEmpty()?tr("未命名航线"):label);
    title_->setToolTip(title_->text().toHtmlEscaped());
    state_->setText(!exists?tr("未保存"):pending?tr("已修改"):tr("已保存"));
    state_->setVisible(edit && pending);
    state_->setStyleSheet(pending?"color:#ffcf9d;":"color:#9bdecc;");
    copy_->setVisible(exists && (view || (edit && pending && canUseRoute())));
    copy_->setEnabled(canUseRoute());
    save_->setVisible(edit && canUseRoute());
    save_->setEnabled(edit && canUseRoute());
    save_->setText(!exists?tr("保存"):pending?tr("保存修改"):tr("结束编辑"));
    // 查看时强调开始模拟，编辑时优先展示保存入口。
    const QString highlight=view ?
        QStringLiteral("QPushButton {background:#88e8ca;border-color:#88e8ca;color:#102b35;}"
                       "QPushButton:hover {background:#a3f6df;}"):QString();
    if (play_->styleSheet()!=highlight) play_->setStyleSheet(highlight);
}

// 取消新建和切换时保留当前航线。重命名或删除库中原件时，未保存的修改继续留在草稿中。
void SimulationPanel::bindLibrary()
{
    connect(name_,&QLineEdit::textChanged,this,[this] {
        updateSavedState();
        if (isVisible()) place(18);
    });
    connect(back_,&QPushButton::clicked,this,&SimulationPanel::showLibrary);
    // 对话框取消或写入失败时留在原页面，便于更名、修改或另存。
    const auto commit=[this](bool copy) {
        if (!canUseRoute() || ((copy || dirty()) && !saveRoute(copy))) return;
        dismissCheck();
        mode_=Mode::View;
        preview();
    };
    connect(save_,&QPushButton::clicked,this,[commit]{ commit(false); });
    connect(copy_,&QPushButton::clicked,this,[commit]{ commit(true); });
    library_->onNew=[this] {
        if (!confirmLeave()) return;
        // 新建时预填小型机动艇的模拟值，单位为米。已保存航线和历史样例各自恢复船况。
        SavedRoute draft;
        draft.options={.80,.20,2.,    // 吃水、水深预留、单侧距离
                       2.50,1.60,.50}; // 船宽、水上高度、净空预留
        loadRoute(draft);
    };
    library_->onResume=[this] { showRoute(); };
    library_->onOpen=[this](const SavedRoute& chosen) {
        const auto before=saved_.revision;
        if (!confirmLeave()) return;
        // 确认时可能刚把草稿保存回同一条航线，不能再用点击前的副本覆盖。
        loadRoute(chosen.id==saved_.id && before!=saved_.revision?saved_:chosen);
    };
    library_->onRenamed=[this](const SavedRoute& record,const QString& previous) {
        // 仅沿用基于同一版本的改名，避免给旧草稿授予覆盖另一个窗口更新的权限。
        if (record.id!=saved_.id || previous!=saved_.revision) return;
        const bool hadDraft=dirty();
        if (name_->text().trimmed()==saved_.name) name_->setText(record.name);
        saved_=record;
        updateSavedState();
        if (hadDraft) library_->reload(dirty()?title_->text():QString());
    };
    library_->onRemoved=[this](const QString& id) {
        if (id!=saved_.id) return;
        if (dirty()) {
            saved_={};
            updateSavedState();
        } else resetWorkspace();
    };
}

// 返回库只切换页面，不清空未保存内容，也不让原航线的图标继续接受点击。
void SimulationPanel::showLibrary()
{
    undoNotice_->hide();
    cancelDrag();
    dismissPointMenu();
    dismissCheck();
    inLibrary_=true;
    hide();
    overlay_->hide();
    const auto name=name_->text().trimmed();
    library_->reload(dirty()?(name.isEmpty()?tr("未命名航线"):name):QString());
    library_->setVisible(active_);
    place(18);
}

// 编辑和查看都复用地图，打开库时独立隐藏。
void SimulationPanel::showRoute()
{
    inLibrary_=false;
    library_->hide();
    overlay_->setVisible(active_);
    setVisible(active_);
    updateControls();
}

// 离开顶栏入口只暂停，切回来仍能继续上一次模拟。
void SimulationPanel::activate(bool active)
{
    cancelDrag();
    dismissPointMenu();
    if (!active) map_->setCursor(Qt::OpenHandCursor);
    active_=active;
    if (!active) {
        undoNotice_->hide();
        if (mode_==Mode::Playing) togglePlayback();
        dismissCheck();
        hide();
        library_->hide();
        overlay_->hide();
    } else if (inLibrary_) showLibrary();
    else showRoute();
}

// 不同目录之间不复用草稿、报告和播放时间。库内文件独立于目录。
void SimulationPanel::resetWorkspace()
{
    dismissCheck();
    inLibrary_=true;
    mode_=Mode::Edit;
    saved_={};
    route_.clear();
    generated_.clear();
    history_.clear();
    name_->clear();
    const QSignalBlocker blocked(speed_);
    speed_->setValue(saved_.knots);
    review_->restoreOptions(saved_.options);
    syncRoute();
    if (active_) showLibrary();
}

// 打开已保存版本时只读查看，恢复图面后再按航线范围取景。
void SimulationPanel::loadRoute(const SavedRoute& record)
{
    dismissCheck();
    saved_=record;
    mode_=record.id.isEmpty()?Mode::Edit:Mode::View;
    route_=record.points;
    generated_=record.generated;
    history_.clear();
    const QSignalBlocker blocked(speed_);
    speed_->setValue(record.knots);
    name_->setText(record.name);
    review_->restoreOptions(record.options);
    syncRoute();
    showRoute();
    if (!record.id.isEmpty()) overlay_->fitRoute();
}

// 只写入已经采用的航线；没有名称时主动索取。保存失败或取消对话框不改变原稿与版本。
bool SimulationPanel::saveRoute(bool copy)
{
    if (route_.size()<2) return false;
    auto next=saved_;
    next.name=name_->text().trimmed();
    if (copy || next.name.isEmpty()) {
        QInputDialog input(window());
        input.setWindowTitle(copy?tr("另存航线"):tr("保存航线"));
        input.setLabelText(tr("航线名称"));
        input.setTextValue(copy?next.name.left(60)+tr(" 副本"):
                           tr("航线 %1").arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HHmm")));
        input.setOkButtonText(tr("保存"));
        input.setCancelButtonText(tr("取消"));
        if (input.exec()!=QDialog::Accepted) return false;
        next.name=input.textValue().trimmed();
    }
    if (copy) next.id.clear();
    next.points=route_;
    next.generated=generated_;
    next.knots=speed_->value();
    next.options=review_->options();
    QString reason;
    if (!store_.save(next,reason)) {
        QMessageBox alert(QMessageBox::Warning,tr("无法保存航线"),{},QMessageBox::Ok,window());
        alert.setTextFormat(Qt::PlainText);
        alert.setText(reason);
        alert.exec();
        return false;
    }
    saved_=std::move(next);
    name_->setText(saved_.name);
    updateControls();
    return true;
}

// 新建、打开其他航线、切换目录和退出程序共用一条保护路径。
bool SimulationPanel::confirmLeave()
{
    cancelDrag();
    if (!dirty()) return true;
    const bool canSave=route_.size()>=2;
    const auto buttons=QMessageBox::Cancel|QMessageBox::Discard;
    QMessageBox confirm(QMessageBox::Question,tr("未保存的航线"),
        canSave?tr("当前航线有未保存的改动，是否先保存？"):
                tr("航线缺少起点或终点，尚不能保存。放弃当前编辑吗？"),
        canSave?buttons|QMessageBox::Save:buttons,window());
    confirm.setDefaultButton(QMessageBox::Cancel);
    confirm.button(QMessageBox::Discard)->setText(tr("放弃改动"));
    confirm.button(QMessageBox::Cancel)->setText(tr("取消"));
    if (canSave) confirm.button(QMessageBox::Save)->setText(tr("保存"));
    if (review_->hasCandidate()) confirm.setInformativeText(tr("未采用的候选不会写入航线。"));
    const int answer=confirm.exec();
    return answer==QMessageBox::Discard || (answer==QMessageBox::Save && saveRoute(false));
}
