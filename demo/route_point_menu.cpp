// 海图上的航点操作卡。与地图同属工作区，轻点弹出，拖动仍沿用原有地图手势。
#include "simulation_panel.h"
#include <enc/qt/map_view.h>
#include <QBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <algorithm>

namespace {
// 候选位置先避开标位，再尽量避让编辑栏、比例尺和地图控件。窄窗优先保证按钮可点。
QPoint menuPosition(QPoint pin,QSize size,QRect bounds,QRect bar)
{
    const auto area=bounds.adjusted(9,9,-9,-9);
    const int w=size.width(),h=size.height(),gap=53;
    const int x=pin.x()-w/2,y=pin.y()-h/2;
    const QPoint choices[]={{x,pin.y()-gap-h},{pin.x()+gap,y},{pin.x()-gap-w,y},
                            {x,pin.y()+gap},{x,area.bottom()-h+1},{x,area.top()}};
    const auto clamp=[](int n,int first,int last) { return std::clamp(n,first,std::max(first,last)); };
    const QRect marker(pin-QPoint(45,45),QSize(91,91));
    const QRect tools(area.right()-72,area.top(),73,area.height());
    QPoint best;
    int minimum=100;
    for (const auto pos:choices) {
        const QRect card(QPoint(clamp(pos.x(),area.left(),area.right()-w+1),
                                clamp(pos.y(),area.top(),area.bottom()-h+1)),size);
        const int score=(card.contains(pin)?16:0)+(card.intersects(marker)?8:0)+
                        (card.intersects(bar)?4:0)+(card.intersects(tools)?2:0);
        if (score<minimum) {
            best=card.topLeft();
            minimum=score;
            if (!score) break;
        }
    }
    return best;
}
} // namespace

// 坐标直接可见并可选中复制，关闭、重选和删除均可通过键盘聚焦。
void SimulationPanel::buildPointMenu()
{
    pointMenu_=new QFrame(parentWidget());
    pointMenu_->setObjectName("routePointMenu");
    pointMenu_->setFocusPolicy(Qt::StrongFocus);
    pointMenu_->setMinimumWidth(260);
    pointMenu_->setStyleSheet(QStringLiteral(
        "QFrame#routePointMenu {background:#102934;border:1px solid #6ca59f;border-radius:14px;}"
        "QWidget {font-family:'Microsoft YaHei UI';}"
        "QLabel#routePointTitle {font-size:17px;font-weight:600;color:#91efd5;}"
        "QLabel#routePointCoordinates {font-size:14px;color:#e3f4f6;selection-background-color:#346776;}"
        "QPushButton {font-size:14px;min-height:36px;padding:0 10px;border-radius:8px;}"
        "QPushButton#routePointMenuClose {font-size:20px;min-height:28px;min-width:28px;padding:0;}"
        "QPushButton#routePointMenuDelete {color:#ffb5a2;border-color:#92594f;background:#392f32;}"
        "QPushButton#routePointMenuDelete:hover {background:#583537;}"));
    auto* layout=new QVBoxLayout(pointMenu_);
    layout->setContentsMargins(14,10,14,13);
    layout->setSpacing(9);
    auto* heading=new QHBoxLayout;
    layout->addLayout(heading);
    pointTitle_=new QLabel;
    pointTitle_->setObjectName("routePointTitle");
    heading->addWidget(pointTitle_,1);
    const auto button=[this](const char* id,const QString& text) {
        auto* b=new QPushButton(text,pointMenu_);
        b->setObjectName(id);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };
    auto* close=button("routePointMenuClose",tr("×"));
    close->setAccessibleName(tr("关闭航点菜单"));
    heading->addWidget(close);
    pointCoordinates_=new QLabel;
    pointCoordinates_->setObjectName("routePointCoordinates");
    pointCoordinates_->setTextFormat(Qt::PlainText);
    pointCoordinates_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    pointCoordinates_->setCursor(Qt::IBeamCursor);
    layout->addWidget(pointCoordinates_);
    auto* row=new QHBoxLayout;
    layout->addLayout(row);
    auto* move=button("routePointMenuMove",tr("重选位置"));
    auto* remove=button("routePointMenuDelete",tr("删除航点"));
    row->addWidget(move,1);
    row->addWidget(remove,1);
    connect(close,&QPushButton::clicked,this,&SimulationPanel::dismissPointMenu);
    connect(move,&QPushButton::clicked,this,[this] { if (menuIndex_) movePoint(*menuIndex_); });
    connect(remove,&QPushButton::clicked,this,[this] { if (menuIndex_) removePoint(*menuIndex_); });
    connect(map_,&enc::qt::MapView::viewportChanged,this,&SimulationPanel::dismissPointMenu);
    pointMenu_->hide();
}

// 按点列的实际坐标显示，经纬度不从标签或鼠标位置反算。
void SimulationPanel::openPointMenu(std::size_t index,QPointF anchor)
{
    if (!canDrag() || index>=route_.size()) return;
    undoNotice_->hide();
    dismissCheck();
    menuIndex_=index;
    pointTitle_->setText(pointName(index));
    pointMenu_->setAccessibleName(pointTitle_->text());
    pointCoordinates_->setText(coordinates(index));
    overlay_->selectPoint(index);
    pointMenu_->adjustSize();
    pointMenu_->move(menuPosition(anchor.toPoint(),pointMenu_->size(),parentWidget()->rect(),geometry()));
    pointMenu_->show();
    pointMenu_->raise();
    pointMenu_->setFocus(Qt::OtherFocusReason);
}

// 页面、视口或航线变化时清除下标，防止菜单继续操作变更后的其他点。
bool SimulationPanel::dismissPointMenu()
{
    if (!menuIndex_) return false;
    menuIndex_.reset();
    pointMenu_->hide();
    overlay_->selectPoint(std::nullopt);
    return true;
}

// Esc 逐层退出，重选尚未落点时恢复原有航点和风险状态。
bool SimulationPanel::cancelPointEdit()
{
    if (dismissPointMenu()) return true;
    if (!active_ || inLibrary_ || !via_->isChecked()) return false;
    via_->click();
    return true;
}
