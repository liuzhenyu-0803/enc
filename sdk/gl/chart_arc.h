// SPDX-License-Identifier: GPL-2.0-or-later
// Qt 与原生 GL 共享固定版 RenderCARC_GLSL 的海图指令和物理像素几何。
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace enc { struct LightGraphic; }
namespace enc::gl::lights {
// 毫米单位的圆弧、扇腿和原始轮廓参数。
struct ArcInstruction {
    std::string outlineColor, color;
    int outlineWidth, width;
    double start, end;
    int radiusMm, legsMm;
};
// 解析后的顺时针方位和屏幕物理像素。
struct ArcLayout {
    double start, sweep, radius, width, border, legs, dash, gap;
    double skipFrom=0, skipTo=0; // 窄弧色带所在的半径区间，扇腿在此断开。
};
std::optional<ArcInstruction> parseArc(const std::vector<std::string>& args);
ArcLayout layoutArc(const ArcInstruction& source,double density,double displayMm,double worldPixels,int scamin);
// LIGHTS 的同位组在同一个物理尺寸下布局，保留每段方位与层间距。
ArcLayout layoutLightArc(const LightGraphic& graphic,double density,double displayMm,double worldPixels,int scamin);
// 剪去扇腿上屏外的距离区间，保留首划相位和靠近视口的实段。
template<class Emit> void arcDashes(const ArcLayout& a,const std::array<double,4>& clip,Emit append)
{
    constexpr double radians=3.14159265358979323846/180.;
    for (const double bearing:{a.start,a.start+a.sweep}) {
        const double x=std::sin(bearing*radians),y=-std::cos(bearing*radians);
        double first=0.,last=a.legs;
        const auto limit=[&](double direction,double lo,double hi) {
            if (std::abs(direction)<1.e-12) return lo<=0 && hi>=0;
            const double near=lo/direction,far=hi/direction;
            first=std::max(first,std::min(near,far));
            last=std::min(last,std::max(near,far));
            return first<=last;
        };
        if (!limit(x,clip[0]-2,clip[2]+2) || !limit(y,clip[1]-2,clip[3]+2)) continue;
        const double period=a.dash+a.gap;
        for (double t=std::floor(first/period)*period;t<last;t+=period) {
            const double end=std::min(a.legs,t+a.dash);
            if (end<first) continue;
            if (t>=a.skipTo || end<=a.skipFrom) append(x,y,t,end);
            else {
                if (t<a.skipFrom) append(x,y,t,a.skipFrom);
                if (end>a.skipTo) append(x,y,a.skipTo,end);
            }
        }
    }
}
} // namespace enc::gl::lights
