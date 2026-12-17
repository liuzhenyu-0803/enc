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

// 列表同时显示手工和自动点。选择操作后关闭对话框，再由海图接收下一次点击。
void SimulationPanel::editPoints()
{
    if (route_.empty() || mode_!=Mode::Edit) return;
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
    auto* list=new QListWidget;
    list->setObjectName("routePointList");
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    body->addWidget(list,1);
    double length=0;
    for (std::size_t i=0;i<route_.size();++i) {
        const auto p=route_[i];
        if (i) length+=enc::nav::simulate({route_[i-1],p},1.,0).totalMeters;
        const QString label=!i?tr("起点"):i+1==route_.size()?tr("终点"):
            (generated_[i]?tr("自动转向点 %1"):tr("指定途经点 %1")).arg(i);
        list->addItem(tr("%1    ·    累计 %2 米\n%3°%4     %5°%6").arg(label).arg(length,0,'f',0)
            .arg(std::abs(p.lat),0,'f',5).arg(p.lat<0?"S":"N")
            .arg(std::abs(p.lon),0,'f',5).arg(p.lon<0?"W":"E"));
    }
    body->addWidget(new QLabel(tr("重选位置后，该点将作为规划时的指定点。")));
    auto* actions=new QHBoxLayout;
    body->addLayout(actions);
    const auto add=[actions,&dialog](const char* id,const QString& text,int action) {
        auto* b=new QPushButton(text);
        b->setObjectName(id);
        actions->addWidget(b);
        QObject::connect(b,&QPushButton::clicked,&dialog,[&dialog,action]{dialog.done(action);});
        return b;
    };
    enum {Move=2,Insert,Remove};
    add("routePointMove",tr("重选位置"),Move);
    auto* insert=add("routePointInsert",tr("在后插入"),Insert);
    auto* remove=add("routePointRemove",tr("移除"),Remove);
    add("routePointClose",tr("返回"),QDialog::Rejected);
    connect(list,&QListWidget::currentRowChanged,&dialog,[=](int row) {
        insert->setEnabled(row>=0 && row+1<list->count());
        remove->setEnabled(row>0 && row+1<list->count());
    });
    list->setCurrentRow(0);
    const int action=dialog.exec();
    const auto index=std::size_t(list->currentRow());
    if (index>=route_.size()) return;
    if (action==Remove && index>0 && index+1<route_.size()) {
        try {
            enc::nav::simulate({route_[index-1],route_[index+1]},1.,0);
        } catch (const std::invalid_argument& error) {
            setStatus(QString::fromUtf8(error.what()));
            return;
        }
        remember();
        route_.erase(route_.begin()+index);
        generated_.erase(generated_.begin()+index);
        syncRoute();
    } else if (action==Move || (action==Insert && index+1<route_.size())) {
        if (action==Move) replaceAt_=index;
        else insertAt_=index+1;
        via_->setChecked(true);
        preview();
    }
}
