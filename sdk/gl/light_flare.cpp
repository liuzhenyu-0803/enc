// SPDX-License-Identifier: GPL-2.0-or-later
// 将固定版 HPGL 灯芒转成直通道 POT 纹理。移动设备和桌面使用同一份整数笔画，无窗口或字体依赖。
#include "light_parts.h"
#include "area_graphics_data.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace enc::gl::lights {
namespace {
struct Point {int x,y;};
using Rgb=std::array<std::uint8_t,3>;
// tip 是笔头与长边相切的位置，cap 是非切线顶点。二者保留 Win32 的亚像素外扩差异。
struct NibVertex {int tipX,tipY,capX,capY; bool nextOnTie;};
#include "light_pen_data.inc"
// 下一次幂保留纹理原点和透明边缘；颜色键以内和外侧的透明纹素分别保留各自 RGB。
int powerOfTwo(int n) {int value=1;while(value<n) value*=2;return value;}
// 设备整数栅格。LineTo 不含终点，多边形采用交替填充并按相同画笔封边。
struct Bitmap {
    SymbolAtlas& atlas;
    int w,h;
    void pixel(int x,int y,const Rgb& rgb) {
        if(x<0 || y<0 || x>=w || y>=h) return;
        auto* p=atlas.rgba.data()+(std::size_t(y)*atlas.width+x)*4;
        std::copy(rgb.begin(),rgb.end(),p);p[3]=255;
    }
    void line(Point a,Point b,int width,const Rgb& rgb) {
        if(width>1) {wideLine(a,b,width,rgb);return;}
        const int dx=std::abs(b.x-a.x),dy=std::abs(b.y-a.y),sx=a.x<b.x?1:-1,sy=a.y<b.y?1:-1;
        int err=dx-dy;
        while(a.x!=b.x || a.y!=b.y) {
            pixel(a.x,a.y,rgb);
            const int e=err*2;
            if(e>-dy || (e==-dy && sx<0)) {err-=dy;a.x+=sx;}
            if(e< dx || (e== dx && sy<0)) {err+=dx;a.y+=sy;}
        }
    }
    void polygon(const std::vector<Point>& pts,const Rgb& color,int units=1) {
        if(pts.size()<3) return;
        int lo=h*units,hi=0;
        for(auto p:pts){lo=std::min(lo,p.y);hi=std::max(hi,p.y);}
        std::vector<double> cuts;
        for(int y=std::max(0,lo/units);y<std::min((hi+units-1)/units,h);++y) {
            cuts.clear();
            for(std::size_t i=0,j=pts.size()-1;i<pts.size();j=i++) {
                const auto a=pts[j],b=pts[i];
                const int pos=y*units;
                if((a.y<=pos && b.y>pos) || (b.y<=pos && a.y>pos))
                    cuts.push_back((a.x+double(pos-a.y)*(b.x-a.x)/(b.y-a.y))/units);
            }
            std::sort(cuts.begin(),cuts.end());
            for(std::size_t i=1;i<cuts.size();i+=2)
                for(int x=std::max(0,int(std::ceil(cuts[i-1])));x<std::min(w,int(std::ceil(cuts[i])));++x) pixel(x,y,color);
        }
    }
    // 宽笔是一对圆端帽与其公切边。取法向投影最大的笔头顶点，将闭合轮廓按 1/16 像素扫描。
    void wideLine(Point a,Point b,int width,const Rgb& color) {
        if(width>20) throw std::invalid_argument("Light pen exceeds the redrawn device range");
        const auto* pen=penVertices+penOffsets[width];
        const int size=penOffsets[width+1]-penOffsets[width], dx=b.x-a.x,dy=b.y-a.y;
        const auto normal=[&](int i) {
            const int x=pen[i].capX,y=pen[i].capY;
            return dy*(x+(x>0)-(x<0))-dx*(y+(y>0)-(y<0));
        };
        int first=0;
        for(int i=1;i<size;++i) if(normal(i)>normal(first)) first=i;
        const int next=(first+1)%size,prev=(first+size-1)%size;
        if(normal(first)==normal(next) && pen[first].nextOnTie) first=next;
        else if(normal(first)==normal(prev) && !pen[prev].nextOnTie) first=prev;
        std::vector<Point> outline;
        for(int end=0;end<2;++end) {
            const Point p=end?b:a;
            for(int j=0;j<=size/2;++j) {
                const auto& v=pen[(first+end*size/2+j)%size];
                const bool tip=(dx || dy) && (j==0 || j==size/2);
                outline.push_back({16*p.x+(tip?v.tipX:v.capX),16*p.y+(tip?v.tipY:v.capY)});
            }
        }
        polygon(outline,color,16);
    }
};
struct Source { int originX,originY,pivotX,pivotY,width,height; std::vector<HpglInk> ink; };
// 每个资源目录只编译一次实际图示，颜色在按配色生成纹理时分配。
const std::map<std::string,Source>& flares(const std::filesystem::path& directory)
{
    static thread_local std::filesystem::path active;
    static thread_local std::map<std::string,Source> sources;
    if(active==directory && !sources.empty()) return sources;
    std::map<std::string,Source> loaded;
    CPLXMLTreeCloser xml(CPLParseXMLFile((directory/"chartsymbols.xml").u8string().c_str()));
    const auto* nodes=xml?CPLGetXMLNode(xml.get(),"=chartsymbols.symbols"):nullptr;
    for(auto* n=nodes?nodes->psChild:nullptr;n;n=n->psNext) {
        if(n->eType!=CXT_Element) continue;
        const std::string name=CPLGetXMLValue(n,"name","");
        if(name!="LIGHTS11" && name!="LIGHTS12" && name!="LIGHTS13" && name!="LITDEF11") continue;
        const auto* v=CPLGetXMLNode(n,"vector");
        if(!v) continue;
        const auto integer=[&](const char* key){return std::stoi(CPLGetXMLValue(v,key,"0"));};
        loaded.emplace(name,Source{integer("origin.x"),integer("origin.y"),integer("pivot.x"),integer("pivot.y"),
                                    integer("width"),integer("height"),hpgl::compileHpgl(n)});
    }
    active=directory;sources.swap(loaded);
    return sources;
}
// 原程序给缓冲和随显示密度缩放的笔迹分别取整，几何变换遵循 RotatePoint、wxPoint 的顺序。
std::shared_ptr<const SymbolAtlas> raster(const Source& s,const HazardSymbols& symbols,double density,double bearing)
{
    if (!(density>0 && density<=100)) return {};
    const float fsf=float(100./density);
    const auto extent=[&](int n){return int(int(int(n*(6.*5./7.))/fsf)/fsf);};
    const int w=extent(s.originX+s.width),h=extent(s.originY+s.height);
    if(w<=0 || h<=0 || w>4096 || h>4096) return {};
    auto texture=std::make_shared<SymbolAtlas>();
    texture->width=powerOfTwo(w);texture->height=powerOfTwo(h);texture->repeat=true;
    texture->rgba.assign(std::size_t(texture->width)*texture->height*4,0);
    Bitmap bitmap{*texture,w,h};
    for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
        auto* p=texture->rgba.data()+(std::size_t(y)*texture->width+x)*4;
        p[0]=p[1]=p[2]=2;
    }
    const double angle=bearing*std::acos(-1.)/180.,c=std::cos(angle),t=std::sin(angle);
    const double ox=s.originX-s.pivotX,oy=s.originY-s.pivotY;
    const double scale=100./float(density)/float(5./7.)/.8;
    const auto device=[&](HpglPoint pt) {
        const double x=std::round(100*pt.x)-ox,y=std::round(100*pt.y)-oy;
        return Point{int((int(x*c-y*t)+ox)/scale),int((int(x*t+y*c)+oy)/scale)};
    };
    for(const auto& part:s.ink) {
        auto color=symbols.areas().color(part.color);
        if(!color) continue;
        const bool filled=part.kind==HpglKind::Fill;
        const int width=filled?part.penWidth:int(part.penWidth*std::max(1.,std::floor(density/5.)));
        for(const auto& path:part.paths) {
            std::vector<Point> points;
            for(auto p:path) points.push_back(device(p));
            if(filled) bitmap.polygon(points,*color);
            for(std::size_t i=1;i<points.size();++i) bitmap.line(points[i-1],points[i],width,*color);
        }
    }
    return texture;
}
}
std::shared_ptr<const SymbolAtlas> flare(const HazardSymbols& symbols,const std::string& name,double density,double bearing)
{
    using Key=std::tuple<std::filesystem::path,ColorScheme,std::string,double,double>;
    static thread_local std::map<Key,std::shared_ptr<const SymbolAtlas>> cache;
    static thread_local std::size_t cacheBytes=0;
    const Key key{symbols.directory(),symbols.scheme(),name,density,bearing};
    const auto it=cache.find(key);
    if(it!=cache.end()) return it->second;
    const auto& sources=flares(symbols.directory());
    const auto src=sources.find(name);
    if(src==sources.end()) return {};
    auto texture=raster(src->second,symbols,density,bearing);
    if(!texture) return {};
    constexpr std::size_t budget=16u*1024*1024;
    const auto bytes=texture->rgba.size();
    if(bytes>budget) return texture;
    if(cache.size()>=16 || cacheBytes+bytes>budget) {cache.clear();cacheBytes=0;}
    cacheBytes+=bytes;
    return cache.emplace(key,std::move(texture)).first->second;
}
}
