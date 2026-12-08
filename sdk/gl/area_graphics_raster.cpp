// 以整数设备坐标生成原始 HPGL 纹理，按上游 POT 分配、预乘舍入和错行规律平铺。
#include "area_graphics_data.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace enc::gl::hpgl {
namespace {
using Rgb=std::array<std::uint8_t,3>;
struct Point { int x,y; };
// 图案的离屏设备不启用抗锯齿。模板边界外的笔迹自动裁掉。
void solid(SymbolAtlas& image,int x,int y,const Rgb& rgb) {
    if (x<0 || y<0 || x>=image.width || y>=image.height) return;
    auto* dst=image.rgba.data()+4*(std::size_t(y)*image.width+x);
    std::copy(rgb.begin(),rgb.end(),dst);dst[3]=255;
}
// 设备整数线按长轴 16.16 斜率取样，前一段的终止像素用于处理转折处的漏点。
// 取整与连接规则参考 Qt 5.15.2 QtGui qcosmeticstroker.cpp，Copyright (C) 2016 The Qt Company Ltd.
// 该部分按 GPL-2.0 使用，许可证见 third_party/opencpn/geoprim/COPYING.gplv2。
struct Join { Point last{}; int direction=0; bool aligned=false; };
void thin(SymbolAtlas& dst,Point a,Point b,const Rgb& rgb,Join& join,bool draw=true) {
    const bool steep=std::abs(b.y-a.y)>std::abs(b.x-a.x);
    if (steep) {std::swap(a.x,a.y);std::swap(b.x,b.y);}
    const bool reverse=a.x>b.x;
    if (reverse) std::swap(a,b);
    const int length=b.x-a.x;
    if (!length) return;
    const int increment=(b.y-a.y)*65536/length;
    int origin=a.y*65536+std::max(increment,0)/2;
    const int direction=(steep?2:1)*(reverse?-1:1);
    const bool aligned=std::abs(increment)<16384;
    int first=0,end=length;
    if (join.direction==-direction && reverse) ++end;
    const auto at=[&](int i) {
        const int x=a.x+i,y=(origin+increment*i)>>16;
        return steep?Point{y,x}:Point{x,y};
    };
    const auto head=at(reverse?end-1:first);
    auto tail=at(reverse?first:end-1);
    if (join.direction) {
        const int dx=std::abs(head.x-join.last.x),dy=std::abs(head.y-join.last.y);
        if (!dx && !dy) {if (reverse) --end;else ++first;}
        else if (direction!=join.direction && ((aligned && join.aligned && dx && dy) || dx>1 || dy>1)) {
            if (reverse) ++end; else --first;
        } else if (direction==join.direction && dx<=1 && dy>1) {
            origin+=increment>>1;tail=at(reverse?first:end-1);
        }
    }
    if (draw) {
        int i=first;
        do {
            const auto p=at(i);
            solid(dst,p.x,p.y,rgb);
        } while (++i<end);
    }
    join={tail,direction,aligned};
}
// 宽笔与填充按像素中心的半开扫描线覆盖，水平边不产生奇数交点。
void fill(SymbolAtlas& dst,const std::vector<HpglPoint>& points,const Rgb& rgb,bool roundOutline=false) {
    if (points.size()<3) return;
    // 26.6 顶点在半像素中心与每行相交，采用 16.16 长边增量；恰落在像素中心的右缘不重复填充。
    std::vector<std::vector<std::pair<int,int>>> crossings(dst.height);
    auto previous=points.back();
    for (const auto point:points) {
        const auto fixed=[&](double v){ return roundOutline ? int(std::floor(v*64.+.5)) : int(v*64.); };
        Point a{fixed(previous.x),fixed(previous.y)},b{fixed(point.x),fixed(point.y)};
        previous=point;
        const int winding=a.y<=b.y?1:-1;
        if (a.y>b.y) std::swap(a,b);
        if (a.y==b.y) continue;
        const int first=std::max(0,(a.y+32)>>6),last=std::min(dst.height-1,(b.y-32)>>6);
        const int step=int((b.x-a.x)*65536./(b.y-a.y));
        auto fx=32768+std::int64_t(a.x)*1024+((std::int64_t(step)*(std::int64_t(first)*65536+32768-std::int64_t(a.y)*1024))>>16);
        for (int y=first;y<=last;++y,fx+=step) crossings[y].push_back({int(fx>>16),winding});
    }
    for (int y=0;y<dst.height;++y) {
        auto& span=crossings[y];
        std::sort(span.begin(),span.end());
        int winding=0,previousX=0;
        for (auto [x,delta]:span) {
            if (winding) for (int px=std::max(0,previousX);px<std::min(dst.width,x);++px) solid(dst,px,y,rgb);
            winding+=delta; previousX=x;
        }
    }
}
// 同一条路径的中间节点使用斜角接合，首尾为平头。
void stroke(SymbolAtlas& image,const std::vector<Point>& path,int width,const Rgb& color) {
    Point last=path.front();
    Join join;
    if (width==1 && path.size()>2 && last.x==path.back().x && last.y==path.back().y)
        thin(image,path[path.size()-2],last,color,join,false);
    if (width==1) {
        for (std::size_t i=1;i<path.size();++i) {
            if (path[i].x!=last.x || path[i].y!=last.y) thin(image,last,path[i],color,join);
            last=path[i];
        }
        return;
    }
    // 按整个轮廓进行非零绕数填充；共享斜边一次量化，转折内侧经原笔尖，外侧直接连成 bevel。
    std::vector<Point> points;
    for (const auto p:path) if (points.empty() || p.x!=points.back().x || p.y!=points.back().y) points.push_back(p);
    if (points.size()<2) return;
    const bool closed=points.front().x==points.back().x && points.front().y==points.back().y;
    const auto side=[&](const std::vector<Point>& run) {
        std::vector<HpglPoint> boundary;
        Point direction{};
        for (std::size_t i=1;i<run.size();++i) {
            auto a=run[i-1], b=run[i];
            Point delta{b.x-a.x,b.y-a.y};
            const double f=width*.5/std::sqrt(double(delta.x)*delta.x+double(delta.y)*delta.y);
            const double nx=(double(a.x)+f*delta.y)-a.x, ny=(double(a.y)-f*delta.x)-a.y;
            if (direction.x*delta.y-direction.y*delta.x<0) boundary.push_back({double(a.x),double(a.y)});
            boundary.push_back({a.x+nx,a.y+ny});
            boundary.push_back({b.x+nx,b.y+ny});
            direction=delta;
        }
        if (closed) {
            const int dx=run[1].x-run[0].x,dy=run[1].y-run[0].y;
            if (direction.x*dy-direction.y*dx<0) boundary.push_back({double(run.front().x),double(run.front().y)});
            boundary.push_back(boundary.front());
        }
        return boundary;
    };
    auto outline=side(points);
    std::reverse(points.begin(),points.end());
    const auto reverse=side(points);
    outline.insert(outline.end(),reverse.begin(),reverse.end());
    // 独立线段走设备线的截断规则；多段笔迹由轮廓映射器舍入到最近 1/64 像素。
    fill(image,outline,color,points.size()>2);
}
// POT 上限与同版桌面绘制的纹理分配相同。
int power(int n) { if(n<=0 || n>4096) return 0; int s=1;while(s<n)s*=2;return s; }
}

std::shared_ptr<const SymbolAtlas> raster(const Graphic& g,float density,const AreaGraphics& resources,const SymbolAtlas& atlas) {
    SymbolAtlas source;
    if (g.atlasW && g.atlasH) {
        if (g.atlasX<0 || g.atlasY<0 || g.atlasW<=0 || g.atlasH<=0 || g.atlasX>atlas.width-g.atlasW ||
            g.atlasY>atlas.height-g.atlasH || atlas.rgba.size()!=std::size_t(atlas.width)*atlas.height*4) return {};
        source.width=g.atlasW;source.height=g.atlasH;
        source.rgba.resize(std::size_t(source.width)*source.height*4);
        for (int y=0;y<source.height;++y)
            std::memcpy(source.rgba.data()+std::size_t(y)*source.width*4,
                        atlas.rgba.data()+(std::size_t(y+g.atlasY)*atlas.width+g.atlasX)*4,std::size_t(source.width)*4);
    } else {
        const float divisor=100.f/density;
        const double w=double(g.right-g.left+g.spacing)/divisor+1.,h=double(g.bottom-g.top+g.spacing)/divisor+1.;
        if (!(w>=1 && w<4097 && h>=1 && h<4097)) return {};
        source.width=int(w);source.height=int(h);
        source.rgba.resize(std::size_t(source.width)*source.height*4);
        const double ox=1.-double(g.left)/divisor,oy=1.-double(g.top)/divisor;
        const auto pixel=[&](HpglPoint p) {
            const double sf=100./density;
            return Point{int(std::round(p.x*100.)/sf+ox),int(std::round(p.y*100.)/sf+oy)};
        };
        for (const auto& ink:g.line.ink) {
            const auto color=resources.color(ink.color);
            if (!color) continue;
            const int pen=ink.penWidth*std::max(1,int(std::floor(density/5)));
            for (const auto& path:ink.paths) {
                if (ink.kind==HpglKind::Dot) {
                    const auto p=pixel(path.front());
                    for (int y=0;y<pen;++y) for(int x=0;x<pen;++x) solid(source,p.x-pen/2+x,p.y-pen/2+y,*color);
                } else if (ink.kind==HpglKind::Stroke) {
                    std::vector<Point> points;
                    for(auto p:path) points.push_back(pixel(p));
                    stroke(source,points,pen,*color);
                } else {
                    std::vector<HpglPoint> points;
                    for(auto p:path) points.push_back({p.x*density+ox,p.y*density+oy});
                    fill(source,points,*color);
                }
            }
        }
    }
    const auto width=power(source.width),height=power(source.height);
    if (!width || !height) return {};
    auto out=std::make_shared<SymbolAtlas>();
    out->width=width;out->height=height*2;out->repeat=true;out->nearest=true;
    out->rgba.resize(std::size_t(width)*height*8);
    for (int y=0;y<source.height;++y) for(int x=0;x<source.width;++x) {
        const auto* src=source.rgba.data()+(std::size_t(y)*source.width+x)*4;
        auto* top=out->rgba.data()+(std::size_t(y)*width+x)*4;
        for (int c=0;c<3;++c) top[c]=src[3]?std::uint8_t(((src[c]*src[3]+127)/255)*255/src[3]):0;
        top[3]=src[3];
        auto* lower=out->rgba.data()+(std::size_t(y+height)*width+(x+width/2)%width)*4;
        std::memcpy(lower,top,4);
    }
    return out;
}
}
