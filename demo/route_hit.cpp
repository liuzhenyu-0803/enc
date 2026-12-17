// 沿实际绘制的球面折线拾取。输入和容差均为逻辑像素，沿用显示层对日期线的展开。
#include "simulation_overlay.h"
#include <algorithm>

namespace {
// 与有限线段的距离平方。线段缩成一个像素时仍可拾取。
double squaredDistance(QPointF pos,QPointF start,QPointF end)
{
    const auto edge=end-start;
    const auto length2=QPointF::dotProduct(edge,edge);
    const auto t=length2>0?std::clamp(QPointF::dotProduct(pos-start,edge)/length2,0.,1.):0.;
    const auto delta=(pos-start)-edge*t;
    return QPointF::dotProduct(delta,delta);
}
} // namespace

// 小圆点优先于文字和引线，航点优先于线。命中同类对象时选择最近的一个。
std::optional<SimulationOverlay::DragTarget> SimulationOverlay::dragTargetAt(QPointF pos) const
{
    if (waypoints_.empty()) return {};
    std::optional<DragTarget> hit;
    int priority=0;
    double best=0;
    const auto accept=[&](int level,double d2,double radius,DragTarget target) {
        if (d2>radius*radius || level<priority || (level==priority && d2>=best)) return;
        hit=target;
        priority=level;
        best=d2;
    };
    const auto copies=projections();
    for (const auto& screen:copies) {
        for (std::size_t i=0;i<waypoints_.size();++i) {
            const auto& wp=waypoints_[i];
            const auto anchor=screen.map(path_[wp.pathIndex]);
            const auto center=anchor+wp.labelOffset;
            const DragTarget target{i,false,anchor-pos};
            accept(4,squaredDistance(pos,anchor,anchor),10,target);
            accept(3,squaredDistance(pos,center,center),15,target);
            accept(2,squaredDistance(pos,anchor,center),5,target);
        }
    }
    if (hit) return hit;
    // 一个长航段可能包含多段球面采样，插入下标始终是该航段的终点下标。
    for (const auto& screen:copies) {
        auto a=screen.map(path_.first());
        for (std::size_t i=1;i<waypoints_.size();++i) {
            for (int k=waypoints_[i-1].pathIndex+1;k<=waypoints_[i].pathIndex;++k) {
                const auto b=screen.map(path_[k]);
                accept(1,squaredDistance(pos,a,b),8,{i,true,{}});
                a=b;
            }
        }
    }
    return hit;
}
