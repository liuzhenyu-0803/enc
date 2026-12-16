// 使用内存图幅逐项核对航线检查结果，不需要 Qt 窗口和本地海图目录。
#include "../sdk/src/route_check_internal.h"
#include <enc/navigation.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace enc;
using namespace enc::nav;
constexpr RiskOptions center{2,.5,0};
constexpr RiskOptions corridor{2,.5,20};
constexpr double degree=111195.080233533;

// 在 Release 下保留断言。
void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

// 用赤道附近的米制造景，单独覆盖跨日期线和高纬航段。
GeoPoint at(double x, double y=0) { return {x/degree,y/degree}; }

// 构造保留孔洞的面外环。
Polygon box(double west, double east, double south=-100, double north=100)
{
    return {{at(west,south),at(east,south),at(east,north),at(west,north)},{}};
}

// 每次测试使用独立的单元摘要。
Cell makeCell(std::string id, int scale=10000)
{
    Cell cell;
    cell.id=std::move(id);
    cell.scale=scale;
    cell.coverage={box(-100,1100)};
    return cell;
}

// 向样本写入带源记录号的陆地或水深区。
void addArea(DayChart& chart, DayObject object, Polygon polygon, std::optional<double> depth={})
{
    DayFeature f;
    f.object=object;
    f.areas.push_back(std::move(polygon));
    f.depthMin=depth;
    f.objectIndex=static_cast<int>(chart.objects.size());
    chart.objects.emplace_back().recordId=101+f.objectIndex;
    chart.features.push_back(std::move(f));
}

// 调用与实际产品相同的检查流程，只有载入图幅一步使用内存数据。
RiskReport run(const DayChart& chart, RiskOptions options=center, const Ring& route={at(0),at(1000)},
               const Cell& cell=makeCell("A"))
{
    Catalog catalog;
    catalog.cells={cell};
    const auto result=detail::inspect(catalog,route,options,{},[&](const auto&,const auto&){return chart;});
    require(result.error.empty() && !result.cancelled,"有效样本检查失败");
    require(std::is_sorted(result.items.begin(),result.items.end(),[](const RiskItem& a,const RiskItem& b){
        return a.fromMeters<b.fromMeters;
    }),"结果未按航程排序");
    return result;
}

// 比较累计里程，限制误差到分米内。
void interval(const RiskItem& item, RiskKind kind, double a, double b)
{
    require(item.kind==kind && std::abs(item.fromMeters-a)<.1 && std::abs(item.toMeters-b)<.1,
            "风险类型或连续相交区间不符");
}

// 小于采样间隔的岛和内湖分别呈现，邻岸与真正的中心线交叉分开。
void landAndHoles()
{
    DayChart chart;
    addArea(chart,DayObject::DepthArea,box(-100,1100),6.);
    auto island=box(207,224);
    island.holes.push_back(box(210,217,-9,9).outer);
    addArea(chart,DayObject::LandArea,island);
    addArea(chart,DayObject::LandArea,box(522,560,12,33));
    const auto direct=run(chart), wide=run(chart,corridor);
    require(direct.items.size()==2 && wide.items.size()==3,"中心线和检查带的岛屿数量不符");
    interval(wide.items[0],RiskKind::Land,207,210);
    interval(wide.items[1],RiskKind::Land,217,224);
    interval(wide.items[2],RiskKind::Land,522,560);
    require(wide.items[0].level==RiskLevel::Danger && wide.items[0].recordId==102 &&
            wide.items[2].level==RiskLevel::Caution,"邻近、穿陆分类或记录号错误");
    require(std::abs(wide.items[1].position.lon*degree-220.5)<.1,"定位里程错误");
}

// 阈值相等、负深、零深、缺深和未测水域分别处理。
void depths()
{
    DayChart chart;
    addArea(chart,DayObject::DepthArea,box(-100,150),2.51);
    addArea(chart,DayObject::DepthArea,box(150,220),2.5);
    addArea(chart,DayObject::DepthArea,box(220,300),0.);
    addArea(chart,DayObject::DepthArea,box(300,400));
    auto& group=chart.soundings.emplace_back();
    group.points={{at(510,15),-1},{at(520,22),1},{at(540),3}};
    chart.objects.emplace_back().objectClass="UNSARE";
    chart.objects.emplace_back().objectClass="DRGARE";
    chart.objects.back().attributes={{"DRVAL1","1.4"}};
    chart.lookupFeatures.emplace_back().objectIndex=4;
    chart.lookupFeatures.back().areas={box(400,470)};
    chart.lookupFeatures.emplace_back().objectIndex=5;
    chart.lookupFeatures.back().areas={box(470,590)};
    auto r=run(chart,corridor);
    require(r.items.size()==7,"水深检查未区分不同记录与缺深区");
    interval(r.items[0],RiskKind::ShallowArea,150,220);
    require(r.items[1].depth==0. && !r.items[2].depth,"零深与缺失深度混淆");
    interval(r.items[2],RiskKind::NoDepth,300,400);
    interval(r.items[3],RiskKind::NoDepth,400,470);
    interval(r.items[4],RiskKind::ShallowArea,470,590);
    interval(r.items[5],RiskKind::Sounding,510,510);
    interval(r.items[6],RiskKind::NoDepth,590,1000);
    require(r.items[6].level==RiskLevel::Unknown,"未覆盖的水深区必须显式未知");
    group.points.push_back({at(510,-15),-1});
    r=run(chart,corridor);
    require(r.items.size()==8 && r.items[5].featurePosition && r.items[6].featurePosition &&
            r.items[5].featurePosition->lat!=r.items[6].featurePosition->lat,
            "同一里程两侧的同深测点必须分别保留实际位置");
}

// 障碍物按真实点线面检查，转向后仍使用从起点累计的里程。
void hazards()
{
    DayChart chart;
    addArea(chart,DayObject::DepthArea,box(-100,1100,-100,800),8.);
    auto& rock=chart.obstructions.emplace_back();
    rock.kind=HazardKind::Rock;
    rock.position=at(100,15);
    auto& line=chart.obstructions.emplace_back();
    line.geometry=HazardGeometry::Line;
    line.edges.emplace_back().points={at(300,-40),at(300,40)};
    auto& wreck=chart.wrecks.emplace_back();
    wreck.geometry=HazardGeometry::Area;
    wreck.areas={box(450,550,150,190)};
    wreck.depth=1.5;
    auto c=makeCell("A");
    c.coverage={box(-100,1100,-100,800)};
    auto r=run(chart,corridor,{at(0),at(500),at(500,350)},c);
    require(r.items.size()==3,"障碍物数量不符");
    interval(r.items[0],RiskKind::Rock,100,100);
    interval(r.items[1],RiskKind::Obstruction,300,300);
    interval(r.items[2],RiskKind::Wreck,650,690);
    require(!r.items[0].depth && r.items[2].depth==1.5 && r.items[2].leg==1,"未知标深或转向航段错误");
}

// 更详细的港图优先，沿岸图只补齐孔洞。缺失图幅完整标记未知，禁止粗图覆盖读取错误。
void coverage()
{
    auto harbor=makeCell("A"), coast=makeCell("B",100000);
    harbor.exclusions={box(340,420)};
    Catalog cat;
    cat.cells={coast,harbor};
    const Ring route{at(0),at(1000)};
    DayChart fine, coarse;
    addArea(fine,DayObject::DepthArea,box(-100,1100),5.);
    addArea(coarse,DayObject::LandArea,box(-100,1100));
    auto r=detail::inspect(cat,route,center,{},[&](const Cell& cell,const auto&){return cell.id=="A"?fine:coarse;});
    require(r.items.size()==1 && r.cellsRead==2 && r.items[0].cellId=="B","重叠图幅归属错误");
    interval(r.items[0],RiskKind::Land,340,420);
    r=run(fine,corridor,route,harbor);
    require(r.items.size()==1,"无覆盖孔洞丢失");
    interval(r.items[0],RiskKind::NoCoverage,340,420);
    harbor.exclusions={box(620,650,10,40)};
    require(run(fine,center,route,harbor).items.empty(),"中心线被带外资料干扰");
    r=run(fine,corridor,route,harbor);
    require(r.items.size()==1,"漏报单侧范围的覆盖缺口");
    interval(r.items[0],RiskKind::NoCoverage,620,650);
    harbor.exclusions=harbor.coverage;
    r=run(fine,corridor,route,harbor);
    require(r.cellsRead==0 && r.items.size()==1,"覆盖完全排除的单元不应作为有效海图");
    interval(r.items[0],RiskKind::NoCoverage,0,1000);
    harbor.exclusions.clear();
    cat.cells={harbor,coast};
    fine.error="测试读取失败";
    r=detail::inspect(cat,route,center,{},[&](const Cell& cell,const auto&){return cell.id=="A"?fine:coarse;});
    require(r.cellsRead==0 && r.items.size()==1 && r.items[0].note==fine.error,"读取失败后错误地回落到粗图");
    interval(r.items[0],RiskKind::DataError,0,1000);
}

// 子段的圆端若各自保留，接缝两侧的同一物标会重复投影到多个里程。
void internalSeams()
{
    auto cell=makeCell("LONG");
    cell.coverage={box(-2000,12000,-2000,2000)};
    DayChart chart;
    addArea(chart,DayObject::DepthArea,cell.coverage.front(),10.);
    chart.wrecks.emplace_back().position=at(5160,5);
    const auto r=run(chart,{2,.5,500},{at(0),at(10000)},cell);
    require(r.items.size()==1,"子段接缝造成重复报警");
    interval(r.items.front(),RiskKind::Wreck,5160,5160);
}

// 日期线不能穿过图面中心，高纬长航段按大圆弧而非经纬度直线检查。
void curvedLegs()
{
    auto cell=makeCell("SEAM");
    cell.coverage={{{{179,-1},{-179,-1},{-179,1},{179,1}}, {}}};
    DayChart chart;
    addArea(chart,DayObject::LandArea,cell.coverage.front());
    auto r=run(chart,center,{{179.95,0},{-179.95,0}},cell);
    require(r.items.size()==1 && std::abs(std::abs(r.items[0].position.lon)-180)<1.e-5,"日期线分段或合并错误");
    interval(r.items[0],RiskKind::Land,0,degree*.1);
    r=run(chart,corridor,{{-179.95,0},{179.95,0}},cell);
    require(r.items.size()==1 && r.items[0].level==RiskLevel::Danger,"反向日期线覆盖或跨子段合并错误");
    interval(r.items[0],RiskKind::Land,0,degree*.1);
    cell.coverage={box(-3*degree,3*degree,68*degree,72*degree)};
    chart.features.clear();
    addArea(chart,DayObject::DepthArea,cell.coverage.front(),5.);
    const Ring route{{-1,70},{1,70}};
    const double length=simulate(route,1,0).totalMeters;
    const double y=simulate(route,1,length*.5*3600/1852).position.lat*degree;
    addArea(chart,DayObject::LandArea,box(-10,10,y-2,y+2));
    r=run(chart,center,route,cell);
    require(r.items.size()==1 && r.items[0].kind==RiskKind::Land,"高纬大圆短弧漏报");
}

// 非法输入、用户中止和无资料须呈现三种不同状态。
void failures()
{
    Catalog cat;
    const Ring route{at(0),at(1000)};
    require(!checkRoute(cat,route,{0,1,5}).error.empty(),"拒绝未设吃水");
    require(!checkRoute(cat,route,{2,std::numeric_limits<double>::quiet_NaN(),5}).error.empty(),"拒绝非数值");
    require(!checkRoute(cat,{at(0),at(0)},center).error.empty(),"拒绝零长航段");
    require(checkRoute(cat,route,center,[]{return true;}).cancelled,"忽略取消");
    const auto empty=checkRoute(cat,route,center);
    require(empty.error.empty() && empty.items.size()==1,"无资料被当成没有风险");
    interval(empty.items[0],RiskKind::NoCoverage,0,1000);
    bool stop=false;
    cat.cells={makeCell("A")};
    const auto aborted=detail::inspect(cat,route,center,[&]{return stop;},[&](const auto&,const auto&){
        stop=true;
        return DayChart{};
    });
    require(aborted.cancelled && aborted.items.empty() && aborted.error.empty(),"中途取消后发布了部分结果");
    cat.errors={"无法打开另一幅图"};
    DayChart complete;
    addArea(complete,DayObject::DepthArea,box(-100,1100),10.);
    const auto partial=detail::inspect(cat,route,center,{},[&](const auto&,const auto&){return complete;});
    require(partial.items.size()==1 && partial.items[0].kind==RiskKind::DataError &&
            partial.items[0].cellId.empty(),"目录读取错误不能被已知覆盖隐藏");
}
} // namespace

// 独立核心回归与 Qt 界面测试共享同一正式库。
int main()
{
    try {
        landAndHoles();
        depths();
        hazards();
        coverage();
        internalSeams();
        curvedLegs();
        failures();
    } catch (const std::exception& e) {
        std::cerr<<e.what()<<std::endl;
        return 1;
    }
    return 0;
}
