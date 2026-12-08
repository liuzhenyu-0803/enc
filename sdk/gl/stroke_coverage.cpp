// 扫描物理像素中心，按奇偶规则排出各行有效区间，适用于拼图和 CATCOV 孔洞。
#include "stroke_coverage.h"
#include "frame_profile.h"
#include "chart_geometry.h"
#include <limits>
namespace enc::gl {
std::shared_ptr<const SymbolAtlas> exteriorCoverage(const std::shared_ptr<const SymbolAtlas>& own,
                                                   const std::shared_ptr<const SymbolAtlas>& all) {
    if (!own || !all) return own;
    if (own->clipRectangle && own->clipRectangle==all->clipRectangle) return {};
    auto output=std::make_shared<SymbolAtlas>();
    output->width=own->width;output->height=own->height;output->nearest=true;
    output->rgba.resize(std::size_t(output->width)*output->height*4);
    // 先把所有海图以外设为可见，再加入本单元。矩形按连续内存行处理。
    const int w=output->width;
    const auto rectangle=[&](const std::array<int,4>& r,std::uint8_t value) {
        for (int y=r[1];y<r[1]+r[3];++y) {
            auto begin=output->rgba.begin()+4*(std::size_t(y)*w+r[0]);
            std::fill_n(begin,4*std::size_t(r[2]),value);
        }
    };
    if (all->clipRectangle) {
        std::fill(output->rgba.begin(),output->rgba.end(),255);
        rectangle(*all->clipRectangle,0);
    } else {
        for (std::size_t i=3;i<output->rgba.size();i+=4)
            output->rgba[i]=all->rgba[i] ? 0 : 255;
    }
    if (own->clipRectangle) rectangle(*own->clipRectangle,255);
    else for (std::size_t i=3;i<output->rgba.size();i+=4) output->rgba[i]|=own->rgba[i];
    bool full=true;
    for (std::size_t i=3;i<output->rgba.size();i+=4)
        if (!output->rgba[i]) {full=false;break;}
    return full ? nullptr : output;
}
bool coveragePixel(const std::shared_ptr<const SymbolAtlas>& image,double x,double y,const ChartBaseView& view) {
    if (x<0 || y<0 || x>=view.width || y>=view.height) return false;
    if (!image) return true;
    if (image->clipRectangle) {
        const auto& r=*image->clipRectangle;
        return x>=r[0] && x<r[0]+r[2] && y>=r[1] && y<r[1]+r[3];
    }
    return image->rgba[(std::size_t(y)*image->width+std::size_t(x))*4+3]!=0;
}
StrokeCoverage::StrokeCoverage(const Cell& cell) {
    double reference=.5;
    for (const auto& area:cell.coverage) if (!area.outer.empty()) {reference=.5+area.outer[0].lon/360.;break;}
    auto shape=geo::coverageOf(cell,reference);
    if (shape->IsEmpty()) return;
    OGREnvelope bounds;
    shape->getEnvelope(&bounds);
    west_=bounds.MinX;east_=bounds.MaxX;
    const auto add=[&](const OGRLinearRing& ring) {
        for (int i=1;i<ring.getNumPoints();++i) {
            const double y1=ring.getY(i-1),y2=ring.getY(i);
            if (y1!=y2) edges_.push_back({ring.getX(i-1),y1,ring.getX(i),y2});
        }
    };
    geo::eachGeometry(*shape,wkbPolygon,[&](const OGRGeometry& g) {
        const auto& p=*g.toPolygon();
        add(*p.getExteriorRing());
        for (int i=0;i<p.getNumInteriorRings();++i) add(*p.getInteriorRing(i));
    });
}

std::shared_ptr<const SymbolAtlas> StrokeCoverage::texture(const ChartBaseView& v) const {
    profile::Timer maskTimer(profile::Mask);
    const int w=int(v.width),h=int(v.height);
    std::vector<std::vector<double>> cuts(h);
    const auto first=std::ceil(v.centerX-w*.5/v.worldPixels-east_);
    const auto last=std::floor(v.centerX+w*.5/v.worldPixels-west_);
    for (const auto& seg:edges_) {
        const auto a=h*.5+(seg.y1-v.centerY)*v.worldPixels,b=h*.5+(seg.y2-v.centerY)*v.worldPixels;
        const int top=int(std::clamp(std::ceil(std::min(a,b)-.5),0.,double(h)));
        const int end=int(std::clamp(std::ceil(std::max(a,b)-.5),0.,double(h)));
        if (top==end) continue;
        for (double copy=first;copy<=last;++copy) {
            const double x=w*.5+(seg.x1+copy-v.centerX)*v.worldPixels;
            const double slope=(seg.x2-seg.x1)*v.worldPixels/(b-a);
            for (int y=top;y<end;++y) cuts[y].push_back(x+(y+.5-a)*slope);
        }
    }
    auto atlas=std::make_shared<SymbolAtlas>();
    atlas->width=w;atlas->height=h;atlas->nearest=true;
    std::size_t covered=0;
    for (auto& row:cuts) {
        std::sort(row.begin(),row.end());
        for (std::size_t i=1;i<row.size();i+=2) {
            row[i-1]=std::clamp(std::ceil(row[i-1]-.5),0.,double(w));
            row[i]=std::clamp(std::ceil(row[i]-.5),0.,double(w));
            covered+=std::size_t(row[i]-row[i-1]);
        }
    }
    if (covered==std::size_t(w)*h) return {};
    int left=w,right=0,top=h,bottom=0;
    for (int y=0;y<h;++y) for (std::size_t i=1;i<cuts[y].size();i+=2) {
        const int a=int(cuts[y][i-1]),b=int(cuts[y][i]);
        if (a==b) continue;
        left=std::min(left,a);right=std::max(right,b);top=std::min(top,y);bottom=y+1;
    }
    if (!covered || covered==std::size_t(right-left)*(bottom-top)) {
        atlas->clipRectangle=covered ? std::array<int,4>{left,top,right-left,bottom-top} : std::array<int,4>{};
        return atlas;
    }
    atlas->rgba.resize(std::size_t(w)*h*4,0);
    for (int y=0;y<h;++y) {
        auto it=atlas->rgba.begin()+std::size_t(y)*w*4;
        for (std::size_t i=1;i<cuts[y].size();i+=2)
            std::fill(it+4*int(cuts[y][i-1]),it+4*int(cuts[y][i]),255);
    }
    return atlas;
}
}
