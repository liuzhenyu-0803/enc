// PC 海图手势。只接管命中航点或航段的单指和鼠标左键，空白处仍由 MapView 平移。
#include "simulation_panel.h"
#include "route_check_panel.h"
#include <enc/qt/map_view.h>
#include <QApplication>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QTouchEvent>
#include <cmath>
#include <stdexcept>

// 待选点、候选预览、完成与回放阶段均不允许拖改草稿。
bool SimulationPanel::canDrag() const
{
    return active_ && !inLibrary_ && mode_==Mode::Edit && !route_.empty() &&
           !via_->isChecked() && !review_->planning();
}

// 按下时只记录抓取点，不改变航线。轻点风险标记仍可查看原始记录。
bool SimulationPanel::beginDrag(QPointF pos,int touchId)
{
    if (!canDrag() || drag_) return false;
    const auto hit=overlay_->dragTargetAt(pos);
    if (!hit) return false;
    dismissPointMenu();
    drag_=Drag{*hit,pos,touchId};
    if (touchId<0) map_->setCursor(Qt::ClosedHandCursor);
    return true;
}

// 结束手势时恢复正常控件。检查面板原来打开时，要恢复到原来的位置。
void SimulationPanel::endDrag()
{
    const auto gesture=*drag_;
    drag_.reset();
    map_->setCursor(Qt::OpenHandCursor);
    if (!gesture.moved) return;
    setEnabled(true);
    note_->show();
    if (gesture.reviewVisible) review_->show();
}

// 取消只撤下预览，保留已完成的检查、原始点列、保存状态和撤销栈。
bool SimulationPanel::cancelDrag()
{
    if (!drag_) return false;
    const bool moved=drag_->moved;
    if (drag_->touchId<0) dropMouseRelease_=true;
    endDrag();
    if (moved) {
        overlay_->previewDrag(route_,std::nullopt);
        preview();
    }
    return true;
}

// 每帧都从按下时的原稿重新计算。拖动线段只插入一个点，松手后写入一次历史。
void SimulationPanel::moveDrag(QPointF pos,bool release)
{
    if (!canDrag() || drag_->target.index>=route_.size()) {
        cancelDrag();
        return;
    }
    const auto distance=(pos-drag_->press).manhattanLength();
    if (!drag_->moved) {
        if (distance<QApplication::startDragDistance()) {
            if (release) {
                // 菜单锚在航点坐标上。点标签时保留引线偏移，点航段仍按原逻辑查风险。
                const auto target=drag_->target;
                const auto anchor=drag_->press+target.offset;
                endDrag();
                if (!target.insert) openPointMenu(target.index,anchor);
                else pick(SimulationOverlay::coordinateAt(map_,pos),pos);
            }
            return;
        }
        drag_->moved=true;
        drag_->reviewVisible=!review_->isHidden();
        review_->hide();
        note_->hide();
        // 避免拖动途中键盘或第二种输入设备触发清空、撤销及换页。
        setEnabled(false);
        place(18);
    }
    const auto target=drag_->target;
    const auto anchor=pos+target.offset;
    const auto point=SimulationOverlay::coordinateAt(map_,anchor);
    // 松手点和标位都须在可见海图内。工具栏、窗外或无效航段不能成为新的标位。
    const auto onMap=[this](QPointF at) {
        const auto* child=parentWidget()->childAt(at.toPoint());
        return child==map_ || (child && map_->isAncestorOf(child));
    };
    auto next=route_;
    QString error;
    std::optional<enc::nav::Sample> sample;
    if (!onMap(pos) || !onMap(anchor) || !std::isfinite(point.lon) ||
        !std::isfinite(point.lat) || std::abs(point.lat)>85.05112878) {
        error=tr("请拖回海图内");
    } else {
        if (target.insert) next.insert(next.begin()+target.index,point);
        else next[target.index]=point;
        try {
            if (next.size()>1) sample=enc::nav::simulate(next,speed_->value(),0);
        } catch (const std::invalid_argument& e) {
            error=QString::fromUtf8(e.what());
        }
    }
    if (release) {
        endDrag();
        if (!error.isEmpty() || distance<1.) {
            overlay_->previewDrag(route_,std::nullopt);
            preview();
            if (!error.isEmpty()) setStatus(tr("未移动 · %1").arg(error));
            return;
        }
        remember();
        route_=std::move(next);
        // 移动自动转向点意味着用户指定了新的位置，后续规划必须经过这里。
        if (target.insert) generated_.insert(generated_.begin()+target.index,false);
        else generated_[target.index]=false;
        syncRoute(true);
        return;
    }

    if (!error.isEmpty()) {
        setStatus(error);
        metrics_->setText(tr("松开将取消这次调整"));
        return;
    }
    overlay_->previewDrag(next,target.index);
    points_->setText(tr("航点 %1").arg(next.size()));
    setStatus(target.insert?tr("插入途经点 %1").arg(target.index):
        !target.index?tr("移动起点"):target.index+1==route_.size()?tr("移动终点"):
        tr("移动途经点 %1").arg(target.index));
    if (sample) showMetrics(*sample);
    else metrics_->setText(tr("松开确认位置，按 Esc 取消。"));
}

// 地图保留未命中手势的完整事件序列。取消后拦下余下的左键事件，避免误选终点。
bool SimulationPanel::eventFilter(QObject* object,QEvent* event)
{
    if (object!=map_) return false;
    const auto type=event->type();
    if (type==QEvent::WindowDeactivate || type==QEvent::Hide || type==QEvent::UngrabMouse) {
        cancelDrag();
        if (type!=QEvent::UngrabMouse) dismissPointMenu();
        return false;
    }
    if (type==QEvent::Wheel && drag_) return true;
    if (type==QEvent::MouseButtonPress || type==QEvent::MouseButtonDblClick ||
        type==QEvent::MouseMove || type==QEvent::MouseButtonRelease) {
        const auto& mouse=*static_cast<QMouseEvent*>(event);
        const auto pos=mouse.localPos();
        if (type==QEvent::MouseMove) {
            if (drag_ && drag_->touchId<0) {
                // 刷新图层时系统可能补送无按键的悬停事件，只有释放或失去捕获才结束拖动。
                if (mouse.buttons()&Qt::LeftButton) moveDrag(pos,false);
                return true;
            }
            if (mouse.buttons()&Qt::LeftButton) return dropMouseRelease_;
            if (canDrag()) {
                const auto hit=overlay_->dragTargetAt(pos);
                const auto shape=!hit?Qt::OpenHandCursor:hit->insert?Qt::CrossCursor:Qt::SizeAllCursor;
                if (map_->cursor().shape()!=shape) map_->setCursor(shape);
            }
            return false;
        }
        if (mouse.button()!=Qt::LeftButton) return false;
        if (type==QEvent::MouseButtonRelease) {
            if (dropMouseRelease_) { dropMouseRelease_=false; return true; }
            if (!drag_ || drag_->touchId>=0) return false;
            moveDrag(pos,true);
            return true;
        }
        if (drag_ && drag_->touchId<0) cancelDrag();
        dropMouseRelease_=false;
        return beginDrag(pos,-1);
    }

    // 双指接续时撤销临时点，让原地图从当前两指的中心和间距开始缩放。
    if (type==QEvent::TouchCancel) {
        if (drag_ && drag_->touchId>=0) cancelDrag();
        return false;
    }
    if (type==QEvent::TouchBegin || type==QEvent::TouchUpdate || type==QEvent::TouchEnd) {
        const auto& touches=static_cast<QTouchEvent*>(event)->touchPoints();
        if (type==QEvent::TouchBegin) {
            if (touches.size()!=1 || !beginDrag(touches.first().pos(),touches.first().id())) return false;
        } else {
            if (!drag_ || drag_->touchId<0) return false;
            if (touches.size()!=1 || touches.first().id()!=drag_->touchId) {
                cancelDrag();
                return false;
            }
            moveDrag(touches.first().pos(),type==QEvent::TouchEnd);
        }
        event->accept();
        return true;
    }
    return false;
}
