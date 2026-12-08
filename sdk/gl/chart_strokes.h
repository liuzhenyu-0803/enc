// 线段保存原始 GL 端点及同宽屏幕条带，宿主能力决定提交方式，点选可使用同一地理对象。
#pragma once
#include <enc/gl/chart_base.h>
namespace enc::gl {
struct ScreenPoint {double x,y;};
struct StrokeRun {
    float width;
    std::vector<Vertex> triangles,lines;
};
using StrokeList=std::vector<StrokeRun>;
void stroke(StrokeList&,const ChartBaseView&,ScreenPoint a,ScreenPoint b,double width,
            std::array<std::uint8_t,3> color,double cycle=0,double duty=1,float alpha=1,
            const ScreenPoint* metersA=nullptr,const ScreenPoint* metersB=nullptr);
void emitInk(ChartBaseMesh&,const ChartBase&,const ChartBaseView&,const StrokeList&,
             int object,int priority,int primitive,bool exterior=false);
}
