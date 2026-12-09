// SPDX-License-Identifier: GPL-2.0-or-later
// 将 OpenCPN RenderCARC_GLSL 的双次灯弧与 DrawDashLine 的实段提交到通用宿主图层。
#include "light_parts.h"
#include "../src/senc_coordinates.h"
#include <algorithm>
#include <cmath>

namespace enc::gl::lights {
// 同一渲染半径用于片元和上游 RenderCARC_GLSL 最后写回的方形地理范围。
double arcRadius(double mm,double density,double displayMm,double worldPixels,int scamin)
{
    const double nominal=std::trunc(mm*std::min(1.,displayMm/(10.*mm)))*density;
    if (nominal<=0 || (scamin>0 && scamin<=1e8)) return nominal;
    const double ppm=worldPixels/(360.*senc::radians*senc::radius);
    return nominal*std::clamp(1000.*ppm/nominal,.5,1.);
}

void arc(PointMark& mark,const HazardSymbols& symbols,const ChartBaseView& view,double density,double displayMm,
         int scamin,double start,double sweep,double radiusMm,double legsMm,const char* color,bool faint)
{
    const auto rgb=symbols.areas().color(color);
    if(!rgb) return;
    const double fit=std::min(1.,displayMm/(10.*radiusMm));
    // RenderCARC_GLSL 的原始毫米参数是 long，小屏按屏宽上限缩小时截断到整毫米。
    const double radius=arcRadius(radiusMm,density,displayMm,view.worldPixels,scamin);
    double legs=std::trunc(legsMm*fit)*density;
    // 画布以物理毫米标定。没有 SCAMIN 时固定版按 1000 m 目标半径缩放，最多减半。
    double width=displayMm>200 ? density : std::max(1.,std::floor((faint?1.:2.)*fit))*density;
    if (scamin<=0 || scamin>1e8) {
        const double nominal=std::trunc(radiusMm*fit)*density;
        const double scale=nominal>0 ? radius/nominal : 1.;
        legs*=scale; width=std::min(width*scale,radius/10.);
    }
    const auto ring=[&](double thickness,float r,float g,float b) {
        const auto vertex=[&](double x,double y)->Vertex {
            return {mark.localX,mark.localY,float(x),float(y),r,g,b,1,float(-2-thickness),float(radius),
                    float(mark.graphics.screenX),float(view.height-mark.graphics.screenY),
                    float(start*senc::radians),float((start+sweep)*senc::radians)};
        };
        const double reach=radius+thickness*.5+2.;
        const auto a=vertex(-reach,-reach),b1=vertex(reach,-reach),c=vertex(-reach,reach),d=vertex(reach,reach);
        mark.graphics.vertices.insert(mark.graphics.vertices.end(),{a,b1,c,c,b1,d});
    };
    ring(width+4,0,0,0);
    ring(width,(*rgb)[0]/256.f,(*rgb)[1]/256.f,(*rgb)[2]/256.f);
    const double draw=std::max(4.,2.*int(3.6*density/3)),gap=std::max(4.,2.*int(1.8*density/3));
    for(double bearing:{start,start+sweep}) {
        const double sa=std::sin(bearing*senc::radians),ca=std::cos(bearing*senc::radians);
        for(double pos=0;pos<legs;pos+=draw+gap) {
            const double end=std::min(legs,pos+draw);
            const auto vertex=[&](double t,double side)->Vertex {
                return {mark.localX,mark.localY,float(t*sa+side*ca),float(-t*ca+side*sa),0,0,0,1};
            };
            const auto a=vertex(pos,-1),b=vertex(end,-1),c=vertex(pos,1),d=vertex(end,1);
            mark.graphics.vertices.insert(mark.graphics.vertices.end(),{a,b,c,c,b,d});
        }
    }
}
}
