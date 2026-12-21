// 合成格网回归。搜索、抽稀和净距校验均不依赖海图文件、GDAL 或 Qt。
#include "../sdk/src/planning_grid.h"

#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace enc::nav;
using namespace enc::nav::detail;

// 在 Release 测试中也检查每一项条件。
void require(bool condition,const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

// 先设置整幅已知可行水域，再按用例添加障碍。
PlanningGrid water(int width,int height,double step=1.)
{
    PlanningGrid grid;
    grid.width=width;
    grid.height=height;
    grid.step=step;
    grid.cells.assign(std::size_t(width)*height,WaterCell::Water);
    return grid;
}

// 两点逐值相等，禁止原地吸附到格心。
bool same(GridPoint a,GridPoint b)
{
    return a.x==b.x && a.y==b.y;
}

// 线段上到整块方格的距离为凸函数，用独立的一维最小化检查抽稀后每段的实际净距。
double distanceToSquare(GridPoint a,GridPoint b,int x,int y)
{
    const auto at=[&](double t) {
        const double dx=std::abs(a.x+(b.x-a.x)*t-x);
        const double dy=std::abs(a.y+(b.y-a.y)*t-y);
        return std::hypot(std::max(0.,dx-.5),std::max(0.,dy-.5));
    };
    double left=0,right=1;
    for (int n=0;n<70;++n) {
        const double d=(right-left)/3;
        if (at(left+d)<at(right-d)) right-=d;
        else left+=d;
    }
    return std::min({at(0.),at(1.),at((left+right)*.5)});
}

// 同时校验原始浮点端点、整段与所有障碍物及窗口边缘的距离。
void verify(const PlanningGrid& g,const GridPath& route,GridPoint a,GridPoint b,double radius)
{
    require(route.status==PlanStatus::Ready && route.points.size()>=2,"有效路径未找到");
    require(same(route.points.front(),a) && same(route.points.back(),b),"首尾被移动");
    for (std::size_t k=0;k<route.points.size();++k) {
        const auto p=route.points[k];
        require(g.step*std::min({p.x+.5,p.y+.5,g.width-.5-p.x,g.height-.5-p.y})>radius,
                "航段靠近窗口边缘");
        if (k==0) continue;
        const auto q=route.points[k-1];
        require(!same(p,q),"重复转向点");
        for (int y=0;y<g.height;++y)
            for (int x=0;x<g.width;++x)
                if (g.cells[y*g.width+x]!=WaterCell::Water)
                    require(g.step*distanceToSquare(q,p,x,y)>radius,"航段切入阻塞方格或其净距范围");
    }
}

// 每一种失败都应有提示，且不得留下可误用的半条路线。
void failed(const GridPath& result,PlanStatus status)
{
    require(result.status==status && result.points.empty() && !result.message.empty(),"失败状态或输出错误");
}

// 非整数端点、同格连接和水平垂直方向都应可还原为单一航段。
void openWater()
{
    const auto g=water(82,56,2.);
    const GridPoint a{10.5,9.12};
    for (auto b : {GridPoint{68.31,40.9},GridPoint{10.61,9.18},GridPoint{10.5,41.},
                   GridPoint{70.,9.12}}) {
        const auto route=searchGrid(g,a,b,4.,{});
        verify(g,route,a,b,4.);
        require(route.points.size()==2,"开阔水域留有多余转向点");
    }
}

// 通过已知的最窄间隙，同时验证单侧距离按米换算，接触边缘即拒绝。
void channel()
{
    auto g=water(33,33,4.);
    const GridPoint a{5,16},b{27,16};
    for (int y=0;y<g.height;++y)
        if (y<14 || y>18) g.cells[y*g.width+16]=WaterCell::Shallow;
    verify(g,searchGrid(g,a,b,7.99,{}),a,b,7.99);
    failed(searchGrid(g,a,b,8.,{}),PlanStatus::NoPath);
    g.cells[16*g.width+16]=WaterCell::Unknown;
    failed(searchGrid(g,a,b,7.99,{}),PlanStatus::NoPath);
}

// 加权搜索的检查带同样不能越过无图、浅水或受限格。待核实区间旁的硬障碍仍按实际原因报告。
void weightedClearance()
{
    auto g=water(41,41);
    const GridPoint start{6,20},end{34,20};
    const auto search=[&] {return searchGrid(g,start,end,2.,{},DepthPolicy::AllowUncertain);};
    g.cells[20*g.width+6]=WaterCell::UncertainDepth;
    require(search().status==PlanStatus::Ready,"待核实起点无法参与加权搜索");
    for (auto cell:{WaterCell::Land,WaterCell::Restricted,WaterCell::Hazard,WaterCell::Shallow,WaterCell::Unknown}) {
        g.cells[23*g.width+6]=cell;
        failed(search(),cell==WaterCell::Unknown?PlanStatus::NoData:PlanStatus::BlockedPoint);
    }
    g.cells[23*g.width+6]=WaterCell::Water;
    for (int x=8;x<=29;++x) g.cells[23*g.width+x]=WaterCell::UncertainDepth;
    require(search().points.size()>2,"只有预留带触及待核实区间时未优先避开");
}

// 两个阻塞区的角点接触时，不得从剩余的对角格之间挤过去。
void diagonalTrap()
{
    auto g=water(31,31);
    for (int y=0;y<=13;++y) g.cells[y*g.width+17]=WaterCell::Hazard;
    for (int y=16;y<g.height;++y) g.cells[y*g.width+14]=WaterCell::Land;
    failed(searchGrid(g,{5,5},{25,25},.1,{}),PlanStatus::NoPath);
    g.cells[16*g.width+14]=WaterCell::Water;
    verify(g,searchGrid(g,{5,5},{25,25},.1,{}),{5,5},{25,25},.1);
}

// 保留欧氏对角距离，排除按方形或曼哈顿距离将净距过度放大或缩小的实现。
void radialClearance()
{
    auto g=water(21,21,10.);
    g.cells[4*g.width+4]=WaterCell::Restricted;
    verify(g,searchGrid(g,{6,6},{14,14},14.14,{}),{6,6},{14,14},14.14);
    failed(searchGrid(g,{6,6},{14,14},14.15,{}),PlanStatus::BlockedPoint);
}

// 连续绕行未知、陆地和障碍，抽稀后的每一段均应满足约束，重复搜索结果一致。
void detour()
{
    auto g=water(73,39,5.);
    for (int y=0;y<g.height;++y) {
        if (y<=23) {
            g.cells[y*g.width+18]=WaterCell::Unknown;
            g.cells[y*g.width+54]=WaterCell::Land;
        }
        if (y>=14) g.cells[y*g.width+36]=WaterCell::Hazard;
    }
    const GridPoint a{6.499,15.09},b{64.47,18.5};
    const auto r=searchGrid(g,a,b,7.1,{});
    verify(g,r,a,b,7.1);
    const auto repeat=searchGrid(g,a,b,7.1,{});
    require(r.points.size()>3 && r.points.size()<20,"转向点过多或绕航点丢失");
    require(std::equal(r.points.begin(),r.points.end(),repeat.points.begin(),repeat.points.end(),same),
            "相同输入输出不一致");
    verify(g,searchGrid(g,b,a,7.1,{}),b,a,7.1);
}

// 直线净距足够但略靠岸。首轮保留绕行，第二轮只在长度和代价均允许时删点。
void shortLegs()
{
    auto g=water(41,41,10.);
    const GridPoint a{10,20},b{30,20};
    g.cells[22*g.width+20]=WaterCell::Land;
    const auto run=[&](ShortLegOptions settings) {
        return searchGrid(g,a,b,1.,{},DepthPolicy::RequireVerified,settings);
    };
    const auto original=run({0.}),merged=run({}),strict=run({460.,.03});
    verify(g,original,a,b,1.);
    verify(g,merged,a,b,1.);
    verify(g,strict,a,b,1.);
    require(original.points.size()>2 && merged.points.size()==2,"第二轮没有合并靠岸短航段");
    require(strict.points.size()>2,"忽略了捷径相对原始格网轨迹的代价增幅");
    double shortest=std::numeric_limits<double>::infinity();
    for (std::size_t i=1;i<original.points.size();++i) {
        const auto p=original.points[i-1],q=original.points[i];
        shortest=std::min(shortest,std::hypot(q.x-p.x,q.y-p.y)*g.step);
    }
    const auto boundary=run({shortest});
    require(std::equal(original.points.begin(),original.points.end(),boundary.points.begin(),boundary.points.end(),same),
            "米制阈值等于最短航段时不应触发合并");
    // 关闭第二轮时的最后一次取消检查，在启用后落于第二轮入口。再多一次则是首次取出短航段。
    int polls=0;
    searchGrid(g,a,b,1.,[&]{++polls;return false;},DepthPolicy::RequireVerified,{0.});
    failed(searchGrid(g,a,b,1.,[&]{return --polls<0;}),PlanStatus::Cancelled);
    g.cells[21*g.width+20]=WaterCell::Restricted;
    const auto detour=run({10000.});
    verify(g,detour,a,b,1.);
    require(detour.points.size()>2,"短航段合并越过了检查带");
    failed(run({-1.}),PlanStatus::InvalidInput);
    failed(run({std::numeric_limits<double>::quiet_NaN()}),PlanStatus::InvalidInput);
    failed(run({460.,.26}),PlanStatus::InvalidInput);
    failed(run({460.,std::numeric_limits<double>::quiet_NaN()}),PlanStatus::InvalidInput);
}

// 端点压岸、检查带缺图、窗口外缘、输入和资源限制的诊断必须分开。
void failures()
{
    auto g=water(41,41);
    g.cells[25*g.width+28]=WaterCell::Unknown;
    g.cells[9*g.width+7]=WaterCell::Land;
    failed(searchGrid(g,{7,9},{23,25},1.,{}),PlanStatus::BlockedPoint);
    failed(searchGrid(g,{9,9},{23,25},1.,{}),PlanStatus::BlockedPoint);
    failed(searchGrid(g,{8,17},{28,25},1.,{}),PlanStatus::NoData);
    failed(searchGrid(g,{8,17},{26,25},1.,{}),PlanStatus::NoData);
    failed(searchGrid(g,{1,17},{22,25},1.,{}),PlanStatus::Limit);
    failed(searchGrid(g,{1,17},{22,25},-1.,{}),PlanStatus::InvalidInput);
    failed(searchGrid(g,{1,17},{22,std::numeric_limits<double>::quiet_NaN()},1.,{}),PlanStatus::InvalidInput);
    failed(searchGrid(water(2001,1000),{8,17},{22,25},1.,{}),PlanStatus::Limit);
}

// 请求在建图前、距离变换中和搜索队列展开后抵达，均要立即停止并清空结果。
void cancellation()
{
    auto g=water(201,201);
    for (int y=0;y<g.height;++y) g.cells[y*g.width+100]=WaterCell::Land;
    for (int limit : {0,8,420}) {
        int calls=0;
        failed(searchGrid(g,{20,25},{174,162},3.,[&]{return ++calls>limit;}),PlanStatus::Cancelled);
    }
}
} // namespace

// 单独运行核心搜索测试，无需窗口及真实图幅。
int main()
{
    try {
        openWater();
        channel();
        weightedClearance();
        diagonalTrap();
        radialClearance();
        detour();
        shortLegs();
        failures();
        cancellation();
    } catch (const std::exception& e) {
        std::cerr<<e.what()<<std::endl;
        return 1;
    }
    return 0;
}
