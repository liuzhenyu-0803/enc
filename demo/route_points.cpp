// 编辑已保存或新建的航线，按当前航序修改起终点和中间点。
#include "simulation_panel.h"
#include <QDialog>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <stdexcept>

// 菜单与列表中的序号、点位来源和坐标始终一致。
QString SimulationPanel::pointName(std::size_t index) const
{
    if (!index) return tr("起点");
    if (index+1==route_.size()) return tr("终点");
    return (generated_[index]?tr("自动转向点 %1"):tr("指定途经点 %1")).arg(index);
}

// 先纬度、后经度，保留小数点后六位，方位字母表示半球。
QString SimulationPanel::coordinates(std::size_t index) const
{
    const auto p=route_[index];
    return tr("%1°%2     %3°%4").arg(std::abs(p.lat),0,'f',6).arg(p.lat<0?"S":"N")
        .arg(std::abs(p.lon),0,'f',6).arg(p.lon<0?"W":"E");
}

// 保留旧位置直到再次点图成功。取消重选不写入历史。
void SimulationPanel::movePoint(std::size_t index)
{
    dismissPointMenu();
    if (!canDrag() || index>=route_.size()) return;
    replaceAt_=index;
    via_->setChecked(true);
    preview();
}

// 删除前先验证重连的航段。首尾递补时把新端点锁为指定点，撤销可恢复原始来源。
void SimulationPanel::removePoint(std::size_t index)
{
    dismissPointMenu();
    if (!canDrag() || index>=route_.size()) return;
    if (index>0 && index+1<route_.size()) {
        try {
            enc::nav::simulate({route_[index-1],route_[index+1]},1.,0);
        } catch (const std::invalid_argument& error) {
            setStatus(tr("未删除 · %1").arg(QString::fromUtf8(error.what())));
            return;
        }
    }
    remember();
    route_.erase(route_.begin()+index);
    generated_.erase(generated_.begin()+index);
    if (!generated_.empty()) {
        generated_.front()=false;
        generated_.back()=false;
    }
    syncRoute(true);
    showUndoNotice(tr("已删除航点"));
}

// 列表同时显示手工和自动点。选择操作后关闭对话框，再由海图接收下一次点击。
void SimulationPanel::editPoints()
{
    if (route_.empty() || mode_!=Mode::Edit) return;
    undoNotice_->hide();
    dismissPointMenu();
    dismissCheck();
    QDialog dialog(window());
    dialog.setObjectName("routePointDialog");
    dialog.setWindowTitle(tr("编辑航点"));
    dialog.resize(std::min(480,window()->width()-32),std::min(496,window()->height()-66));
    dialog.setStyleSheet(QStringLiteral(
        "QDialog,QListWidget {background:#102934;color:#f1fcff;}"
        "QWidget {font-family:'Microsoft YaHei UI';font-size:14px;}"
        "QListWidget {border:0;outline:none;} QListWidget::item {padding:8px;border-bottom:1px solid #31535e;}"
        "QListWidget::item:selected {background:#255460;color:#a2f8e2;}"
        "QPushButton {min-height:34px;background:#193b48;color:#f2fcfc;border:1px solid #40616e;border-radius:8px;}"
        "QPushButton:hover {background:#285262;} QPushButton:disabled {color:#789399;}"
        "QLabel {color:#c2dbe2;}"));
    auto* body=new QVBoxLayout(&dialog);
    // 整条草稿的操作放在列表顶部，与下方选中航点的操作分开。
    auto* header=new QHBoxLayout;
    auto summary=tr("%1 个航点").arg(route_.size());
    if (route_.size()>=2) {
        const auto first=enc::nav::simulate({route_[0],route_[1]},1.,0);
        summary+=tr("  ·  %1 段  ·  首段 %2°").arg(route_.size()-1).arg(qRound(first.bearingDegrees)%360);
    }
    header->addWidget(new QLabel(summary),1);
    auto* clear=new QPushButton(tr("清空航点"));
    clear->setObjectName("simulationClear");
    clear->setAutoDefault(false);
    clear->setStyleSheet("color:#ffb5a2;padding:0 12px;");
    header->addWidget(clear);
    body->addLayout(header);
    auto* list=new QListWidget;
    list->setObjectName("routePointList");
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    body->addWidget(list,1);
    double length=0;
    for (std::size_t i=0;i<route_.size();++i) {
        const auto p=route_[i];
        if (i) length+=enc::nav::simulate({route_[i-1],p},1.,0).totalMeters;
        list->addItem(tr("%1    ·    累计 %2 米\n%3").arg(pointName(i)).arg(length,0,'f',0)
            .arg(coordinates(i)));
    }
    auto* actions=new QHBoxLayout;
    body->addLayout(actions);
    const auto add=[this,actions,&dialog](const char* id,const QString& text,int action) {
        auto* b=new QPushButton(text);
        b->setObjectName(id);
        actions->addWidget(b);
        connect(b,&QPushButton::clicked,&dialog,[&dialog,action]{dialog.done(action);});
        return b;
    };
    enum {Move=2,Remove,Clear};
    connect(clear,&QPushButton::clicked,&dialog,[&dialog] { dialog.done(Clear); });
    auto* move=add("routePointMove",tr("重选位置"),Move);
    move->setToolTip(tr("重选后作为规划指定点"));
    auto* remove=add("routePointRemove",tr("删除航点"),Remove);
    remove->setStyleSheet("color:#ffb5a2;");
    add("routePointClose",tr("返回"),QDialog::Rejected);
    connect(list,&QListWidget::currentRowChanged,&dialog,[move,remove](int row) {
        move->setEnabled(row>=0);
        remove->setEnabled(row>=0);
    });
    list->setCurrentRow(0);
    const int action=dialog.exec();
    if (action==Clear) {
        remember();
        route_.clear();
        generated_.clear();
        syncRoute();
        showUndoNotice(tr("已清空航点"));
        return;
    }
    const auto index=std::size_t(list->currentRow());
    if (index>=route_.size()) return;
    if (action==Remove) removePoint(index);
    else if (action==Move) movePoint(index);
}
