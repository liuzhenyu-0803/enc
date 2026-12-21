// 离线绕航搜索。格网只产生候选，航程交还上层按原始图幅独立复查。
#include "planning_grid.h"

#include <algorithm>
#include <limits>
#include <queue>
#include <tuple>

namespace enc::nav::detail {
namespace {
constexpr double infinity=std::numeric_limits<double>::infinity();
constexpr double diagonal=1.4142135623730951;

// 格心在整数坐标，每一格从格心向外延伸半格。
int indexOf(const PlanningGrid& g,GridPoint p)
{
    return int(std::floor(p.y+.5))*g.width+int(std::floor(p.x+.5));
}

// 在列上建立抛物线下包络，线性时间计算 min_j(base[j] + (y-j)²)。
// site 保存仍能给出最小值的行，begin 保存每一行开始占优的纵坐标。
void transformColumn(const std::vector<double>& base,std::vector<int>& site,
                     std::vector<double>& begin,float* column,int stride,double radius)
{
    int last=0;
    site[0]=0;
    begin[0]=-infinity;
    const int height=int(base.size());
    for (int y=1;y<height;++y) {
        double cross;
        for (;;) {
            const int j=site[last];
            cross=.5*(y+j+(base[y]-base[j])/(y-j));
            if (cross>begin[last]) break;
            --last;
        }
        ++last;
        site[last]=y;
        begin[last]=cross;
    }
    // 净距足够后仍给近岸格加软代价，宽阔水面恢复单位航程代价。
    const double buffer=std::max(3.,.6*radius);
    int active=0;
    for (int y=0;y<height;++y) {
        while (active<last && begin[active+1]<=y) ++active;
        const int j=site[active];
        const double dy=y-j;
        const double gap=std::sqrt(base[j]+dy*dy)-radius;
        const double nearFraction=std::max(0.,1.-gap/buffer);
        column[y*stride]=gap<=0 ? 0.f : float(1.+nearFraction*nearFraction);
    }
}

// 两个单位方格的最短距离是 hypot(max(|dx|-1,0),max(|dy|-1,0))。
// 横向双扫扣除两侧半格，纵向取相邻三行最小值再做距离变换。窗口外视为未知。
// 由此，任意一段只要经过的整格代价都非零，就不会在格心之间切入检查带。
bool buildCosts(const PlanningGrid& g,double radius,const CancelCheck& cancelled,std::vector<float>& cost,
                DepthPolicy policy)
{
    const int w=g.width,h=g.height;
    const auto blocked=[policy](WaterCell cell) {
        return cell!=WaterCell::Water &&
               !(policy==DepthPolicy::AllowUncertain && cell==WaterCell::UncertainDepth);
    };
    for (int y=0;y<h;++y) {
        if (cancelled && cancelled()) return false;
        const int row=y*w;
        int left=-1,right=w;
        for (int x=0;x<w;++x) {
            if (blocked(g.cells[row+x])) left=x;
            cost[row+x]=float(std::max(0,x-left-1));
        }
        for (int x=w-1;x>=0;--x) {
            if (blocked(g.cells[row+x])) right=x;
            cost[row+x]=std::min(cost[row+x],float(std::max(0,right-x-1)));
        }
    }
    std::vector<double> base(h),begin(h);
    std::vector<int> site(h);
    for (int x=0;x<w;++x) {
        if (cancelled && cancelled()) return false;
        for (int y=1;y<h-1;++y) {
            const int i=y*w+x;
            const double d=std::min({cost[i-w],cost[i],cost[i+w]});
            base[y]=d*d;
        }
        // 首末行与窗口外相接，base 保持为零。
        transformColumn(base,site,begin,cost.data()+x,w,radius);
    }
    return true;
}

// 记录不可用端点的实际原因，避免把缺图提示为地物阻挡。
GridPath pointFailure(const PlanningGrid& g,int i,double radius,DepthPolicy policy)
{
    const int x=i%g.width,y=i/g.width;
    switch (g.cells[i]) {
    case WaterCell::Unknown: return {PlanStatus::NoData,{},"附近网格缺少海图覆盖或有效水深"};
    case WaterCell::UncertainDepth:
        if (policy!=DepthPolicy::AllowUncertain)
            return {PlanStatus::NoData,{},"附近网格含水深待核实的区域"};
        break;
    case WaterCell::Land: return {PlanStatus::BlockedPoint,{},"所在网格与陆地相交，请核对位置"};
    case WaterCell::Shallow: return {PlanStatus::BlockedPoint,{},"附近网格触及浅水区或浅测点"};
    case WaterCell::Hazard: return {PlanStatus::BlockedPoint,{},"所在网格有水下障碍物"};
    case WaterCell::Restricted: return {PlanStatus::BlockedPoint,{},"所在网格触及受限范围，需核对附近图元"};
    case WaterCell::Water: break;
    }
    if (std::min({x,y,g.width-1-x,g.height-1-y})<=radius)
        return {PlanStatus::Limit,{},"的检查带超出当前搜索范围"};
    const int reach=int(radius)+1;
    for (int row=y-reach;row<=y+reach;++row) {
        for (int col=x-reach;col<=x+reach;++col) {
            const auto cell=g.cells[row*g.width+col];
            if ((cell==WaterCell::Unknown ||
                 (policy!=DepthPolicy::AllowUncertain && cell==WaterCell::UncertainDepth)) &&
                std::hypot(std::max(0,std::abs(col-x)-1),std::max(0,std::abs(row-y)-1))<=radius)
                return {PlanStatus::NoData,{},"附近网格无法确认整条检查带的覆盖或水深"};
        }
    }
    return {PlanStatus::BlockedPoint,{},"附近无法留足单侧距离，请核对位置及周边水深"};
}

// 估值相同时优先接近目标，再按格号打破平局，确保两次相同的输入得到同一候选。
struct Visit {
    double estimate,spent;
    int id;
    // priority_queue 默认大值优先，反向比较估值。
    bool operator<(const Visit& b) const
    {
        if (estimate!=b.estimate) return estimate>b.estimate;
        if (spent!=b.spent) return spent<b.spent;
        return id>b.id;
    }
};

// 八邻域的最短无障碍格距。实际每格代价至少为 1，此估计不会高估。
double lowerBound(int w,int id,int goal)
{
    const int dx=std::abs(id%w-goal%w),dy=std::abs(id/w-goal/w);
    return std::max(dx,dy)+(diagonal-1)*std::min(dx,dy);
}

// 每格最多展开一次。首尾格心只是索引，输出时用用户的精确端点替代。
bool tracePath(int w,const std::vector<float>& cost,GridPoint a,GridPoint b,int first,int last,
               const CancelCheck& cancelled,std::vector<GridPoint>& path)
{
    std::priority_queue<Visit> queue;
    std::vector<double> best(cost.size(),infinity);
    std::vector<int> parent(cost.size(),-1);
    queue.push({lowerBound(w,first,last),0.,first});
    best[first]=0;
    std::size_t pops=0;
    while (!queue.empty()) {
        if (++pops%512==0 && cancelled && cancelled()) return false;
        const Visit v=queue.top();
        queue.pop();
        const int i=v.id;
        if (v.spent!=best[i]) continue;
        if (i==last) {
            path.push_back(b);
            for (int j=parent[i];j>=0 && j!=first;j=parent[j])
                path.push_back({double(j%w),double(j/w)});
            path.push_back(a);
            std::reverse(path.begin(),path.end());
            break;
        }
        best[i]=-1; // 关闭格，旧队列项在出队时丢弃。
        // 外圈整格的净距为零，永远不会入队，故下列相邻索引始终有效。
        for (int dy=-w;dy<=w;dy+=w) {
            for (int dx=-1;dx<=1;++dx) {
                const int j=i+dx+dy;
                if (best[j]<0 || !cost[j]) continue;
                if (dx && dy && (!cost[i+dx] || !cost[i+dy])) continue;
                const double step=(dx && dy ? diagonal : 1.);
                const double spent=v.spent+step*.5*(double(cost[i])+cost[j]);
                if (spent>=best[j]) continue;
                best[j]=spent;
                parent[j]=i;
                queue.push({spent+lowerBound(w,j,last),spent,j});
            }
        }
    }
    return true;
}

// 按穿过网格边的先后逐格积分。精确穿过角点时，同时验证两个正交邻格。
// 经过阻塞格的捷径即使很短也不允许用于简化。
double lineCost(const PlanningGrid& g,const std::vector<float>& cost,GridPoint a,GridPoint b)
{
    const int w=g.width,first=indexOf(g,a),last=indexOf(g,b);
    int x=first%w,y=first/w;
    const int tx=last%w,ty=last/w;
    const int sx=x<tx ? 1 : -1,sy=y<ty ? 1 : -1;
    const double dx=b.x-a.x,dy=b.y-a.y;
    double total=0,previous=0;
    while (x!=tx || y!=ty) {
        const int i=y*w+x;
        if (!cost[i]) return infinity;
        const double edgeX=x==tx ? infinity : (x+sx*.5-a.x)/dx;
        const double edgeY=y==ty ? infinity : (y+sy*.5-a.y)/dy;
        const double next=std::min(edgeX,edgeY);
        total+=(next-previous)*cost[i];
        previous=next;
        if (std::abs(edgeX-edgeY)<1e-12) {
            if (!cost[i+sx] || !cost[i+sy*w]) return infinity;
            x+=sx;
            y+=sy;
        } else if (edgeX<edgeY) x+=sx;
        else y+=sy;
    }
    return (total+(1.-previous)*cost[last])*std::hypot(dx,dy);
}

// 用首轮保留点在原轨迹中的下标计算代价，连续删点也不能逐次放宽预算。
// 优先处理最短航段，两端都能尝试时先试靠起点的一端。窗口首尾永远不入队。
bool mergeShortLegs(const PlanningGrid& g,const std::vector<float>& cost,const std::vector<GridPoint>& path,
                    const std::vector<double>& prefix,std::vector<std::size_t>& keep,
                    ShortLegOptions options,const CancelCheck& cancelled)
{
    if (options.preferredMeters==0 || keep.size()<3) return true;
    const auto count=keep.size();
    // 邻接下标只在删除时改变，队列里的旧邻居组合可直接跳过。
    struct Neighbours { std::size_t prev,next; };
    std::vector<Neighbours> links(count);
    using Turn=std::tuple<double,std::size_t,std::size_t,std::size_t>;
    std::priority_queue<Turn,std::vector<Turn>,std::greater<Turn>> queue;
    const auto length=[&](std::size_t i,std::size_t j) {
        const auto a=path[keep[i]],b=path[keep[j]];
        return std::hypot(a.x-b.x,a.y-b.y)*g.step;
    };
    const auto offer=[&](std::size_t i) {
        if (i==0 || i+1==count) return;
        const auto [a,b]=links[i];
        const double shortest=std::min(length(a,i),length(i,b));
        if (shortest<options.preferredMeters) queue.emplace(shortest,i,a,b);
    };
    for (std::size_t i=0;i<count;++i) {
        if (i%512==0 && cancelled && cancelled()) return false;
        links[i]={i?i-1:0,i+1};
        offer(i);
    }
    while (!queue.empty()) {
        if (cancelled && cancelled()) return false;
        const auto [meters,i,a,b]=queue.top();
        queue.pop();
        if (links[i].prev!=a || links[i].next!=b) continue;
        const auto first=keep[a],last=keep[b];
        const double direct=lineCost(g,cost,path[first],path[last]);
        const double original=prefix[last]-prefix[first];
        if (!std::isfinite(direct) || !std::isfinite(original) || direct>original*(1.+options.maxExtraCost)) continue;
        links[a].next=b;
        links[b].prev=a;
        links[i]={i,i};
        // 两侧的直连条件改变，之前未能删除的邻点也可以重新判断。
        offer(a);
        offer(b);
    }
    std::size_t out=0;
    for (std::size_t i=0;i<count;i=links[i].next) keep[out++]=keep[i];
    keep.resize(out);
    return true;
}

// 在原轨迹上倍增试探，再在最后一次成功与失败之间二分，避免蛇形通路反复全程回扫。
// 与原轨迹的加权代价相比只容许少量增加，防止用近岸长直线抹掉避让余量。
bool simplify(const PlanningGrid& g,const std::vector<float>& cost,const std::vector<GridPoint>& path,
              const CancelCheck& cancelled,ShortLegOptions shortLegs,std::vector<GridPoint>& result)
{
    std::vector<double> prefix(path.size());
    for (std::size_t i=1;i<path.size();++i) {
        if (i%512==0 && cancelled && cancelled()) return false;
        prefix[i]=prefix[i-1]+lineCost(g,cost,path[i-1],path[i]);
    }
    std::vector<std::size_t> keep{0};
    const std::size_t end=path.size()-1;
    for (std::size_t i=0;i<end;) {
        if (cancelled && cancelled()) return false;
        std::size_t good=i+1,bad=end+1;
        while (good+1<bad) {
            const auto probe=bad>end ? std::min(end,i+2*(good-i)) : (good+bad)/2;
            if (lineCost(g,cost,path[i],path[probe])<=1.03*(prefix[probe]-prefix[i])) good=probe;
            else bad=probe;
        }
        keep.push_back(good);
        i=good;
    }
    if (!mergeShortLegs(g,cost,path,prefix,keep,shortLegs,cancelled)) return false;
    result.reserve(keep.size());
    for (const auto index:keep) result.push_back(path[index]);
    return true;
}
} // namespace

// 搜索上界属于格网预算。取消、无解或端点不可用时严格清空候选。
GridPath searchGrid(const PlanningGrid& g,GridPoint start,GridPoint end,double clearanceMeters,
                    const CancelCheck& cancelled,DepthPolicy policy,ShortLegOptions shortLegs)
{
    const GridPath aborted{PlanStatus::Cancelled,{},"已取消规划"};
    if (cancelled && cancelled()) return aborted;
    if (!shortLegs.valid()) return {PlanStatus::InvalidInput,{},"短航段简化参数无效"};
    const auto inside=[&](GridPoint p) {
        return p.x>=-.5 && p.y>=-.5 && p.x<g.width-.5 && p.y<g.height-.5;
    };
    if (g.width<=0 || g.height<=0 || !std::isfinite(g.step) || g.step<=0 ||
        !std::isfinite(clearanceMeters) || clearanceMeters<0 ||
        !inside(start) || !inside(end) || std::size_t(g.width)*g.height!=g.cells.size())
        return {PlanStatus::InvalidInput,{},"搜索格网、端点或单侧距离无效"};
    if (g.cells.size()>2000000)
        return {PlanStatus::Limit,{},"搜索格网超出预算，请增加途经点分段规划"};

    const double radius=clearanceMeters/g.step;
    std::vector<float> cost(g.cells.size());
    if (!buildCosts(g,radius,cancelled,cost,policy)) return aborted;
    if (policy==DepthPolicy::AllowUncertain) {
        // 两次净距计算的差集包含船舷和预留带触及待核实水深的格子。
        // 保留邻岸代价及所有硬障碍。搜索和转向点简化共用加权后的代价。
        constexpr float reviewWeight=8.f;
        std::vector<float> strict(cost.size());
        if (!buildCosts(g,radius,cancelled,strict,DepthPolicy::RequireVerified)) return aborted;
        for (std::size_t i=0;i<cost.size();++i)
            if (!strict[i]) cost[i]*=reviewWeight;
    }
    const int first=indexOf(g,start),last=indexOf(g,end);
    if (!cost[first] || !cost[last]) {
        const bool atStart=!cost[first];
        auto failure=pointFailure(g,atStart?first:last,radius,policy);
        failure.endpoint=atStart?0:1;
        return failure;
    }
    std::vector<GridPoint> path,result;
    if (!tracePath(g.width,cost,start,end,first,last,cancelled,path)) return aborted;
    if (cancelled && cancelled()) return aborted;
    if (path.empty())
        return {PlanStatus::NoPath,{},"搜索范围内未找到符合通行条件的航线"};
    if (!simplify(g,cost,path,cancelled,shortLegs,result) || (cancelled && cancelled())) return aborted;
    return {PlanStatus::Ready,std::move(result),{}};
}
} // namespace enc::nav::detail
