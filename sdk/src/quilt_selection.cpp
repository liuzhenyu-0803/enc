// 固定版 Quilt::AdjustRefOnZoom、BuildExtendedChartStackAndCandidateArray 和 Compose 的海上 ENC 分支。
#include <enc/quilt_selection.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace enc::quilt {
namespace {

// 按中心栈、数据库外围候选依次追加，保留原版参考图选择所用的同尺度次序。
std::vector<Candidate> extended(const std::vector<Candidate>& nearby,int referenceScale,double denominator)
{
    std::vector<Candidate> result;
    const Candidate* closest=nullptr;
    for (const auto& c:nearby) {
        if (!c.central || c.scale/denominator<.004) continue;
        result.push_back(c);
    }
    for (const auto& c:nearby) {
        if (!c.intersects) continue;
        const double zoom=c.scale/denominator;
        if (referenceScale && !scaleAtLeast(c.scale,referenceScale) &&
            (!closest || c.scale>closest->scale)) closest=&c;
        if (c.central && zoom>=.004) continue;
        if (zoom>.2 || ((!referenceScale || scaleAtLeast(c.scale,referenceScale)) && zoom>.004))
            result.push_back(c);
    }
    if (closest && std::none_of(result.begin(),result.end(),[&](const auto& c){return c.index==closest->index;}))
        result.push_back(*closest);
    std::stable_sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.scale<b.scale;});
    return result;
}

// AdjustRefOnZoom 中的矢量分支，严格保留开区间、5% 余量以及两次补齐间隔。
int forZoom(const std::vector<Candidate>& charts,double denominator,int modifier,Selection* band=nullptr)
{
    if (charts.empty()) return -1;
    struct Range {std::int64_t min,max;};
    const auto multiplier=std::clamp(std::pow(16.,double(modifier)/5.),.2,16.);
    std::vector<Range> ranges;
    for (const auto& c:charts)
        ranges.push_back({std::int64_t(c.scale*4.*multiplier),c.scale/4});
    ranges.front().max=1;
    ranges.back().min=std::int64_t(charts.back().scale)*80;
    for (std::size_t i=0;i+1<ranges.size();++i)
        ranges[i].min=std::min(std::max(ranges[i].min,ranges[i+1].max+1),ranges[i].min*2);
    for (std::ptrdiff_t i=std::ptrdiff_t(ranges.size())-2;i>=1;--i)
        ranges[i].max=std::min(ranges[i].max,ranges[i-1].min-1);
    if (band) {
        for (const auto& range:ranges) {
            for (double boundary:{double(range.max),range.min*1.05}) {
                if (boundary<denominator) band->minDenominator=std::max(boundary,band->minDenominator);
                else band->maxDenominator=std::min(boundary,band->maxDenominator);
            }
        }
    }
    for (std::size_t i=0;i<charts.size();++i)
        if (denominator<ranges[i].min*1.05 && denominator>ranges[i].max) return charts[i].index;
    return -1;
}

int scaleOf(const std::vector<Candidate>& candidates,int index)
{
    const auto found=std::find_if(candidates.begin(),candidates.end(),[&](const auto& c){return c.index==index;});
    return found==candidates.end() ? 0 : found->scale;
}

} // namespace

// BuildChartStack 使用未扣无数据区的外环。浮点坐标在跨日期线时围绕源环展开。
CenterCoverage::CenterCoverage(const Cell& cell)
{
    for (const auto& area:cell.coverage) {
        if (area.outer.size()<3) continue;
        Outer outer{{},{180.f,90.f,-180.f,-90.f}};
        double lon=area.outer.front().lon;
        for (const auto& point:area.outer) {
            lon+=std::remainder(point.lon-lon,360.);
            const Point p{float(lon),float(point.lat)};
            auto& b=outer.bounds;
            b={std::min(b[0],p.x),std::min(b[1],p.y),std::max(b[2],p.x),std::max(b[3],p.y)};
            outer.points.push_back(p);
        }
        rings_.push_back(std::move(outer));
    }
}

// 按 chartdb.cpp 的 G_FloatPtInPolygon 判定，包括顶点重合和叉积相等的边界。
bool CenterCoverage::contains(GeoPoint point) const
{
    const auto orientation=[](Point a,Point b,Point c) {
        const double dx1=b.x-a.x, dx2=c.x-a.x, dy1=b.y-a.y,dy2=c.y-a.y;
        return dx1*dy2>dy1*dx2 ? 1 : -1;
    };
    for (const auto& ring:rings_) {
        const auto& b=ring.bounds;
        const auto lon=point.lon+360.*std::round(((double(b[0])+b[2])*.5-point.lon)/360.);
        const Point here{float(lon),float(point.lat)}, far{1.e6f,float(point.lat)};
        if (here.x<b[0] || here.x>b[2] || here.y<b[1] || here.y>b[3]) continue;
        bool hit=false;
        auto a=ring.points.back();
        for (const auto p:ring.points) {
            if (p.x==here.x && p.y==here.y) return true;
            if (orientation(here,far,a)*orientation(here,far,p)<=0 &&
                orientation(a,p,here)*orientation(a,p,far)<=0) hit=!hit;
            a=p;
        }
        if (hit) return true;
    }
    return false;
}

bool scaleAtLeast(int scale,int reference)
{
    const int rounding=scale>=1000 ? int(5*std::pow(10.,std::log10(scale)-2.)) : 0;
    return std::int64_t(scale)+rounding>=reference;
}

Selection select(const std::vector<Candidate>& nearby,const State& previous,double denominator,double pixelsPerWorld,int modifier)
{
    Selection result;
    auto& next=result.next;
    next.reference=previous.reference;
    next.lost=previous.lost;
    next.pixelsPerWorld=pixelsPerWorld;
    int scale=scaleOf(previous.extended,previous.reference);
    if (!scale) scale=scaleOf(nearby,next.reference);
    auto current=extended(nearby,scale,denominator);
    // 地图 SDK 可从任意宿主相机起步，首帧用同一个缩放区间选择图幅。
    const bool zoom=previous.pixelsPerWorld<=0 || std::abs(pixelsPerWorld/previous.pixelsPerWorld-1.)>1e-8;
    if (zoom) {
        next.lost=-1;
        const auto& source=previous.extended.empty() ? current : previous.extended;
        const int proposed=forZoom(source,denominator,modifier);
        const int picked=scaleOf(source,proposed);
        if (picked && (!scale || pixelsPerWorld<=previous.pixelsPerWorld || picked<=scale)) {
            next.reference=proposed;
            scale=picked;
            current=extended(nearby,scale,denominator);
        }
    }
    result.allocationScale=scale;
    if (!scaleOf(current,next.reference) && !current.empty()) {
        next.lost=next.reference;
        const auto chosen=std::find_if(current.begin(),current.end(),[&](const auto& c){return scaleAtLeast(c.scale,scale);});
        next.reference=chosen==current.end() ? current.back().index : chosen->index;
        current=extended(nearby,scaleOf(current,next.reference),denominator);
    }
    if (next.lost>=0 && next.lost!=next.reference && scaleOf(current,next.lost)) {
        next.reference=next.lost;
        next.lost=-1;
        current=extended(nearby,scaleOf(current,next.reference),denominator);
    }
    if (!result.allocationScale) result.allocationScale=scaleOf(current,next.reference);

    // wxSortedArray 将同比例候选插在已有记录之前。前者在重叠处优先。
    for (auto first=current.begin();first!=current.end();) {
        const auto end=std::find_if(first,current.end(),[&](const auto& c){return c.scale!=first->scale;});
        for (auto it=end;it!=first;) result.order.push_back((--it)->index);
        first=end;
    }
    // 如果原参考尺度没有一个真正相交的图，Compose 选相交图中最粗尺度的一组。
    const auto eligible=std::any_of(current.begin(),current.end(),[&](const auto& c) {
        return c.intersects && (c.index==next.reference || scaleAtLeast(c.scale,result.allocationScale));
    });
    if (!eligible) {
        const auto last=std::find_if(current.rbegin(),current.rend(),[](const auto& c){return c.intersects;});
        if (last!=current.rend()) result.allocationScale=last->scale;
    }
    forZoom(current,denominator,modifier,&result);
    next.extended=std::move(current);
    return result;
}

} // namespace enc::quilt
