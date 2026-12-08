// 相同物理笔宽的 GL_LINES 一次提交；纹理覆盖图裁剪普通笔迹，虚线以真实起点计距。
#include "chart_strokes.h"
#include <algorithm>
#include <cmath>
namespace enc::gl {
void stroke(StrokeList& list,const ChartBaseView& v,ScreenPoint a,ScreenPoint b,double width,
            std::array<std::uint8_t,3> color,double cycle,double duty,float alpha,const ScreenPoint* metersA,const ScreenPoint* metersB) {
    if (std::max(a.x,b.x)<-width || std::max(a.y,b.y)<-width || std::min(a.x,b.x)>v.width+width ||
        std::min(a.y,b.y)>v.height+width || (a.x==b.x && a.y==b.y)) return;
    if (list.empty() || list.back().width!=float(width)) list.push_back({float(width)});
    auto& run=list.back();
    const bool xMajor=std::abs(b.x-a.x)>=std::abs(b.y-a.y);
    const double half=std::round(width)*.5,nx=xMajor?0:half,ny=xMajor?half:0;
    const auto vertex=[&](double x,double y,bool center=false) {
        Vertex p{float((x-v.width*.5)/v.worldPixels),float((y-v.height*.5)/v.worldPixels),0,0,
                 color[0]/255.f,color[1]/255.f,color[2]/255.f,alpha};
        p.dashX=float(x-a.x); p.dashY=float(y-a.y);
        if (center) { p.x=float(x); p.y=float(y); p.dashX=float(a.x);p.dashY=float(a.y); }
        p.dashPeriod=float(cycle);p.dashFraction=float(duty);
        return p;
    };
    auto av=vertex(a.x,a.y,true),bv=vertex(b.x,b.y,true);
    if (metersA && metersB && !cycle) {
        av.x=float(metersA->x);av.y=float(metersA->y);av.u=-1.25f;
        bv.x=float(metersB->x);bv.y=float(metersB->y);bv.u=-1.25f;
    }
    run.lines.push_back(av);run.lines.push_back(bv);
    const auto p=vertex(a.x-nx,a.y-ny),q=vertex(b.x-nx,b.y-ny),r=vertex(b.x+nx,b.y+ny),s=vertex(a.x+nx,a.y+ny);
    run.triangles.insert(run.triangles.end(),{p,q,r,p,r,s});
}
void emitInk(ChartBaseMesh& mesh,const ChartBase&,const ChartBaseView&,const StrokeList& list,
             int object,int priority,int primitive,bool exterior) {
    for (const auto& run:list) {
        const auto first=mesh.vertices.size();
        // 窄线设备的条带与硬件线共用片元覆盖掩膜。点选用同一有效覆盖筛选。
        mesh.vertices.insert(mesh.vertices.end(),run.triangles.begin(),run.triangles.end());
        if (mesh.vertices.size()==first) continue;
        const auto before=mesh.strokes.size();
        mesh.strokes.insert(mesh.strokes.end(),run.lines.begin(),run.lines.end());
        mesh.ranges.push_back({first,mesh.vertices.size(),object,priority,primitive,false,{},exterior,before,mesh.strokes.size(),run.width});
    }
}
}
