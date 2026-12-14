// SPDX-License-Identifier: GPL-2.0-or-later
// 将 OpenCPN RenderCARC_GLSL 的双次灯弧与 DrawDashLine 的实段提交到通用宿主图层。
#include "light_parts.h"
#include "../src/senc_coordinates.h"
#include "../src/portrayal_number.h"
#include <charconv>
#include <algorithm>
#include <cmath>

namespace enc::gl::lights {
// 原版以整数读取两类宽度和半径，按双精度读取两端方位。
std::optional<ArcInstruction> parseArc(const std::vector<std::string>& args)
{
    if (args.size()!=8 || args[0].empty() || args[2].empty()) return {};
    ArcInstruction source{};
    const auto numeric=[](std::string_view s) {
        if (!s.empty() && s.front()=='+') s.remove_prefix(1);
        return s;
    };
    const auto integer=[&](std::string_view s,int& value) {
        s=numeric(s);
        const auto end=s.data()+s.size();
        const auto result=std::from_chars(s.data(),end,value);
        return result.ec==std::errc{} && result.ptr==end && value>=0;
    };
    const auto start=portrayalNumber(numeric(args[4])), end=portrayalNumber(numeric(args[5]));
    if (!start || !end || !integer(args[1],source.outlineWidth) || !integer(args[3],source.width) ||
        !integer(args[6],source.radiusMm) || !integer(args[7],source.legsMm)) return {};
    source.outlineColor=args[0]; source.color=args[2];
    source.start=*start; source.end=*end;
    return source;
}

// 按屏幕物理尺寸、密度、视图比例尺和 SCAMIN 还原圆弧尺寸。
ArcLayout layoutArc(const ArcInstruction& s,double density,double displayMm,double worldPixels,int scamin)
{
    int radius=s.radiusMm, legs=s.legsMm, width=s.width;
    if (displayMm>0 && radius>displayMm/10.) {
        const double factor=radius/(displayMm/10.);
        radius=static_cast<int>(radius/factor);
        legs=static_cast<int>(legs/factor);
        width=std::max(1,static_cast<int>(width/factor));
    }
    double rad=radius*density, sec=legs*density, arcw=displayMm>200 ? density : width*density;
    if ((scamin<=0 || scamin>1e8) && worldPixels>0) {
        const double ppm=worldPixels/(360.*senc::radians*senc::radius);
        const double scale=rad>0 ? std::clamp(1000.*ppm/rad,.5,1.) : 1.;
        rad*=scale; sec*=scale; arcw=std::min(arcw*scale,rad/10.);
    }
    double start=s.start, end=s.end;
    if (start>360.) start-=360.;
    if (end>360.) end-=360.;
    if (end<=start) end+=360.;
    if (start<0 || end<0) { start+=360.; end+=360.; }
    return {start,end-start,rad,arcw,arcw+s.outlineWidth,sec,
            std::max(4.,2.*int(3.6*density/3)),std::max(4.,2.*int(1.8*density/3))};
}

// 屏幕限幅和未设 SCAMIN 的额外缩放均取决于同位最外环，所有半径、线宽、腿长共用浮点比例。
ArcLayout layoutLightArc(const LightGraphic& g,double density,double displayMm,double worldPixels,int scamin)
{
    const double outer=g.groupRadiusMm>0 ? g.groupRadiusMm : g.radiusMm;
    const double inner=g.groupInnerMm>0 ? g.groupInnerMm : g.radiusMm;
    double pixelsPerMm=density;
    if (displayMm>0 && outer>displayMm/10.) pixelsPerMm*=displayMm/(10.*outer);
    const bool autoScale=!g.groupHasScamin && (scamin<=0 || scamin>1e8) && worldPixels>0;
    if (autoScale && outer>0 && pixelsPerMm>0) {
        const double ppm=worldPixels/(360.*senc::radians*senc::radius);
        pixelsPerMm*=std::clamp(1000.*ppm/(outer*pixelsPerMm),.5,1.);
    }
    const double radius=g.radiusMm*pixelsPerMm;
    double width=(displayMm>200 || g.faint ? 1. : 2.)*pixelsPerMm;
    if (autoScale) width=std::min(width,radius/10.);
    const double sweep=g.sweep();
    const double legs=g.legsMm>0 ? std::max(g.legsMm,outer+5.)*pixelsPerMm : 0.;
    ArcLayout a{g.start,sweep,radius,width,width+4.,legs,
                std::max(4.,2.*int(3.6*density/3)),std::max(4.,2.*int(1.8*density/3))};
    if (legs>0 && (g.groupNarrow || sweep<=1. || sweep*senc::radians*radius<4.)) {
        // 两像素黑色扇腿可能盖住整段窄弧。相邻灯也留出相同的缺口，且不改变真实扇界。
        const double margin=pixelsPerMm+3.;
        a.skipFrom=std::max(0.,inner*pixelsPerMm-margin);
        a.skipTo=outer*pixelsPerMm+margin;
    }
    return a;
}

namespace {
// 通用 CA 和灯光扇区共用相同的着色器顶点格式、轮廓与虚线笔迹。
void submitArc(PointMark& mark,const HazardSymbols& symbols,const ChartBaseView& view,
               const std::string& color,const ArcLayout& a)
{
    const auto rgb=symbols.areas().color(color).value_or(std::array<std::uint8_t,3>{});
    const double radius=a.radius, start=a.start, sweep=a.sweep;
    const auto ring=[&](double thickness,float r,float g,float b) {
        const auto vertex=[&](double x,double y)->Vertex {
            return {mark.localX,mark.localY,float(x),float(y),r,g,b,1,float(-2-thickness),float(radius),
                    float(mark.graphics.screenX),float(view.height-mark.graphics.screenY),
                    float(start*senc::radians),float((start+sweep)*senc::radians)};
        };
        const double reach=radius+20.;
        const auto a=vertex(-reach,-reach),b1=vertex(reach,-reach),c=vertex(-reach,reach),d=vertex(reach,reach);
        mark.graphics.vertices.insert(mark.graphics.vertices.end(),{a,b1,c,c,b1,d});
    };
    // 原函数读取 outline_color，但传入着色器的轮廓固定为不透明黑色。
    ring(a.border,0,0,0);
    ring(a.width,rgb[0]/256.f,rgb[1]/256.f,rgb[2]/256.f);
    arcDashes(a,{-mark.graphics.screenX,-mark.graphics.screenY,view.width-mark.graphics.screenX,
                 view.height-mark.graphics.screenY},[&](double x,double y,double start,double end) {
        const auto vertex=[&](double t,double side)->Vertex {
            return {mark.localX,mark.localY,float(t*x-side*y),float(t*y+side*x),0,0,0,1};
        };
        const auto v0=vertex(start,-1),v1=vertex(end,-1),v2=vertex(start,1),v3=vertex(end,1);
        mark.graphics.vertices.insert(mark.graphics.vertices.end(),{v0,v1,v2,v2,v1,v3});
    });
}
}

// NEWOBJ 等原始 CA 继续遵循固定版的整毫米参数规则。
void arc(PointMark& mark,const HazardSymbols& symbols,const ChartBaseView& view,double density,double displayMm,
         int scamin,const ArcInstruction& source)
{
    submitArc(mark,symbols,view,source.color,layoutArc(source,density,displayMm,view.worldPixels,scamin));
}

// LIGHTS 的图形和命中范围使用同一组物理像素参数。
void lightArc(PointMark& mark,const HazardSymbols& symbols,const ChartBaseView& view,double density,double displayMm,
              int scamin,const LightGraphic& graphic)
{
    submitArc(mark,symbols,view,graphic.name,layoutLightArc(graphic,density,displayMm,view.worldPixels,scamin));
}
}
